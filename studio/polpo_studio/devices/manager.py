"""Gestore del Polpo: apre il collegamento (USB, Bluetooth o virtuale), tiene aggiornato l'hardware, pubblica eventi."""

from __future__ import annotations

import logging
import threading
from collections.abc import Callable
from concurrent.futures import Future, ThreadPoolExecutor
from typing import Any

from ..core.activity import ActivityLog, Notifications
from ..core.capability import Presence
from ..core.events import EventBus
from ..core.hardware import HardwareState
from ..core.i18n import tr
from ..core.settings import Settings
from .link_ble import BleLinkTransport, PolpoVicino, cerca_polpo
from .link_client import LinkError, PolpoLinkClient, State
from .transport import SerialTransport, Transport, TransportError, VirtualTransport
from .virtual_polpo import ConfirmHandler, VirtualPolpo

log = logging.getLogger(__name__)


class DeviceManager:
    def __init__(
        self,
        bus: EventBus,
        settings: Settings,
        hardware: HardwareState,
        activity: ActivityLog,
        notifications: Notifications,
    ) -> None:
        self.bus = bus
        self.settings = settings
        self.hardware = hardware
        self.activity = activity
        self.notifications = notifications
        self.client: PolpoLinkClient | None = None
        self.virtual: VirtualPolpo | None = None
        self.virtual_confirm: ConfirmHandler | None = None
        self.virtual_options: dict[str, Any] = {}
        # Opzioni per BleLinkTransport (i test ci mettono un client Bluetooth finto: client_factory).
        self.ble_options: dict[str, Any] = {}
        self.ble_scanner: Any = None  # None = bleak.BleakScanner
        self.info: dict[str, Any] = {}
        self._lock = threading.Lock()
        self._exec = ThreadPoolExecutor(max_workers=2, thread_name_prefix="polpo-lavoro")

    # ---------------- stato ----------------

    @property
    def connected(self) -> bool:
        return self.client is not None and self.client.state == State.CONNECTED

    @property
    def simulated(self) -> bool:
        return self.client is not None and self.client.simulated

    @property
    def via(self) -> str:
        """Come è collegato il Polpo: "usb", "ble", "virtuale" (vuoto se non c'è collegamento)."""
        client = self.client
        return getattr(client.transport, "via", "") if client is not None else ""

    def describe(self) -> str:
        if not self.client or self.client.state == State.CLOSED:
            return tr("Polpo non collegato", "Polpo not connected")
        name = self.client.transport.name
        if self.client.state == State.CONNECTED:
            if self.via == "ble":
                return tr("Collegato via Bluetooth: {n}", "Connected via Bluetooth: {n}", n=name)
            if self.via == "usb":
                return tr("Collegato via USB: {n}", "Connected via USB: {n}", n=name)
            return tr("Collegato: {n}", "Connected: {n}", n=name)
        if self.client.state == State.WAITING:
            return tr("Conferma sullo schermo del Polpo…", "Confirm on the Polpo screen…")
        if self.via == "ble":
            return tr("Bluetooth collegato, collegamento non accettato", "Bluetooth linked, connection not accepted")
        return tr("Porta aperta, collegamento non accettato", "Port open, connection not accepted")

    # ---------------- collegamento ----------------

    def connect_serial(self, port: str) -> Future:
        return self._exec.submit(self._connect, lambda: SerialTransport(port), port, {"last_via": "usb"})

    def connect_ble(self, address: str, name: str = "") -> Future:
        """Polpo Link via Bluetooth: il computer deve essere già abbinato al Polpo (lo fa il sistema)."""

        def make() -> Transport:
            return BleLinkTransport(address, name=name, **self.ble_options)

        remember = {"last_ble_address": address, "last_ble_name": name, "last_via": "ble"}
        return self._exec.submit(self._connect, make, "", remember)

    def search_ble(self, seconds: float = 5.0) -> Future:
        """Cerca i Polpo vicini con il Link via Bluetooth acceso: ``Future`` con un elenco di :class:`PolpoVicino`."""

        def job() -> list[PolpoVicino]:
            return cerca_polpo(seconds, scanner=self.ble_scanner)

        return self._exec.submit(job)

    def connect_virtual(self) -> Future:
        def make() -> Transport:
            dev = VirtualPolpo(confirm_handler=self.virtual_confirm, **self.virtual_options)
            self.virtual = dev
            return VirtualTransport(dev)

        return self._exec.submit(self._connect, make, "")

    def disconnect(self) -> Future:
        return self._exec.submit(self._disconnect)

    def shutdown(self) -> None:
        try:
            self._disconnect()
        finally:
            self._exec.shutdown(wait=False, cancel_futures=True)

    def _phase(self, phase: str, text: str) -> None:
        self.bus.publish("polpo.phase", phase=phase, text=text)

    def _connect(self, make: Callable[[], Transport], port: str, remember: dict[str, str] | None = None) -> dict[str, Any]:
        self._disconnect()
        transport = make()
        client = PolpoLinkClient(
            transport,
            ping_interval=float(self.settings.get("ping_interval_s")),
            on_event=self._on_event,
            on_state=lambda st, why: self._on_state(client, st, why),
        )
        with self._lock:
            self.client = client
        sim = transport.simulated
        ble = getattr(transport, "via", "") == "ble"
        try:
            if ble:
                self._phase("opening", tr("Mi collego via Bluetooth a {p}…", "Connecting via Bluetooth to {p}…", p=transport.name))
            else:
                self._phase("opening", tr("Apro {p}…", "Opening {p}…", p=transport.name))
            try:
                client.open()
            except TransportError as e:
                raise LinkError("io_error", str(e)) from e
            self._phase("probing", tr("Cerco il Polpo…", "Looking for the Polpo…"))
            try:
                client.probe()
            except LinkError as e:
                if ble and e.code == "not_polpo":  # il messaggio del client parla di «porta»
                    raise LinkError(
                        "not_polpo",
                        tr(
                            "Collegato via Bluetooth, ma il Polpo non risponde ai comandi: aggiorna il firmware alla 0.6.0 o più recente e riprova.",
                            "Connected via Bluetooth, but the Polpo does not answer commands: update the firmware to 0.6.0 or later and try again.",
                        ),
                    ) from e
                raise
            self._phase("waiting_accept", tr("Accetta il collegamento sullo schermo del Polpo", "Accept the connection on the Polpo screen"))
            info = client.hello()
        except Exception:
            with self._lock:
                if self.client is client:
                    self.client = None
            client.close(send_bye=False)
            self._phase("failed", "")
            raise
        self.info = info
        self.hardware.set_polpo(Presence.SIMULATED if sim else Presence.DETECTED, info.get("modules") or {})
        if port:
            self.settings.set("last_port", port)
        for key, value in (remember or {}).items():
            self.settings.set(key, value)
        what = transport.name
        if ble:
            text = tr("Collegato via Bluetooth a {w} (firmware {f})", "Connected via Bluetooth to {w} (firmware {f})", w=what, f=info.get("firmware", "?"))
        else:
            text = tr("Collegato a {w} (firmware {f})", "Connected to {w} (firmware {f})", w=what, f=info.get("firmware", "?"))
        self.activity.add("polpo", text, "ok", sim)
        self.bus.publish("polpo.info", info=info, simulated=sim)
        self._phase("connected", "")
        return info

    def _disconnect(self) -> None:
        with self._lock:
            client, self.client = self.client, None
        if client is not None:
            client.close(send_bye=True)
        if self.virtual is not None:
            self.virtual.shutdown()
            self.virtual = None
        self.info = {}
        self.hardware.set_polpo(Presence.ABSENT)

    # ---------------- richieste ----------------

    def request(self, cmd: str, args: dict[str, Any] | None = None, timeout: float | None = None) -> Future:
        client = self.client
        if client is None or client.state != State.CONNECTED:
            fut: Future = Future()
            fut.set_exception(LinkError("not_connected", tr("Polpo non collegato", "Polpo not connected")))
            return fut
        return client.request(cmd, args, timeout)

    def run(self, fn: Callable[[PolpoLinkClient], Any]) -> Future:
        """Esegue un'operazione lunga (es. trasferimento file) in un thread di lavoro."""

        def job() -> Any:
            client = self.client
            if client is None or client.state != State.CONNECTED:
                raise LinkError("not_connected", tr("Polpo non collegato", "Polpo not connected"))
            return fn(client)

        return self._exec.submit(job)

    def refresh_info(self) -> Future:
        def job(c: PolpoLinkClient) -> dict[str, Any]:
            info = c.call("info")
            self.info = info
            self.hardware.set_polpo(Presence.SIMULATED if c.simulated else Presence.DETECTED, info.get("modules") or {})
            self.bus.publish("polpo.info", info=info, simulated=c.simulated)
            return info

        return self.run(job)

    # ---------------- dal client ----------------

    def _on_state(self, client: PolpoLinkClient, state: State, why: str) -> None:
        if client is not self.client and state != State.CLOSED:
            return
        sim = client.simulated
        self.bus.publish("polpo.state", state=state.value, why=why, simulated=sim, responsive=client.responsive)
        if state in (State.OPEN, State.CLOSED) and self.info:
            self.info = {}
            self.hardware.set_polpo(Presence.ABSENT)
            if why in ("chiuso sul Polpo", "scollegato", "sessione scaduta sul Polpo"):
                text = {
                    "chiuso sul Polpo": tr("Collegamento chiuso sullo schermo del Polpo.", "Connection closed on the Polpo screen."),
                    "scollegato": tr("Il collegamento Bluetooth con il Polpo si è interrotto.", "The Bluetooth connection to the Polpo was lost.")
                    if getattr(client.transport, "via", "") == "ble"
                    else tr("Il Polpo è stato scollegato.", "The Polpo was unplugged."),
                    "sessione scaduta sul Polpo": tr("Sessione scaduta sul Polpo.", "Session expired on the Polpo."),
                }[why]
                self.activity.add("polpo", text, "avviso", sim)
                self.notifications.push(tr("Polpo", "Polpo"), text, "avviso")

    def _on_event(self, ev: str, data: dict[str, Any]) -> None:
        client = self.client
        sim = client.simulated if client else False
        self.bus.publish("polpo.event", ev=ev, data=data, simulated=sim)
