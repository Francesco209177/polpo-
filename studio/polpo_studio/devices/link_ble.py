"""Polpo Link via Bluetooth Low Energy (firmware 0.6.0 o più recente).

Le stesse righe JSON del cavo USB passano sul servizio GATT «Polpo Link» (vedi ``docs/PROTOCOLLO_POLPO_LINK.md``):

* **RX** (PC → Polpo): scrittura *con risposta*. Ogni riga, con il suo ``\\n``, è spezzata in pezzi di al massimo
  MTU − 3 byte; si scrive un pezzo alla volta e si aspetta la risposta prima del successivo.
* **TX** (Polpo → PC): notifiche, riunite fino al ``\\n`` con lo stesso :class:`LineFramer` della porta seriale.

Entrambe sono cifrate e autenticate: il computer deve essere **abbinato** al Polpo (codice di 6 cifre mostrato sul
suo schermo) dalle impostazioni Bluetooth del sistema, *prima* di collegarsi da Polpo Studio. L'abbinamento lo fa
il sistema operativo: bleak non sa chiedere il codice (vedi ``MANUALE_STUDIO.md``).

bleak gira in un ciclo asyncio in un thread dedicato, come :class:`~.ble.BleWorker`. Le notifiche finiscono in una
coda e un secondo thread («lettore», come quello della seriale) le riunisce in righe e chiama ``on_line``: così il
client può scrivere la richiesta successiva mentre riceve, senza bloccare il ciclo di bleak.

Il client bleak si può sostituire (``client_factory``) per provare tutto senza Bluetooth vero.
"""

from __future__ import annotations

import asyncio
import logging
import queue
import threading
from collections.abc import Callable
from concurrent.futures import Future
from concurrent.futures import TimeoutError as FuturesTimeout
from dataclasses import dataclass
from typing import Any

from ..core.i18n import tr
from ..protocols.link import MAX_INCOMING_LINE, LineFramer
from .ble import _explain as _spiega_generico
from .transport import ClosedCallback, LineCallback, Transport, TransportError

log = logging.getLogger(__name__)

SERVICE_UUID = "506f6c70-6f4c-696e-6b00-000000000001"
RX_UUID = "506f6c70-6f4c-696e-6b00-000000000002"  # PC → Polpo, scrittura con risposta
TX_UUID = "506f6c70-6f4c-696e-6b00-000000000003"  # Polpo → PC, notifiche
NAME_PREFIX = "Polpo-"  # nome annunciato: Polpo-XXXX (ultime 4 cifre dell'indirizzo)

MTU_MIN = 23  # minimo del Bluetooth LE: vale finché non se ne conosce uno più grande
MTU_MAX = 517
MTU_POLPO = 247  # quella che chiede il Polpo
ATT_HEADER = 3  # ogni pezzo scritto è lungo al massimo MTU − 3 byte

ClientFactory = Callable[[str, Callable[[Any], None], float], Any]

_CADUTO = object()  # nella coda: il collegamento è caduto
_FERMA = object()  # nella coda: chiusura voluta, il lettore esce in silenzio


# ---------------- messaggi d'errore ----------------


def _msg_non_abbinato() -> str:
    return tr(
        "Questo computer non è abbinato al Polpo. Sul Polpo apri Impostazioni › Polpo via Bluetooth › "
        "Abbina un dispositivo; entro 60 secondi abbinalo dalle impostazioni Bluetooth del computer, scrivendo il "
        "codice di 6 cifre che compare sul Polpo. Poi collegati di nuovo da Polpo Studio.",
        "This computer is not paired with the Polpo. On the Polpo open Settings › Polpo via Bluetooth › "
        "Pair a device; within 60 seconds pair it from the computer's Bluetooth settings, typing the 6-digit code "
        "shown on the Polpo. Then connect again from Polpo Studio.",
    )


def _msg_abbinamento_fallito() -> str:
    return tr(
        "Abbinamento non riuscito: codice sbagliato, tempo scaduto o finestra di 60 secondi chiusa sul Polpo. "
        "Sul Polpo riapri Impostazioni › Polpo via Bluetooth › Abbina un dispositivo e riprova dalle impostazioni "
        "Bluetooth del computer.",
        "Pairing failed: wrong code, timeout, or the 60-second window on the Polpo closed. "
        "On the Polpo reopen Settings › Polpo via Bluetooth › Pair a device and try again from the computer's "
        "Bluetooth settings.",
    )


