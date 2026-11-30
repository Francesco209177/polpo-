"""Bluetooth finto per i test: un client bleak, uno scanner e un Polpo dall'altra parte, senza adattatore vero.

Il client finto si comporta come bleak dove conta per :class:`BleLinkTransport`: i metodi asincroni girano nel
ciclo del trasporto, ``disconnected_callback`` arriva anche quando è il PC a scollegarsi, le notifiche arrivano
nel thread del ciclo.
"""

from __future__ import annotations

import asyncio
import json
import random
from types import SimpleNamespace

from polpo_studio.devices.link_ble import RX_UUID, SERVICE_UUID, TX_UUID
from polpo_studio.protocols import link


class FakeChar:
    def __init__(self, uuid: str, properties: list[str], client: FakeBleakClient) -> None:
        self.uuid = uuid
        self.properties = properties
        self._client = client

    @property
    def max_write_without_response_size(self) -> int:
        return self._client.char_mtu - 3


class FakeServices:
    def __init__(self, client: FakeBleakClient, with_service: bool) -> None:
        self._with = with_service
        self._chars = {RX_UUID: FakeChar(RX_UUID, ["write"], client), TX_UUID: FakeChar(TX_UUID, ["notify"], client)} if with_service else {}

    def get_service(self, uuid: str):
        return object() if self._with and uuid.lower() == SERVICE_UUID else None

    def get_characteristic(self, uuid: str):
        return self._chars.get(uuid.lower())


class FakeBlueZBackend:
    """Come BlueZ: la MTU resta ignota finché qualcuno non chiama ``_acquire_mtu``."""

    def __init__(self, client: FakeBleakClient, value: int = 247, fail: Exception | None = None) -> None:
        self.client = client
        self.value = value
        self.fail = fail
        self._mtu_size: int | None = None

    async def _acquire_mtu(self) -> None:
        self.client.calls.append("acquire_mtu")
        if self.fail is not None:
            raise self.fail
        self._mtu_size = self.value


class FakeBleakClient:
    def __init__(
        self,
        address: str,
        disconnected_callback,
        timeout: float,
        *,
        peer=None,
        mtu: int = 247,
        char_mtu: int | None = None,
        bluez: dict | None = None,
        with_service: bool = True,
        fail_connect: Exception | None = None,
        fail_notify: Exception | None = None,
        fail_write: Exception | None = None,
        write_delay: float = 0.0,
    ) -> None:
        self.address = address
        self.disconnected_callback = disconnected_callback
        self.timeout = timeout
        self.peer = peer
        self.mtu = mtu
        self.char_mtu = char_mtu if char_mtu is not None else mtu
        self._backend = FakeBlueZBackend(self, **bluez) if bluez is not None else None
        self.with_service = with_service
        self.fail_connect = fail_connect
        self.fail_notify = fail_notify
        self.fail_write = fail_write
        self.write_delay = write_delay
        self.loop: asyncio.AbstractEventLoop | None = None
        self.connected = False
        self.services = None
        self.notify_cb = None
        self.calls: list = []
        self.writes: list[tuple[str, bytes, bool | None]] = []
        self.inflight = 0
        self.max_inflight = 0
        self.default_mtu_reads = 0

    # ---------------- come bleak ----------------

    async def connect(self) -> None:
        self.loop = asyncio.get_running_loop()
        self.calls.append("connect")
        if self.fail_connect is not None:
            raise self.fail_connect
        self.connected = True
        self.services = FakeServices(self, self.with_service)

    @property
    def is_connected(self) -> bool:
        return self.connected

    @property
    def mtu_size(self) -> int:
        if self._backend is not None:
            if self._backend._mtu_size is None:
                self.default_mtu_reads += 1  # bleak darebbe un avviso e 23
                return 23
            return self._backend._mtu_size
        if isinstance(self.mtu, Exception):
            raise self.mtu
        return self.mtu

    async def start_notify(self, uuid: str, callback) -> None:
        self.calls.append(("start_notify", uuid))
        if self.fail_notify is not None:
            raise self.fail_notify
        self.notify_cb = callback

    async def stop_notify(self, uuid: str) -> None:
        self.calls.append(("stop_notify", uuid))
        self.notify_cb = None

    async def write_gatt_char(self, uuid: str, data: bytes, response: bool | None = None) -> None:
        assert self.connected, "scrittura senza collegamento"
        self.inflight += 1
        self.max_inflight = max(self.max_inflight, self.inflight)
        try:
            self.writes.append((uuid, bytes(data), response))
            if self.fail_write is not None:
                raise self.fail_write
            if self.write_delay:
                await asyncio.sleep(self.write_delay)
            if self.peer is not None:
                self.peer.received(bytes(data), self)
        finally:
            self.inflight -= 1

    async def disconnect(self) -> None:
        self.calls.append("disconnect")
        was = self.connected
        self.connected = False
        if was and self.disconnected_callback is not None:
            self.disconnected_callback(self)  # bleak la chiama anche quando è il PC a scollegarsi

    # ---------------- dall'altra parte (qualsiasi thread) ----------------

    def chunk_limit(self) -> int:
        return max(23, self.mtu if isinstance(self.mtu, int) else 23) - 3

    def notify(self, data: bytes) -> None:
        """Il Polpo manda una notifica sulla TX."""
        assert self.loop is not None
        self.loop.call_soon_threadsafe(self._deliver, bytes(data))

    def _deliver(self, data: bytes) -> None:
        if self.notify_cb is not None and self.connected:
            self.notify_cb(TX_UUID, bytearray(data))

    def drop(self, force: bool = False) -> None:
        """Il Polpo si spegne o si allontana: bleak chiama ``disconnected_callback`` nel suo ciclo."""
        assert self.loop is not None

        def go() -> None:
            if self.connected or force:
                self.connected = False
                self.disconnected_callback(self)

        self.loop.call_soon_threadsafe(go)


