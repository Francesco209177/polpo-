"""Polpo Link via Bluetooth senza Bluetooth vero: client bleak e Polpo finti (``fake_ble``)."""

import json
import os
import random
import threading
import time
from concurrent.futures import Future

import pytest
from bleak.exc import (
    BleakBluetoothNotAvailableError,
    BleakBluetoothNotAvailableReason,
    BleakCharacteristicNotFoundError,
    BleakDBusError,
    BleakDeviceNotFoundError,
    BleakError,
    BleakGATTProtocolError,
)

from polpo_studio.core.activity import ActivityLog, Notifications
from polpo_studio.core.events import EventBus
from polpo_studio.core.hardware import HardwareState
from polpo_studio.core.settings import Settings
from polpo_studio.devices.link_ble import (
    RX_UUID,
    SERVICE_UUID,
    TX_UUID,
    BleLinkTransport,
    PolpoVicino,
    cerca_polpo,
    spiega_errore_ble,
)
from polpo_studio.devices.link_client import LinkError, PolpoLinkClient, State
from polpo_studio.devices.manager import DeviceManager
from polpo_studio.devices.transport import TransportError
from polpo_studio.devices.virtual_polpo import VirtualPolpo

from .fake_ble import FakePolpo, FakeScanner, VirtualPeer, client_factory, split_random

ADDR = "AA:BB:CC:DD:1A:2B"


def wait(pred, timeout=3.0):
    end = time.monotonic() + timeout
    while not pred():
        if time.monotonic() > end:
            raise AssertionError("condizione non raggiunta in tempo")
        time.sleep(0.005)


class Lines:
    def __init__(self):
        self.items = []
        self.lock = threading.Lock()

    def __call__(self, line):
        with self.lock:
            self.items.append(line)


def open_transport(**kw):
    fac = client_factory(**kw)
    t = BleLinkTransport(ADDR, name="Polpo-1A2B", client_factory=fac)
    lines, closed = Lines(), []
    t.open(lines, closed.append)
    return t, fac.made[0], lines, closed


def ble_threads():
    return [th for th in threading.enumerate() if th.name.startswith("bluetooth") and th.is_alive()]


@pytest.fixture(autouse=True)
def _no_leaked_threads():
    before = set(ble_threads())
    yield
    wait(lambda: not (set(ble_threads()) - before), timeout=3)


# ---------------- scrittura: pezzi da MTU − 3 ----------------