def _msg_non_trovato() -> str:
    return tr(
        "Polpo non trovato. Controlla che sia acceso e vicino, che il Link via Bluetooth sia acceso "
        "(Impostazioni › Polpo via Bluetooth) e che non sia già collegato a un altro telefono o computer.",
        "Polpo not found. Check that it is on and nearby, that the Bluetooth Link is on "
        "(Settings › Polpo via Bluetooth) and that it is not already connected to another phone or computer.",
    )


def _msg_spento() -> str:
    return tr(
        "Il Bluetooth del computer è spento o manca l'adattatore: accendilo nelle impostazioni del sistema e riprova.",
        "The computer's Bluetooth is off or there is no adapter: switch it on in the system settings and try again.",
    )


def _msg_permesso() -> str:
    return tr(
        "Il sistema non permette a Polpo Studio di usare il Bluetooth: concedi il permesso nelle impostazioni.",
        "The system does not allow Polpo Studio to use Bluetooth: grant the permission in the settings.",
    )


def _msg_no_servizio() -> str:
    return tr(
        "Il dispositivo non offre il servizio Polpo Link: non è un Polpo, oppure il suo firmware è più vecchio "
        "della 0.6.0 (aggiornalo con il cavo USB).",
        "The device does not offer the Polpo Link service: it is not a Polpo, or its firmware is older than 0.6.0 "
        "(update it with the USB cable).",
    )


def _msg_tempo() -> str:
    return tr(
        "Il Polpo non risponde via Bluetooth: è troppo lontano o spento, oppure il Link via Bluetooth è spento "
        "(Impostazioni › Polpo via Bluetooth).",
        "The Polpo does not answer via Bluetooth: it is too far or off, or the Bluetooth Link is off "
        "(Settings › Polpo via Bluetooth).",
    )


def _msg_chiuso_dal_polpo() -> str:
    return tr(
        "Il collegamento Bluetooth si è chiuso. Se succede appena ti colleghi, di solito questo computer non è "
        "abbinato (il Polpo scollega chi non è abbinato): sul Polpo apri Impostazioni › Polpo via Bluetooth › "
        "Abbina un dispositivo e abbinalo dalle impostazioni Bluetooth del computer con il codice di 6 cifre. "
        "Oppure il Polpo è già collegato via Bluetooth a un altro telefono o computer (uno alla volta).",
        "The Bluetooth connection closed. If it happens right after connecting, this computer is usually not "
        "paired (the Polpo disconnects unpaired devices): on the Polpo open Settings › Polpo via Bluetooth › "
        "Pair a device and pair it from the computer's Bluetooth settings with the 6-digit code. "
        "Or the Polpo is already connected via Bluetooth to another phone or computer (one at a time).",
    )


def _msg_occupato() -> str:
    return tr(
        "Il Bluetooth del computer è occupato con un'altra operazione: riprova tra qualche secondo.",
        "The computer's Bluetooth is busy with another operation: try again in a few seconds.",
    )


def _bleak_exc() -> dict[str, type]:
    try:
        from bleak import exc
    except ImportError:
        return {}
    return {
        name: getattr(exc, name)
        for name in ("BleakBluetoothNotAvailableError", "BleakDeviceNotFoundError", "BleakCharacteristicNotFoundError", "BleakGATTProtocolError")
        if hasattr(exc, name)
    }


_GATT_NON_ABBINATO = {0x05, 0x08, 0x0C, 0x0F}  # autenticazione, autorizzazione, chiave corta, cifratura insufficienti