def client_factory(**kw):
    """Fabbrica per ``BleLinkTransport(client_factory=...)``; i client creati sono in ``.made``."""
    made: list[FakeBleakClient] = []

    def make(address, on_disconnect, timeout):
        c = FakeBleakClient(address, on_disconnect, timeout, **kw)
        made.append(c)
        return c

    make.made = made
    return make


def split_random(data: bytes, rng: random.Random, limit: int) -> list[bytes]:
    out, i = [], 0
    while i < len(data):
        n = rng.randint(1, max(1, limit))
        out.append(data[i : i + n])
        i += n
    return out


class FakePolpo:
    """Polpo finto con il Link via Bluetooth: riunisce i pezzi scritti su RX in righe e risponde come il firmware
    (``ping``, ``hello``, ``info`` con ``"via": "ble"``, ``bye``), spezzando le risposte in notifiche di lunghezza
    casuale (al massimo MTU − 3, come il Polpo vero). ``busy`` = quante volte ``info`` risponde «occupato»;
    i comandi in ``silent`` non hanno risposta."""

    def __init__(self, *, busy: int = 0, silent: tuple[str, ...] = (), seed: int = 1) -> None:
        self.framer = link.LineFramer(link.MAX_LINE)
        self.lines: list[bytes] = []
        self.requests: list[str] = []
        self.session = False
        self.busy_left = busy
        self.silent = set(silent)
        self.rng = random.Random(seed)

    def info(self) -> dict:
        return {"proto": 1, "firmware": "0.6.0", "board": "M5Stack Cardputer", "battery": 80, "modules": {}, "via": "ble"}

    def received(self, chunk: bytes, client: FakeBleakClient) -> None:
        for line in self.framer.feed(chunk):
            assert line is not None, "riga troppo lunga per il Polpo"
            self.lines.append(line)
            try:
                msg = json.loads(line)
            except ValueError:
                continue  # i test del solo trasporto mandano byte qualsiasi
            if not isinstance(msg, dict) or "cmd" not in msg:
                continue
            self.requests.append(msg["cmd"])
            for reply in self.answer(msg):
                for part in split_random(link.encode(reply) + b"\n", self.rng, client.chunk_limit()):
                    client.notify(part)

    def answer(self, msg: dict) -> list[dict]:
        rid, cmd = msg.get("id"), msg.get("cmd")
        if cmd in self.silent:
            return []
        if cmd == "ping":
            return [{"id": rid, "ok": True, "data": {"pong": True, "proto": 1}}]
        if cmd == "hello":
            self.session = True
            return [{"id": rid, "ok": True, "data": self.info()}]
        if not self.session:
            return [{"id": rid, "ok": False, "error": {"code": "not_connected", "msg": "prima hello"}}]
        if cmd == "info":
            if self.busy_left > 0:
                self.busy_left -= 1
                return [{"id": rid, "ok": False, "error": {"code": "busy", "msg": "occupato"}}]
            return [{"id": rid, "ok": True, "data": self.info()}]
        if cmd == "bye":
            self.session = False
            return [{"id": rid, "ok": True, "data": {}}]
        return [{"id": rid, "ok": False, "error": {"code": "unknown_cmd", "msg": cmd}}]


class VirtualPeer:
    """Il Polpo virtuale dall'altra parte del Bluetooth finto (per i trasferimenti di file)."""

    def __init__(self, dev, seed: int = 7) -> None:
        self.dev = dev
        self.rng = random.Random(seed)
        self.client: FakeBleakClient | None = None

    def received(self, chunk: bytes, client: FakeBleakClient) -> None:
        if self.client is None:
            self.client = client
            self.dev.attach(self._out)
        self.dev.feed(chunk)

    def _out(self, line: bytes) -> None:
        c = self.client
        if c is None:
            return
        for part in split_random(line + b"\n", self.rng, c.chunk_limit()):
            c.notify(part)


class FakeScanner:
    def __init__(self, found: list[tuple[str, str, int | None, list[str]]] | None = None, error: Exception | None = None) -> None:
        self.found = found or []
        self.error = error
        self.kwargs: dict = {}

    async def discover(self, timeout: float = 5.0, **kwargs):
        self.kwargs = {"timeout": timeout, **kwargs}
        if self.error is not None:
            raise self.error
        out = {}
        for address, name, rssi, uuids in self.found:
            dev = SimpleNamespace(address=address, name=name)
            adv = SimpleNamespace(local_name=name, rssi=rssi, service_uuids=uuids)
            out[address] = (dev, adv)
        return out