@pytest.mark.parametrize("mtu,length", [(23, 50), (23, 2047), (247, 243), (247, 244), (247, 600), (185, 1000)])
def test_write_line_is_split_into_mtu_minus_3_chunks(mtu, length):
    rng = random.Random(length)
    line = bytes(rng.choice(b"abcdefghij{}:,\"0123456789") for _ in range(length))
    peer = FakePolpo()
    t, fake, _lines, _closed = open_transport(peer=peer, mtu=mtu)
    try:
        assert t.mtu == mtu and t.chunk_size == mtu - 3
        t.write_line(line)
        sizes = [len(d) for _u, d, _r in fake.writes]
        step, total = mtu - 3, length + 1
        assert sizes == [step] * (total // step) + ([total % step] if total % step else [])
        assert all(u == RX_UUID and r is True for u, _d, r in fake.writes)  # sempre con risposta
        assert b"".join(d for _u, d, _r in fake.writes) == line + b"\n"
        assert peer.lines == [line]
    finally:
        t.close()


def test_unknown_mtu_falls_back_to_23():
    t, fake, _l, _c = open_transport(peer=FakePolpo(), mtu=0, char_mtu=0)
    try:
        assert t.mtu == 23
        t.write_line(b"x" * 45)
        assert [len(d) for _u, d, _r in fake.writes] == [20, 20, 6]
    finally:
        t.close()


def test_bluez_mtu_is_acquired_before_notifications():
    # BlueZ < 5.62: la caratteristica non dice la MTU e mtu_size vale 23 finché non si chiama _acquire_mtu()
    t, fake, _l, _c = open_transport(peer=FakePolpo(), mtu=23, char_mtu=23, bluez={"value": 247})
    try:
        assert t.mtu == 247
        assert fake.calls.index("acquire_mtu") < fake.calls.index(("start_notify", TX_UUID))
        assert fake.default_mtu_reads == 0  # mai letta quando bleak darebbe l'avviso
    finally:
        t.close()


def test_bluez_mtu_failure_keeps_23():
    t, fake, _l, _c = open_transport(peer=FakePolpo(), mtu=23, char_mtu=23, bluez={"fail": BleakError("NotPermitted")})
    try:
        assert "acquire_mtu" in fake.calls and t.mtu == 23 and t.chunk_size == 20
    finally:
        t.close()


def test_bluez_characteristic_mtu_avoids_acquire():
    # BlueZ ≥ 5.62: la proprietà «MTU» della caratteristica basta
    t, fake, _l, _c = open_transport(peer=FakePolpo(), mtu=23, char_mtu=247, bluez={"value": 100})
    try:
        assert t.mtu == 247 and "acquire_mtu" not in fake.calls
    finally:
        t.close()


def test_mtu_growing_after_connect_is_used():
    peer = FakePolpo()
    t, fake, _l, _c = open_transport(peer=peer, mtu=23)
    try:
        fake.mtu = fake.char_mtu = 247  # Windows aggiorna la MTU poco dopo il collegamento
        t.write_line(b"y" * 300)
        assert [len(d) for _u, d, _r in fake.writes] == [244, 57]
        assert peer.lines == [b"y" * 300]
    finally:
        t.close()


def test_writes_from_many_threads_never_interleave():
    peer = FakePolpo()
    t, fake, _l, _c = open_transport(peer=peer, mtu=23, write_delay=0.001)
    lines = [bytes([65 + i]) * 100 for i in range(8)]  # 6 pezzi ciascuna
    try:
        threads = [threading.Thread(target=t.write_line, args=(ln,)) for ln in lines]
        for th in threads:
            th.start()
        for th in threads:
            th.join(10)
        assert sorted(peer.lines) == sorted(lines)  # ogni riga intera: nessun pezzo infilato tra quelli di un'altra
        assert fake.max_inflight == 1  # un pezzo alla volta, aspettando la risposta
        assert len(fake.writes) == 8 * 6
    finally:
        t.close()


def test_write_failure_raises_transport_error():
    t, fake, _l, _c = open_transport(peer=FakePolpo())
    try:
        fake.fail_write = BleakGATTProtocolError(0x05)
        with pytest.raises(TransportError) as e:
            t.write_line(b"ciao")
        assert "non è abbinato" in str(e.value)
    finally:
        t.close()


# ---------------- ricezione: notifiche riunite fino a \n ----------------


@pytest.mark.parametrize("seed", range(6))
def test_notifications_split_anywhere_are_reassembled(seed):
    t, fake, lines, _c = open_transport(mtu=247)
    rng = random.Random(seed)
    expected = [json.dumps({"id": i, "ok": True, "data": {"x": "é" * rng.randint(0, 300)}}).encode() for i in range(5)]
    stream = b"".join(e + (b"\r\n" if i % 2 else b"\n") for i, e in enumerate(expected))
    try:
        for part in split_random(stream, rng, rng.choice([1, 3, 20, 244, 2000])):
            fake.notify(part)
        wait(lambda: len(lines.items) == len(expected))
        assert lines.items == expected
    finally:
        t.close()


def test_writing_from_on_line_does_not_deadlock():
    # il client manda la richiesta successiva dentro on_line (come PolpoLinkClient._complete)
    peer = FakePolpo()
    fac = client_factory(peer=peer, mtu=23)
    t = BleLinkTransport(ADDR, client_factory=fac)
    t.open(lambda line: t.write_line(b"risposta a " + line), lambda _r: None)
    try:
        fac.made[0].notify(b"domanda\n")
        wait(lambda: peer.lines == [b"risposta a domanda"])
    finally:
        t.close()


# ---------------- chiusura ----------------


def test_remote_disconnect_reports_unplugged_once():
    t, fake, _l, closed = open_transport(peer=FakePolpo())
    fake.drop()
    fake.drop(force=True)  # una seconda notifica di bleak non conta
    wait(lambda: closed == ["unplugged"])
    t._disconnesso(fake)  # nemmeno una in ritardo
    time.sleep(0.05)
    with pytest.raises(TransportError):
        t.write_line(b"ping")
    t.close()
    t.close()
    assert closed == ["unplugged"]
    wait(lambda: fake.loop.is_closed())


def test_close_is_idempotent_and_silent():
    t, fake, _l, closed = open_transport(peer=FakePolpo())
    t.close()
    t.close()
    assert closed == []  # come la seriale: close() non chiama on_closed
    assert ("stop_notify", TX_UUID) in fake.calls and fake.calls.count("disconnect") == 1
    assert fake.loop.is_closed()
    with pytest.raises(TransportError):
        t.write_line(b"x")
    with pytest.raises(TransportError):
        t.open(lambda _l: None, lambda _r: None)  # un trasporto chiuso non si riapre


# ---------------- errori all'apertura ----------------


@pytest.mark.parametrize(
    "kw,text",
    [
        ({"fail_connect": BleakDeviceNotFoundError(ADDR, f"Device with address {ADDR} was not found.")}, "Polpo non trovato"),
        ({"fail_notify": BleakGATTProtocolError(0x05)}, "non è abbinato"),
        ({"fail_notify": BleakDBusError("org.bluez.Error.NotPermitted", ["Not paired"])}, "non è abbinato"),
        ({"fail_connect": BleakBluetoothNotAvailableError("spento", BleakBluetoothNotAvailableReason.POWERED_OFF)}, "spento"),
        ({"with_service": False}, "Polpo Link"),
    ],
)
def test_open_errors_become_plain_italian(kw, text):
    fac = client_factory(**kw)
    t = BleLinkTransport(ADDR, client_factory=fac)
    closed = []
    with pytest.raises(TransportError) as e:
        t.open(lambda _l: None, closed.append)
    assert text in str(e.value)
    assert closed == []
    fake = fac.made[0]
    if "fail_connect" not in kw:
        assert "disconnect" in fake.calls and not fake.connected
    wait(lambda: fake.loop.is_closed())


@pytest.mark.parametrize(
    "exc,text",
    [
        (BleakDeviceNotFoundError(ADDR, "not found"), "Polpo non trovato"),
        (BleakError("Could not get GATT services: Unreachable"), "Polpo non trovato"),
        (BleakGATTProtocolError(0x05), "non è abbinato"),
        (BleakGATTProtocolError(0x0F), "non è abbinato"),
        (BleakDBusError("org.bluez.Error.Failed", ["Operation failed with ATT error: 0x05"]), "non è abbinato"),
        (BleakError("Could not write value b'' to characteristic 0012: Access Denied"), "non è abbinato"),
        (BleakDBusError("org.bluez.Error.AuthenticationFailed", ["Authentication Failed"]), "Abbinamento non riuscito"),
        (BleakError("Could not pair with device: AUTHENTICATION_FAILURE"), "Abbinamento non riuscito"),
        (BleakBluetoothNotAvailableError("off", BleakBluetoothNotAvailableReason.POWERED_OFF), "spento"),
        (BleakBluetoothNotAvailableError("no", BleakBluetoothNotAvailableReason.DENIED_BY_USER), "permesso"),
        (BleakError("No Bluetooth adapters found."), "spento o manca l'adattatore"),
        (BleakDBusError("org.bluez.Error.NotReady", ["Resource Not Ready"]), "spento"),
        (BleakDBusError("org.bluez.Error.Failed", ["le-connection-abort-by-local"]), "si è chiuso"),
        (BleakDBusError("org.bluez.Error.InProgress", ["In Progress"]), "occupato"),
        (BleakCharacteristicNotFoundError(RX_UUID), "Polpo Link"),
        (TimeoutError(), "non risponde"),
        (ImportError("bleak"), "bleak"),
        (RuntimeError("boh"), "Errore Bluetooth: boh"),
    ],
)
def test_errors_are_explained(exc, text):
    assert text in spiega_errore_ble(exc)


def test_errors_follow_the_language():
    from polpo_studio.core import i18n

    i18n.set_language("en")
    try:
        assert "not paired" in spiega_errore_ble(BleakGATTProtocolError(0x05))
    finally:
        i18n.set_language("it")


# ---------------- ricerca ----------------


def test_search_finds_only_polpos_nearest_first():
    sc = FakeScanner(
        [
            ("11:11:11:11:11:11", "Cuffie", -40, ["0000180f-0000-1000-8000-00805f9b34fb"]),
            ("22:22:22:22:AB:CD", "Polpo-ABCD", -80, [SERVICE_UUID]),
            ("33:33:33:33:12:34", "Polpo-1234", -55, []),  # UUID solo nella risposta alla scansione non ancora arrivata
            ("44:44:44:44:44:44", "", -60, [SERVICE_UUID.upper()]),
        ]
    )
    found = cerca_polpo(2.0, scanner=sc)
    assert sc.kwargs == {"timeout": 2.0, "return_adv": True, "service_uuids": [SERVICE_UUID]}
    assert found == [
        PolpoVicino("33:33:33:33:12:34", "Polpo-1234", -55),
        PolpoVicino("44:44:44:44:44:44", "44:44:44:44:44:44", -60),
        PolpoVicino("22:22:22:22:AB:CD", "Polpo-ABCD", -80),
    ]


def test_search_errors_are_explained():
    sc = FakeScanner(error=BleakBluetoothNotAvailableError("off", BleakBluetoothNotAvailableReason.POWERED_OFF))
    with pytest.raises(TransportError) as e:
        cerca_polpo(1.0, scanner=sc)
    assert "spento" in str(e.value)


# ---------------- PolpoLinkClient attraverso il Bluetooth finto ----------------


def make_link(peer, **kw):
    fac = client_factory(peer=peer, **kw)
    t = BleLinkTransport(ADDR, name="Polpo-1A2B", client_factory=fac)
    states = []
    c = PolpoLinkClient(t, ping_interval=0.2, on_state=lambda st, why: states.append((st, why)), busy_retry=0.05)
    c.open()
    return c, fac.made[0], states


@pytest.mark.parametrize("mtu", [23, 247])
def test_client_ping_hello_info_busy_bye(mtu):
    peer = FakePolpo(busy=2)
    c, fake, states = make_link(peer, mtu=mtu)
    try:
        assert c.probe() == {"pong": True, "proto": 1}
        info = c.hello()
        assert info["via"] == "ble" and c.state == State.CONNECTED and not c.simulated
        assert c.call("info")["via"] == "ble"  # due «occupato», poi la risposta
        assert peer.requests.count("info") == 3
        assert max(len(d) for _u, d, _r in fake.writes) <= mtu - 3
    finally:
        c.close()
    assert "bye" in peer.requests and not fake.connected
    assert (State.CLOSED, "scollegato") not in states


def test_client_sees_bluetooth_drop_as_unplug():
    peer = FakePolpo(silent=("diag",))
    c, fake, states = make_link(peer)
    c.hello()
    fut = c.request("diag")
    fake.drop()
    with pytest.raises(LinkError) as e:
        fut.result(timeout=3)
    assert e.value.code == "closed"
    wait(lambda: c.state == State.CLOSED)
    assert states[-1] == (State.CLOSED, "scollegato")
    c.close()  # dopo la caduta: nessun errore, nessuna seconda notifica


def test_client_write_error_fails_the_request():
    c, fake, _states = make_link(FakePolpo())
    try:
        c.hello()
        fake.fail_write = BleakGATTProtocolError(0x05)
        with pytest.raises(LinkError) as e:
            c.call("info")
        assert e.value.code == "io_error" and "abbinato" in str(e.value)
    finally:
        c.close(send_bye=False)


@pytest.mark.parametrize("size", [0, 768, 2000])
def test_file_roundtrip_with_virtual_polpo_over_small_mtu(size):
    # le righe di fs.write superano 1 KB: con MTU 23 diventano decine di pezzi
    dev = VirtualPolpo(time_scale=0.01, latency=0.0, auto_confirm_delay=0.05)
    c, fake, _states = make_link(VirtualPeer(dev), mtu=23)
    try:
        c.hello()
        data = os.urandom(size)
        c.write_file("/polpo/logs/ble.bin", data)
        assert dev.files["/polpo/logs/ble.bin"] == data
        assert c.read_file("/polpo/logs/ble.bin") == data
        assert all(len(d) <= 20 for _u, d, _r in fake.writes)
    finally:
        c.close()
        dev.shutdown()


# ---------------- gestore e impostazioni ----------------


@pytest.fixture
def manager(tmp_path):
    m = DeviceManager(EventBus(), Settings(tmp_path / "impostazioni.json"), HardwareState(), ActivityLog(), Notifications())
    yield m
    m.shutdown()


def test_manager_connects_via_bluetooth_and_remembers(manager):
    fac = client_factory(peer=FakePolpo())
    manager.ble_options = {"client_factory": fac}
    info = manager.connect_ble(ADDR, "Polpo-1A2B").result(timeout=10)
    assert info["via"] == "ble" and manager.connected and manager.via == "ble"
    assert manager.describe() == "Collegato via Bluetooth: Polpo-1A2B"
    s = manager.settings
    assert (s.get("last_ble_address"), s.get("last_ble_name"), s.get("last_via")) == (ADDR, "Polpo-1A2B", "ble")
    assert any("via Bluetooth" in e.message for e in manager.activity.entries())
    fac.made[0].drop()
    wait(lambda: not manager.connected)
    wait(lambda: any("Bluetooth con il Polpo si è interrotto" in e.message for e in manager.activity.entries()))


def test_manager_bluetooth_failure_is_explained(manager):
    manager.ble_options = {"client_factory": client_factory(fail_notify=BleakGATTProtocolError(0x05))}
    with pytest.raises(LinkError) as e:
        manager.connect_ble(ADDR, "Polpo-1A2B").result(timeout=10)
    assert e.value.code == "io_error" and "Abbina un dispositivo" in str(e.value)
    assert manager.client is None and manager.settings.get("last_ble_address") == ""


def test_manager_search(manager):
    manager.ble_scanner = FakeScanner([(ADDR, "Polpo-1A2B", -50, [SERVICE_UUID])])
    assert manager.search_ble(0.1).result(timeout=5) == [PolpoVicino(ADDR, "Polpo-1A2B", -50)]


def test_settings_migrate_to_bluetooth_fields(tmp_path):
    p = tmp_path / "impostazioni.json"
    p.write_text(json.dumps({"theme": "chiaro", "last_port": "/dev/ttyACM0"}), encoding="utf-8")  # file della 0.5
    s = Settings(p)
    assert (s.get("last_port"), s.get("last_ble_address"), s.get("last_ble_name"), s.get("last_via")) == ("/dev/ttyACM0", "", "", "usb")
    p.write_text(json.dumps({"last_via": "seriale", "last_ble_address": 42}), encoding="utf-8")
    s = Settings(p)
    assert s.get("last_via") == "usb" and s.get("last_ble_address") == ""
    s.set("last_ble_address", ADDR)
    assert Settings(p).get("last_ble_address") == ADDR


# ---------------- interfaccia ----------------


def done_future(value=None, exc=None):
    f = Future()
    if exc is not None:
        f.set_exception(exc)
    else:
        f.set_result(value)
    return f


def test_connect_dialog_bluetooth_tab(qtbot):
    from PySide6.QtWidgets import QDialogButtonBox, QLabel

    from polpo_studio.app.connect_dialog import ConnectDialog

    found = [PolpoVicino(ADDR, "Polpo-1A2B", -60), PolpoVicino("AA:BB:CC:DD:99:01", "Polpo-9901", -80)]

    def search(seconds):
        f = Future()
        threading.Timer(0.05, lambda: f.set_result(found)).start()  # arriva da un altro thread, come quella vera
        return f

    dlg = ConnectDialog(None, "", via="ble", last_ble=("AA:BB:CC:DD:99:01", "Polpo-9901"), search_ble=search)
    qtbot.addWidget(dlg)
    ok = dlg.buttons.button(QDialogButtonBox.StandardButton.Ok)
    assert dlg.selected_via() == "ble"
    assert dlg.selected_ble() == ("AA:BB:CC:DD:99:01", "Polpo-9901") and ok.isEnabled()  # l'ultimo usato
    text = " ".join(lb.text() for lb in dlg.findChildren(QLabel))
    for needed in ("Polpo via Bluetooth", "Abbina un dispositivo", "6 cifre", "Sperimentale"):
        assert needed in text
    dlg.ble_search_btn.click()
    assert not dlg.ble_search_btn.isEnabled()
    qtbot.waitUntil(lambda: dlg.ble_list.count() == 2 and dlg.ble_search_btn.isEnabled(), timeout=3000)
    assert dlg.selected_ble() == ("AA:BB:CC:DD:99:01", "Polpo-9901")  # resta scelto
    dlg.ble_list.setCurrentRow(0)
    assert dlg.selected_ble() == (ADDR, "Polpo-1A2B") and ok.isEnabled()
    dlg.tabs.setCurrentIndex(0)
    assert dlg.selected_via() == "usb" and ok.isEnabled() == bool(dlg.selected_port())


def test_connect_dialog_search_problems(qtbot):
    from PySide6.QtWidgets import QDialogButtonBox

    from polpo_studio.app.connect_dialog import ConnectDialog

    results = [done_future(exc=TransportError("Il Bluetooth del computer è spento")), done_future([])]
    dlg = ConnectDialog(None, "", via="ble", search_ble=lambda _s: results.pop(0))
    qtbot.addWidget(dlg)
    assert not dlg.buttons.button(QDialogButtonBox.StandardButton.Ok).isEnabled()
    dlg.search_ble()
    qtbot.waitUntil(lambda: "spento" in dlg.ble_hint.text(), timeout=3000)
    dlg.search_ble()
    qtbot.waitUntil(lambda: "Nessun Polpo trovato" in dlg.ble_hint.text(), timeout=3000)
    assert dlg.ble_list.count() == 0 and not dlg.buttons.button(QDialogButtonBox.StandardButton.Ok).isEnabled()
    no_search = ConnectDialog(None, "", via="ble")
    qtbot.addWidget(no_search)
    assert not no_search.ble_search_btn.isEnabled()


def test_main_window_connects_via_bluetooth(qtbot, tmp_path):
    from polpo_studio.app.context import AppContext
    from polpo_studio.app.main_window import MainWindow

    ctx = AppContext.create(tmp_path / "dati", kdf_n=2**10)
    ctx.vault.create("frase di prova abbastanza lunga")
    ctx.on_unlocked()
    ctx.devices.ble_options = {"client_factory": client_factory(peer=FakePolpo())}
    ctx.devices.ble_scanner = FakeScanner([(ADDR, "Polpo-1A2B", -50, [SERVICE_UUID])])
    win = MainWindow(ctx)
    qtbot.addWidget(win)
    win.show()
    assert "connect_ble" in win.qactions
    dlg = win.make_connect_dialog("ble")
    qtbot.addWidget(dlg)
    dlg.search_ble()
    qtbot.waitUntil(lambda: dlg.ble_list.count() == 1 and dlg.selected_ble()[0] == ADDR, timeout=8000)
    win.connect_from_dialog(dlg)
    qtbot.waitUntil(lambda: ctx.devices.connected, timeout=8000)
    qtbot.waitUntil(lambda: "Collegato via Bluetooth: Polpo-1A2B" in win.st_conn.text(), timeout=3000)
    dash = win.pages["home"]
    qtbot.waitUntil(lambda: "Collegamento: Bluetooth" in dash.polpo_details.text(), timeout=3000)
    assert "via Bluetooth" in win.windowTitle() and not win.st_sim.isVisible()
    assert ctx.settings.get("last_via") == "ble"
    again = win.make_connect_dialog("ble")  # la volta dopo propone il Polpo usato
    qtbot.addWidget(again)
    assert again.selected_ble() == (ADDR, "Polpo-1A2B")
    win.disconnect()
    qtbot.waitUntil(lambda: ctx.devices.client is None, timeout=3000)
    win.close()