def spiega_errore_ble(e: BaseException) -> str:
    """Trasforma un errore di bleak (diverso per ogni sistema) in una frase che dice cosa fare."""
    if isinstance(e, TransportError):
        return str(e)
    if isinstance(e, ImportError):
        return tr("Manca la libreria bleak per il Bluetooth: reinstalla Polpo Studio.", "The bleak Bluetooth library is missing: reinstall Polpo Studio.")
    if isinstance(e, (TimeoutError, asyncio.TimeoutError, FuturesTimeout)):
        return _msg_tempo()
    kinds = _bleak_exc()
    na = kinds.get("BleakBluetoothNotAvailableError")
    if na is not None and isinstance(e, na):
        reason = getattr(getattr(e, "reason", None), "name", "")
        return _msg_permesso() if reason.startswith("DENIED") else _msg_spento()
    nf = kinds.get("BleakDeviceNotFoundError")
    if nf is not None and isinstance(e, nf):
        return _msg_non_trovato()
    cnf = kinds.get("BleakCharacteristicNotFoundError")
    if cnf is not None and isinstance(e, cnf):
        return _msg_no_servizio()
    gp = kinds.get("BleakGATTProtocolError")
    if gp is not None and isinstance(e, gp):
        try:
            code = int(e.args[0])
        except (IndexError, TypeError, ValueError):
            code = -1
        if code in _GATT_NON_ABBINATO:
            return _msg_non_abbinato()

    text = " ".join(str(a) for a in e.args) if e.args else ""
    text = text or str(e) or type(e).__name__
    low = text.lower()
    compact = low.replace(" ", "").replace("_", "").replace("-", "")
    if any(k in compact for k in ("authenticationfailed", "authenticationrejected", "authenticationcanceled", "authenticationcancelled", "authenticationtimeout", "couldnotpair", "failuretryingtopair")):
        return _msg_abbinamento_fallito()
    if any(k in compact for k in ("insufficientauthentication", "insufficientencryption", "insufficientauthorization", "notpaired", "accessdenied", "encryptionkeysize")) or any(
        f"att error: {c}" in low for c in ("0x05", "0x08", "0x0c", "0x0f")
    ):
        return _msg_non_abbinato()
    if any(k in compact for k in ("poweredoff", "notpowered", "notready", "turnedoff", "radioisoff")) or "no bluetooth adapter" in low:
        return _msg_spento()
    if any(k in compact for k in ("notfound", "unreachable", "nosuchdevice", "doesnotexist")):
        return _msg_non_trovato()
    if any(k in compact for k in ("inprogress", "alreadyconnecting")):
        return _msg_occupato()
    if any(k in compact for k in ("notconnected", "disconnected", "connectionabort", "connectionwasclosed")):
        return _msg_chiuso_dal_polpo()
    if "timeout" in compact or "timedout" in compact:
        return _msg_tempo()
    if "permission" in low or "not authorized" in low:
        return _msg_permesso()
    generic = _spiega_generico(e)
    return tr("Errore Bluetooth: {t}", "Bluetooth error: {t}", t=generic)


# ---------------- MTU ----------------


def _mtu_noto(client: Any) -> int:
    """La MTU più alta che il sistema dichiara per questo collegamento (23 se non la dice)."""
    valori: list[int] = []
    backend = getattr(client, "_backend", None)
    # BlueZ restituisce sempre 23 (con un avviso) finché nessuno ha chiamato _acquire_mtu(): lì non va letta.
    bluez_ignota = backend is not None and hasattr(backend, "_acquire_mtu") and getattr(backend, "_mtu_size", None) is None
    if not bluez_ignota:
        try:
            valori.append(int(client.mtu_size))
        except Exception:  # noqa: BLE001 - ogni sistema ha i suoi errori (es. sessione WinRT già chiusa)
            pass
    try:
        rx = client.services.get_characteristic(RX_UUID)
        if rx is not None:  # BlueZ ≥ 5.62: proprietà «MTU» della caratteristica
            valori.append(int(rx.max_write_without_response_size) + ATT_HEADER)
    except Exception:  # noqa: BLE001
        pass
    buoni = [v for v in valori if MTU_MIN <= v <= MTU_MAX]
    return max(buoni) if buoni else MTU_MIN


async def _negozia_mtu(client: Any) -> int:
    mtu = _mtu_noto(client)
    if mtu > MTU_MIN:
        return mtu
    acquire = getattr(getattr(client, "_backend", None), "_acquire_mtu", None)  # solo BlueZ
    if callable(acquire):
        try:
            await acquire()
            mtu = max(mtu, _mtu_noto(client))
        except Exception as e:  # noqa: BLE001 - se non riesce si va avanti con pezzi da 20 byte
            log.info("MTU Bluetooth non letta (%s): uso %d", e, MTU_MIN)
    return mtu


# ---------------- ciclo asyncio ----------------


class _CicloAsyncio:
    """Un ciclo asyncio nel suo thread; ``submit`` restituisce un ``concurrent.futures.Future``."""

    def __init__(self, nome: str) -> None:
        self.loop = asyncio.new_event_loop()
        self.thread = threading.Thread(target=self._run, name=nome, daemon=True)
        self.thread.start()

    def _run(self) -> None:
        asyncio.set_event_loop(self.loop)
        try:
            self.loop.run_forever()
        finally:
            try:
                pending = asyncio.all_tasks(self.loop)
                for t in pending:
                    t.cancel()
                if pending:
                    self.loop.run_until_complete(asyncio.gather(*pending, return_exceptions=True))
                self.loop.run_until_complete(self.loop.shutdown_asyncgens())
            except Exception:  # noqa: BLE001
                log.debug("chiusura del ciclo Bluetooth", exc_info=True)
            self.loop.close()

    def submit(self, coro) -> Future:
        try:
            return asyncio.run_coroutine_threadsafe(coro, self.loop)
        except RuntimeError as e:  # ciclo già chiuso
            coro.close()
            raise TransportError(tr("collegamento Bluetooth chiuso", "Bluetooth connection closed")) from e

    def here(self) -> bool:
        return threading.current_thread() is self.thread

    def stop(self, timeout: float = 2.0) -> None:
        try:
            self.loop.call_soon_threadsafe(self.loop.stop)
        except RuntimeError:
            return  # già chiuso
        if not self.here():
            self.thread.join(timeout)


def _client_bleak(address: str, on_disconnect: Callable[[Any], None], timeout: float) -> Any:
    from bleak import BleakClient

    return BleakClient(address, disconnected_callback=on_disconnect, services=[SERVICE_UUID], timeout=timeout)


# ---------------- trasporto ----------------


class BleLinkTransport(Transport):
    """Polpo Link sul servizio GATT del Polpo, con l'adattatore Bluetooth del PC (bleak).

    ``open`` si collega, controlla il servizio, legge la MTU e accende le notifiche; se qualcosa non va solleva
    :class:`TransportError` con un messaggio in italiano. ``write_line`` scrive una riga alla volta (le chiamate
    da thread diversi si mettono in fila). Se il collegamento cade, ``on_closed("unplugged")`` arriva una sola volta;
    ``close`` non chiama ``on_closed``, come :class:`~.transport.SerialTransport`.
    """

    simulated = False
    via = "ble"

    def __init__(
        self,
        address: str,
        name: str = "",
        *,
        client_factory: ClientFactory | None = None,
        connect_timeout: float = 20.0,
        write_timeout: float = 10.0,
    ) -> None:
        self.address = address
        self.name = name or address
        self.connect_timeout = connect_timeout
        self.write_timeout = write_timeout
        self._factory = client_factory or _client_bleak
        self._ciclo: _CicloAsyncio | None = None
        self._client: Any = None
        self._mtu = MTU_MIN
        self._wlock = threading.Lock()  # una riga intera alla volta, da qualsiasi thread
        self._alock: asyncio.Lock | None = None  # nel ciclo: nessun pezzo si infila tra quelli di un'altra riga
        self._stato = threading.Lock()
        self._aperto = False
        self._chiuso = False
        self._fine_segnalata = False
        self._caduto = False
        self._coda: queue.Queue = queue.Queue()
        self._lettore: threading.Thread | None = None
        self._on_line: LineCallback | None = None
        self._on_closed: ClosedCallback | None = None

    # ---------------- stato ----------------

    @property
    def mtu(self) -> int:
        return self._mtu

    @property
    def chunk_size(self) -> int:
        """Byte per pezzo scritto (MTU − 3)."""
        return max(MTU_MIN, self._mtu) - ATT_HEADER

    @property
    def is_open(self) -> bool:
        return self._aperto and not self._chiuso

    # ---------------- apertura ----------------

    def open(self, on_line: LineCallback, on_closed: ClosedCallback) -> None:
        with self._stato:
            if self._ciclo is not None or self._chiuso:
                raise TransportError(tr("collegamento Bluetooth già usato: creane uno nuovo", "Bluetooth connection already used: create a new one"))
            self._on_line, self._on_closed = on_line, on_closed
            self._coda = queue.Queue()
            self._lettore = threading.Thread(target=self._leggi, name=f"bluetooth-righe-{self.address}", daemon=True)
            self._ciclo = _CicloAsyncio(f"bluetooth-{self.address}")
        self._lettore.start()
        fut = self._ciclo.submit(self._collega())
        try:
            # bleak prima cerca l'indirizzo, poi si collega: ciascuna fase può durare fino a connect_timeout
            fut.result(timeout=2 * self.connect_timeout + 10)
        except BaseException as e:
            fut.cancel()
            self._smonta()
            if isinstance(e, TransportError):
                raise
            raise TransportError(spiega_errore_ble(e)) from e

    async def _collega(self) -> None:
        self._alock = asyncio.Lock()
        client = self._factory(self.address, self._disconnesso, self.connect_timeout)
        self._client = client
        await client.connect()
        try:
            servizi = client.services
            if (
                servizi.get_service(SERVICE_UUID) is None
                or servizi.get_characteristic(RX_UUID) is None
                or servizi.get_characteristic(TX_UUID) is None
            ):
                raise TransportError(_msg_no_servizio())
            # Prima delle notifiche: su BlueZ _acquire_mtu() può passare proprio dalla caratteristica TX.
            self._mtu = await _negozia_mtu(client)
            await self._avvia_notifiche(client)
            if self._caduto:
                raise TransportError(_msg_chiuso_dal_polpo())
        except BaseException:
            await self._disconnetti()
            raise
        self._aperto = True
        log.info("Polpo Link via Bluetooth aperto con %s (MTU %d)", self.address, self._mtu)

    async def _avvia_notifiche(self, client: Any) -> None:
        for tentativo in range(4):
            try:
                await client.start_notify(TX_UUID, self._notifica)
                return
            except Exception as e:  # noqa: BLE001
                low = str(e).lower().replace(" ", "")
                # BlueZ: subito dopo _acquire_mtu() la TX può risultare ancora «acquisita» per un attimo
                if tentativo < 3 and ("acquired" in low or "inprogress" in low):
                    await asyncio.sleep(0.25)
                    continue
                raise

    # ---------------- ricezione ----------------

    def _notifica(self, _sender: Any, data: bytes | bytearray) -> None:
        """Nel thread di bleak: solo in coda, così il ciclo non si blocca mai."""
        self._coda.put(bytes(data))

    def _disconnesso(self, _client: Any = None) -> None:
        """Nel thread di bleak: chiamata anche quando siamo noi a scollegarci."""
        self._caduto = True
        if self._aperto and not self._chiuso:
            self._coda.put(_CADUTO)

    def _leggi(self) -> None:
        framer = LineFramer(MAX_INCOMING_LINE)
        while True:
            item = self._coda.get()
            if item is _FERMA:
                return
            if item is _CADUTO:
                log.info("collegamento Bluetooth con %s caduto", self.address)
                if self._segnala_fine("unplugged"):
                    self._smonta()
                return
            for line in framer.feed(item):
                if line is None:
                    log.warning("riga troppo lunga dal Polpo (Bluetooth): scartata")
                    continue
                cb = self._on_line
                if cb is not None and not self._chiuso:
                    try:
                        cb(line)
                    except Exception:  # noqa: BLE001 - un errore del client non deve fermare il lettore
                        log.exception("errore nel gestore delle righe")

    def _segnala_fine(self, reason: str) -> bool:
        with self._stato:
            if self._fine_segnalata or self._chiuso:
                return False
            self._fine_segnalata = True
            self._aperto = False
        cb = self._on_closed
        if cb is not None:
            cb(reason)
        return True

    # ---------------- scrittura ----------------

    def write_line(self, line: bytes) -> None:
        data = bytes(line) + b"\n"
        with self._wlock:
            ciclo = self._ciclo
            if ciclo is None or not self.is_open:
                raise TransportError(tr("collegamento Bluetooth chiuso", "Bluetooth connection closed"))
            if ciclo.here():
                raise TransportError("write_line dal thread di bleak: userebbe il ciclo che aspetta")
            fut = ciclo.submit(self._scrivi(data))
            try:
                self._aspetta(fut, ciclo)
            except TransportError:
                raise
            except (TimeoutError, FuturesTimeout) as e:
                fut.cancel()
                raise TransportError(
                    tr("il Polpo non ha confermato la scrittura via Bluetooth in tempo", "the Polpo did not acknowledge the Bluetooth write in time")
                ) from e
            except Exception as e:  # noqa: BLE001 - bleak usa eccezioni diverse per ogni sistema
                raise TransportError(
                    tr("scrittura via Bluetooth non riuscita: {e}", "Bluetooth write failed: {e}", e=spiega_errore_ble(e))
                ) from e

    def _aspetta(self, fut: Future, ciclo: _CicloAsyncio) -> None:
        """Come ``fut.result(write_timeout)``, ma smette subito se intanto il collegamento si chiude."""
        rimasto = self.write_timeout
        while True:
            passo = min(0.2, rimasto)
            try:
                fut.result(timeout=passo)
                return
            except (TimeoutError, FuturesTimeout):
                rimasto -= passo
                if self._ciclo is not ciclo or not self.is_open:
                    fut.cancel()
                    raise TransportError(tr("collegamento Bluetooth chiuso", "Bluetooth connection closed")) from None
                if rimasto <= 0:
                    raise

    async def _scrivi(self, data: bytes) -> None:
        client = self._client
        assert self._alock is not None
        async with self._alock:
            # La MTU può crescere dopo il collegamento (Windows la aggiorna da sé): si rilegge a ogni riga.
            self._mtu = max(self._mtu, _mtu_noto(client))
            passo = self.chunk_size
            for i in range(0, len(data), passo):
                await client.write_gatt_char(RX_UUID, data[i : i + passo], response=True)

    # ---------------- chiusura ----------------

    def close(self) -> None:
        with self._stato:
            if self._chiuso:
                return
            self._chiuso = True
            self._aperto = False
        self._smonta()

    async def _disconnetti(self) -> None:
        client = self._client
        if client is None:
            return
        try:
            if getattr(client, "is_connected", False):
                try:
                    await client.stop_notify(TX_UUID)
                except Exception:  # noqa: BLE001 - si scollega comunque
                    pass
            await client.disconnect()
        except Exception as e:  # noqa: BLE001
            log.info("scollegamento Bluetooth da %s: %s", self.address, e)

    def _smonta(self) -> None:
        """Scollega, ferma il ciclo e il lettore. Si può chiamare più volte e da qualsiasi thread."""
        with self._stato:
            ciclo, self._ciclo = self._ciclo, None
            lettore, self._lettore = self._lettore, None
            self._aperto = False
        if ciclo is not None:
            if not ciclo.here():
                try:
                    ciclo.submit(self._disconnetti()).result(timeout=5)
                except Exception as e:  # noqa: BLE001
                    log.info("scollegamento Bluetooth non concluso: %s", e)
            ciclo.stop()
        if lettore is not None:
            self._coda.put(_FERMA)  # anche se close() arriva dal lettore stesso (dentro on_line)
            if lettore is not threading.current_thread() and lettore.is_alive():
                lettore.join(timeout=1.5)
        self._client = None


# ---------------- ricerca ----------------


@dataclass(frozen=True)
class PolpoVicino:
    address: str
    name: str
    rssi: int | None


async def _cerca(timeout: float, scanner: Any) -> list[PolpoVicino]:
    found = await scanner.discover(timeout=timeout, return_adv=True, service_uuids=[SERVICE_UUID])
    out: dict[str, PolpoVicino] = {}
    for dev, adv in found.values():
        uuids = [str(u).lower() for u in (getattr(adv, "service_uuids", None) or [])]
        name = getattr(adv, "local_name", None) or getattr(dev, "name", None) or ""
        # Alcuni sistemi non filtrano per servizio: si tiene solo ciò che è davvero un Polpo.
        if SERVICE_UUID not in uuids and not name.startswith(NAME_PREFIX):
            continue
        out[dev.address] = PolpoVicino(dev.address, name or dev.address, getattr(adv, "rssi", None))
    return sorted(out.values(), key=lambda p: -(p.rssi if p.rssi is not None else -127))


def cerca_polpo(timeout: float = 5.0, *, scanner: Any = None) -> list[PolpoVicino]:
    """Cerca per ``timeout`` secondi i Polpo con il Link via Bluetooth acceso (i più vicini prima).

    Bloccante: va chiamata da un thread di lavoro, mai da uno con un ciclo asyncio già in corsa. Solleva
    :class:`TransportError` con un messaggio in italiano.
    """
    if scanner is None:
        try:
            from bleak import BleakScanner as scanner
        except ImportError as e:
            raise TransportError(spiega_errore_ble(e)) from e
    try:
        return asyncio.run(_cerca(timeout, scanner))
    except TransportError:
        raise
    except Exception as e:  # noqa: BLE001 - bleak usa eccezioni diverse per ogni sistema
        raise TransportError(spiega_errore_ble(e)) from e
