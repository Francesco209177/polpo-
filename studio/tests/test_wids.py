"""Sentinella Wi-Fi: parte pura (protocols/wids.py), Polpo virtuale (wids.*) e strumento del modulo (senza schermo)."""

import json

import pytest
from PySide6.QtWidgets import QTableWidgetItem

from polpo_studio.core import i18n
from polpo_studio.core.capability import Status, evaluate
from polpo_studio.core.catalog import MODULE_IDS
from polpo_studio.devices.virtual_polpo import VirtualPolpo
from polpo_studio.protocols import link
from polpo_studio.protocols import wids as W

from .helpers import LineCollector, send

FAST = dict(time_scale=0.01, latency=0.0, auto_confirm_delay=0.05)
CASA = "Rete simulata - casa"

# ---------------- parte pura ----------------


def test_bssid_normalized_and_only_routers():
    assert W.normalizza_bssid("aa-bb-cc-dd-ee-f0") == "AA:BB:CC:DD:EE:F0"
    assert W.normalizza_bssid(" 02aabbccddee\n") == "02:AA:BB:CC:DD:EE"
    assert W.normalizza_bssid("02:AA:BB:CC:DD:EE") == "02:AA:BB:CC:DD:EE"
    for bad in ("FF:FF:FF:FF:FF:FF", "01:00:5E:00:00:01", "00:00:00:00:00:00", "02:AA-BB:CC:DD:EE", "02:AA:BB:CC:DD", "02:AA:BB:CC:DD:EG", "", None, 5, "02:AA:BB:CC:DD:EE\n:"):
        assert W.normalizza_bssid(bad) is None, bad


def test_alarm_descriptions_in_italian_and_english():
    a = W.allarme({"type": "deauth", "ssid": "Casa", "bssid": "02:00:00:00:10:01", "channel": 6, "count": 25, "rssi": -48, "t_s": 3725})
    assert W.descrizione(a) == "Qualcuno sta buttando giù la rete «Casa»"
    assert W.descrizione(a, "en") == "Someone is knocking the network “Casa” offline"
    assert W.riga_allarme(a) == ["1:02:05", "Disconnessioni forzate", "Qualcuno sta buttando giù la rete «Casa»", "02:00:00:00:10:01", "6", "-48 dBm", "25 trame di disconnessione"]
    assert W.testo_allarme(a) == "[1:02:05] Qualcuno sta buttando giù la rete «Casa» · canale 6 · 25 trame di disconnessione · -48 dBm"
    twin = W.allarme({"type": "twin", "ssid": "Casa", "bssid": "02:00:00:00:66:01", "count": 1}, simulato=True)
    assert W.descrizione(twin) == "Rete gemella di «Casa» con sicurezza più debole"
    assert W.testo_allarme(twin).endswith("1 trama · SIMULATO")
    imp = W.allarme({"type": "impostor", "ssid": "", "bssid": "02:00:00:00:66:02"})
    assert W.descrizione(imp) == "Qualcuno imita la tua rete senza nome (02:00:00:00:66:02)"
    flood = W.allarme({"type": "beacon_flood", "count": 31, "t_s": 5})
    assert W.descrizione(flood) == "Centinaia di reti finte" and W.conteggio(flood) == "31 reti nuove"
    strange = W.allarme({"type": "boh\n", "ssid": "x\ty", "bssid": "nope", "channel": 99, "rssi": 5.0, "t_s": -1, "count": True})
    assert strange == {"type": "boh\n", "ssid": "x\ty", "bssid": "", "channel": 0, "count": 0, "rssi": 5, "t_s": 0, "simulated": False}
    assert W.descrizione(strange) == "Allarme sconosciuto «boh�» sulla rete «x�y»"
    assert "aggiorna Polpo Studio" in W.consiglio("boh")
    for t in W.TIPI:
        assert W.consiglio(t) and W.consiglio(t, "en") != W.consiglio(t)
    assert W.riassunto_allarmi([a, twin, twin, flood, strange]) == "5 allarmi: 1 attacco di disconnessione, 2 reti gemelle, 1 valanga di reti finte, 1 altro."
    assert W.riassunto_allarmi([]) == "Nessun allarme."


def test_merge_alarms_without_duplicates():
    a = W.allarme({"type": "deauth", "bssid": "02:00:00:00:10:01", "t_s": 4, "count": 12})
    b = W.allarme({"type": "twin", "bssid": "02:00:00:00:66:01", "t_s": 4, "count": 1})
    assert W.unisci_allarmi([a], [dict(a), b]) == [a, b]
    many = [W.allarme({"type": "deauth", "t_s": i}) for i in range(10)]
    assert W.unisci_allarmi(many[:6], many[4:], massimo=5) == many[5:]


def test_state_networks_and_channels():
    st = W.stato({
        "active": True, "channel": 6, "frames": 300,
        "networks": [
            {"ssid": "A", "bssid": "02:00:00:00:00:01", "channel": 6, "auth": "wpa2", "rssi": -50},
            {"ssid": "", "bssid": "02:00:00:00:00:02", "channel": 1, "auth": "boh", "rssi": -70, "mine": True},
            {"ssid": "C", "bssid": "02:00:00:00:00:03", "channel": 11, "auth": "open", "rssi": -40},
        ],
        "channels": [{"channel": 6, "networks": 1, "frames": 200}, {"channel": 1, "networks": 1, "frames": 50}, {"channel": 1, "frames": 9}, {"channel": 0}, "x"],
        "alarms": [{"type": "deauth"}] * 25,
    })  # fmt: skip
    assert st["active"] and len(st["channels"]) == 13 and len(st["alarms"]) == 20
    assert [r[0] for r in W.righe_reti(st["networks"])] == ["(nascosta)", "C", "A"]
    assert W.righe_reti(st["networks"])[0][3:] == ["sconosciuta", "-70 dBm", "sì"]
    assert W.righe_reti(st["networks"], "en")[0][0] == "(hidden)"
    righe = W.righe_canali(st["channels"], 6)
    assert righe[5] == ["6 ◀", "1", "200", "█" * 20] and righe[0] == ["1", "1", "50", "█" * 5] and righe[1] == ["2", "0", "0", ""]
    assert W.canale_consigliato(st["channels"]) == 11
    assert W.canale_consigliato(W.canali([])) is None
    assert "canale più libero è il 11" in W.testo_canale_consigliato(11)
    assert W.testo_statistiche(W.statistiche({"frames": 1, "networks": 2, "channel": 3})) == "1 trama di gestione · 2 reti · canale 3 (li ascolta tutti, da 1 a 13)"
    assert W.testo_statistiche(W.statistiche({"frames": 5, "networks": 1, "channel": 9}), 9, "en") == "5 management frames · 1 network · channel 9"


def test_my_networks_file():
    raw = json.dumps([
        {"ssid": "Casa", "bssids": ["02:00:00:00:10:01", "02-00-00-00-10-01", "zz", 7]},
        {"ssid": "Casa", "bssids": ["02:00:00:00:10:04"]},
        {"ssid": "", "bssids": ["02:00:00:00:10:05"]},
        {"ssid": "x" * 33, "bssids": ["02:00:00:00:10:05"]},
        {"ssid": "Vuota", "bssids": []},
        "rete",
    ])  # fmt: skip
    res = W.leggi_mie_reti(raw.encode())
    assert res["reti"] == [{"ssid": "Casa", "bssids": ["02:00:00:00:10:01", "02:00:00:00:10:04"]}]
    assert len(res["avvisi"]) == 7 and "«zz» non è il BSSID di un router" in res["avvisi"][0]
    testo = W.scrivi_mie_reti(res["reti"])
    assert W.leggi_mie_reti(testo) == {"reti": res["reti"], "avvisi": []}
    assert W.leggi_mie_reti(b"") == {"reti": [], "avvisi": []} and W.leggi_mie_reti("﻿[]") == {"reti": [], "avvisi": []}
    for bad in (b"\xff", b"{", b"[NaN]", b'{"ssid": "x"}', b"[" * 40 + b"]" * 40):
        with pytest.raises(W.MieRetiNonValide):
            W.leggi_mie_reti(bad)
    # limiti: 8 reti, 4 BSSID
    tante = [{"ssid": f"R{i}", "bssids": [f"02:00:00:00:{i:02X}:{j:02X}" for j in range(6)]} for i in range(10)]
    res = W.normalizza_mie_reti(tante)
    assert len(res["reti"]) == 8 and all(len(r["bssids"]) == 4 for r in res["reti"])
    assert res["avvisi"][-1] == "Al massimo 8 reti: tolte le ultime (2)."


def test_add_and_remove_my_networks():
    r = W.aggiungi_rete([], "Casa", "02:00:00:00:10:01")
    r = W.aggiungi_rete(r, "Casa", "02-00-00-00-10-02")
    assert W.aggiungi_rete(r, "Casa", "02:00:00:00:10:02") == r
    assert r == [{"ssid": "Casa", "bssids": ["02:00:00:00:10:01", "02:00:00:00:10:02"]}]
    with pytest.raises(W.MieRetiNonValide, match="non è il BSSID"):
        W.aggiungi_rete(r, "Casa", "FF:FF:FF:FF:FF:FF")
    with pytest.raises(W.MieRetiNonValide, match="Manca il nome"):
        W.aggiungi_rete(r, "", "02:00:00:00:10:03")
    for i in (3, 4):
        r = W.aggiungi_rete(r, "Casa", f"02:00:00:00:10:0{i}")
    with pytest.raises(W.MieRetiNonValide, match="già 4 BSSID"):
        W.aggiungi_rete(r, "Casa", "02:00:00:00:10:09")
    for i in range(7):
        r = W.aggiungi_rete(r, f"R{i}", "02:00:00:00:20:01")
    with pytest.raises(W.MieRetiNonValide, match="già 8 reti"):
        W.aggiungi_rete(r, "Troppe", "02:00:00:00:20:01")
    r = W.togli_bssid(r, "R0", "02:00:00:00:20:01")
    assert len(r) == 7 and W.togli_rete(r, "Casa")[0]["ssid"] == "R1"
    assert W.testo_mie_reti(r[:2]) == "«Casa» (4 router), «R1» (1 router)"


def test_start_arguments():
    assert W.argomenti_avvio(0) == {"channel": 0}
    assert W.argomenti_avvio(13, []) == {"channel": 13, "mine": []}
    assert W.argomenti_avvio(6, [{"ssid": "A", "bssids": ["02-00-00-00-00-01"]}, {"ssid": "", "bssids": []}]) == {"channel": 6, "mine": [{"ssid": "A", "bssids": ["02:00:00:00:00:01"]}]}
    assert W.argomenti_avvio(1.0) == {"channel": 1}  # come in JavaScript, dove 1.0 e 1 sono lo stesso numero
    for bad in (-1, 14, True, 1.5, "1", None):
        with pytest.raises(W.ArgomentoNonValido):
            W.argomenti_avvio(bad)
    # anche con 8 reti al limite la richiesta sta in una riga di Polpo Link
    reti = [{"ssid": "é" * 16, "bssids": [f"02:00:00:00:{i:02X}:{j:02X}" for j in range(4)]} for i in range(8)]
    line = link.encode({"id": 4294967295, "cmd": "wids.start", "args": W.argomenti_avvio(0, reti)})
    assert len(line) <= link.MAX_LINE


def test_report_and_csv():
    a = W.allarme({"type": "twin", "ssid": '=SOMMA(1;2),"x"', "bssid": "02:00:00:00:66:01", "channel": 6, "count": 1, "rssi": -41, "t_s": 12}, True)
    csv = W.csv_allarmi([a])
    righe = csv.splitlines()
    assert righe[0] == ",".join(W.INTESTAZIONE_CSV)
    assert righe[1] == '12,0:12,twin,"Rete gemella di «=SOMMA(1;2),""x""» con sicurezza più debole","\'=SOMMA(1;2),""x""",02:00:00:00:66:01,6,-41,1,sì'
    t = W.testo_rapporto([a], creato="30/11/2026 10:00", firmware="0.7.0", mie_reti=[{"ssid": "Casa", "bssids": ["02:00:00:00:10:01"]}])
    assert "SIMULATI" in t and "1 allarme: 1 rete gemella." in t and "Che cosa fare" in t and "Le mie reti: «Casa» (1 router)." in t
    assert t.endswith(W.NOTA_PRIVACY + "\n")
    vuoto = W.testo_rapporto([], creato="x")
    assert "Nessun allarme." in vuoto and "SIMULATI" not in vuoto and "Che cosa fare" not in vuoto
    assert W.nome_file_rapporto("20261130-1000", "csv") == "sentinella-wifi-20261130-1000.csv"


def test_catalog_module():
    m = MODULE_IDS["wifi"]
    ids = [c.id for c in m.capabilities]
    assert ids == ["wifi.sentinel", "wifi.mine", "wifi.channels", "wifi.report", "wifi.attacks"]
    attacks = m.capabilities[-1]
    assert evaluate(attacks, {}).status == Status.NOT_AVAILABLE and "Esclusa per scelta" in str(attacks.unsupported)
    assert evaluate(m.capabilities[3], {}).status == Status.AVAILABLE  # il rapporto è solo software


# ---------------- Polpo virtuale ----------------


@pytest.fixture
def dev():
    d = VirtualPolpo(**FAST)
    out = LineCollector()
    d.attach(out)
    d.out = out
    send(d, 1, "hello", {"client": "test"})
    assert out.reply(1)["ok"]
    yield d
    d.shutdown()


def alarm(dev, kind, bssid=None, timeout=5.0):
    return dev.out.wait_for(lambda m: m.get("ev") == "wids.alarm" and m["data"]["type"] == kind and (bssid is None or m["data"]["bssid"] == bssid), timeout)["data"]


def test_virtual_sentinel_start_state_stop(dev):
    send(dev, 2, "wids.state")
    st = dev.out.reply(2)["data"]
    assert st["active"] is False and len(st["channels"]) == 13 and st["simulated"] is True
    send(dev, 3, "wids.start", {"channel": 0})
    assert dev.out.reply(3) == {"id": 3, "ok": True, "data": {"channel": 0, "simulated": True}}
    send(dev, 4, "wids.start", {"channel": 0})
    assert dev.out.reply(4)["error"] == {"code": "busy", "msg": "la Sentinella Wi-Fi è già accesa"}
    send(dev, 40, "wifi.scan")  # come il firmware: la radio sta ascoltando per la Sentinella
    assert dev.out.reply(40)["error"] == {"code": "busy", "msg": "la Sentinella Wi-Fi sta ascoltando: fermala con wids.stop"}
    stats = dev.out.event("wids.stats")["data"]
    assert set(stats) == {"frames", "networks", "channel", "simulated"} and 1 <= stats["channel"] <= 13
    dev.out.wait_for(lambda m: m.get("ev") == "wids.stats" and m["data"]["networks"] == 4, timeout=5)
    send(dev, 5, "wids.state")
    st = dev.out.reply(5)["data"]
    assert st["active"] and st["frames"] > 0 and {n["bssid"] for n in st["networks"]} == {"02:00:00:00:10:01", "02:00:00:00:10:02", "02:00:00:00:10:03", "02:00:00:00:10:04"}
    assert sum(c["networks"] for c in st["channels"]) == 4 and st["alarms"] == []  # la rete di casa ha due router con la stessa protezione: normale
    assert dev.wids_active
    send(dev, 6, "wids.stop")
    assert dev.out.reply(6)["ok"] and not dev.wids_active
    send(dev, 7, "wids.state")
    assert dev.out.reply(7)["data"]["active"] is False


def test_virtual_sentinel_rejects_bad_arguments(dev):
    for rid, args in enumerate([{"channel": 14}, {"channel": -1}, {"channel": "6"}, {"channel": True}, {"mine": "x"}, {"mine": [{"ssid": "", "bssids": []}]},
                                {"mine": [{"ssid": "A", "bssids": ["zz"]}]}, {"mine": [{"ssid": "A", "bssids": ["02:00:00:00:00:01"] * 5}]},
                                {"mine": [{"ssid": f"R{i}", "bssids": []} for i in range(9)]}, {"mine": ["A"]}], 10):  # fmt: skip
        send(dev, rid, "wids.start", args)
        assert dev.out.reply(rid)["error"]["code"] == "bad_args", args
    assert not dev.wids_active


def test_virtual_sentinel_attacks_raise_alarms(dev):
    send(dev, 2, "wids.start", {"channel": 6, "mine": [{"ssid": CASA, "bssids": ["02:00:00:00:10:01", "02:00:00:00:10:04"]}]})
    assert dev.out.reply(2)["ok"]
    assert dev.wids_attack("deauth") == "ok"
    a = alarm(dev, "deauth")
    assert a["ssid"] == CASA and a["bssid"] == "02:00:00:00:10:01" and a["channel"] == 6 and a["count"] >= 10 and a["simulated"] is True
    dev.wids_attack("twin")
    a = alarm(dev, "twin")
    assert a["bssid"] == "02:00:00:00:66:01" and a["ssid"] == CASA
    alarm(dev, "impostor", "02:00:00:00:66:01")  # la gemella usa anche il nome di una rete tua
    dev.wids_attack("impostor")
    a = alarm(dev, "impostor", "02:00:00:00:66:02")
    assert a["ssid"] == CASA
    dev.wids_attack("beacon_flood")
    a = alarm(dev, "beacon_flood")
    assert a["count"] >= 30 and a["ssid"].startswith("Rete finta")
    send(dev, 3, "wids.state")
    st = dev.out.reply(3)["data"]
    assert len(st["networks"]) == 40 and [x["type"] for x in st["alarms"]] == ["deauth", "twin", "impostor", "impostor", "beacon_flood"]
    mine = {n["bssid"]: n["mine"] for n in st["networks"]}
    assert mine["02:00:00:00:10:01"] is True and mine["02:00:00:00:66:02"] is False
    dev.wids_attack("calm")
    with pytest.raises(ValueError):
        dev.wids_attack("jam")


def test_virtual_sentinel_uses_my_networks_file_and_stops_with_session(dev):
    assert dev.wids_attack("impostor") == "no_mine"
    data = W.scrivi_mie_reti([{"ssid": "Laboratorio", "bssids": ["02:00:00:00:30:01"]}]).encode()
    send(dev, 2, "fs.write", {"path": W.PERCORSO_MIE_RETI, "offset": 0, "data": link.b64encode(data), "crc32": link.crc32(data), "final": True})
    assert dev.out.reply(2)["ok"]  # la cartella /polpo/wifi c'è, come sul Polpo
    assert dev.wids_attack("impostor") == "ok"
    send(dev, 3, "wids.start", {"channel": 0})
    assert dev.out.reply(3)["ok"]
    a = alarm(dev, "impostor", "02:00:00:00:66:02")
    assert a["ssid"] == "Laboratorio"
    send(dev, 4, "bye")
    assert dev.out.reply(4)["ok"]
    assert not dev.wids_active


def test_virtual_sentinel_needs_session():
    d = VirtualPolpo(**FAST)
    out = LineCollector()
    d.attach(out)
    send(d, 1, "wids.start", {"channel": 0})
    assert out.reply(1)["error"]["code"] == "not_connected"
    d.shutdown()


# ---------------- strumento del modulo ----------------


@pytest.fixture
def win(qtbot, tmp_path):
    from polpo_studio.app.main_window import MainWindow

    from .test_gui import make_ctx

    ctx = make_ctx(tmp_path / "dati")
    ctx.settings.set("virtual_confirm_dialog", False)
    ctx.devices.virtual_options = dict(time_scale=0.01, latency=0.0, auto_confirm_delay=0.3)
    w = MainWindow(ctx)
    qtbot.addWidget(w)
    w.show()
    yield w
    w.close()


def tool(win):
    win.show_page("wifi")
    return win.pages["wifi"].tools_box.itemAt(0).widget()


def test_tool_without_polpo(win, tmp_path):
    t = tool(win)
    assert not t.b_start.isEnabled() and not t.air.isVisible()
    t.start()
    assert "Collega prima il Polpo" in t.status.text()
    t.simulate("deauth")
    assert "solo con il Polpo virtuale" in t.status.text()
    rows = {r.cap.id: r.badge.property("status") for r in win.pages["wifi"].rows}
    assert rows["wifi.sentinel"] == Status.NEEDS_HARDWARE.value and rows["wifi.attacks"] == Status.NOT_AVAILABLE.value
    assert rows["wifi.report"] == Status.AVAILABLE.value
    assert t.export_csv(str(tmp_path / "vuoto.csv")) and (tmp_path / "vuoto.csv").read_text(encoding="utf-8") == ",".join(W.INTESTAZIONE_CSV) + "\n"


def test_tool_with_virtual_polpo(win, qtbot, tmp_path):
    from .test_gui import shot

    win.connect_virtual()
    qtbot.waitUntil(lambda: win.ctx.devices.connected, timeout=5000)
    t = tool(win)
    qtbot.waitUntil(lambda: t.b_start.isEnabled() and t.air.isVisibleTo(t), timeout=3000)
    qtbot.waitUntil(lambda: {r.cap.id: r.badge.property("status") for r in win.pages["wifi"].rows}["wifi.sentinel"] == Status.SIMULATED.value, timeout=3000)
    # le mie reti: sul Polpo virtuale non c'è ancora il file
    t.load_mine()
    qtbot.waitUntil(lambda: "non c'è ancora il file" in t.status.text(), timeout=3000)
    assert t.mine_loaded and t.mine == []
    t.start()
    qtbot.waitUntil(lambda: t.active and "Accesa" in t.state_line.text(), timeout=5000)
    dev = win.ctx.devices.virtual
    qtbot.waitUntil(lambda: len(dev._wids_state()["networks"]) == 4, timeout=5000)  # un giro di tutti i canali
    t.refresh()
    qtbot.waitUntil(lambda: t.net_table.rowCount() == 4, timeout=5000)
    assert "SIMULATO" in t.state_line.text()
    # «È mia»: la rete di casa più forte, poi salvata sul Polpo
    row = next(r for r in range(t.net_table.rowCount()) if t.net_table.item(r, 1).text() == "02:00:00:00:10:01")
    t.net_table.selectRow(row)
    t.add_selected_network()
    assert t.mine == [{"ssid": CASA, "bssids": ["02:00:00:00:10:01"]}] and t.tabs.currentIndex() == 3
    t.save_mine()
    qtbot.waitUntil(lambda: W.PERCORSO_MIE_RETI in dev.files, timeout=3000)
    assert W.leggi_mie_reti(dev.files[W.PERCORSO_MIE_RETI])["reti"] == t.mine
    # un attacco nell'aria simulata: allarme in tabella, nel registro e nelle notifiche
    t.simulate("twin")
    qtbot.waitUntil(lambda: any(a["type"] == "twin" for a in t.alarms), timeout=8000)
    assert any("Rete gemella di «Rete simulata - casa»" in t.alarm_table.item(r, 2).text() for r in range(t.alarm_table.rowCount()))
    assert all(a["simulated"] for a in t.alarms)
    assert any(e.category == "wifi" and e.simulated and "Rete gemella" in e.message for e in win.ctx.activity.entries())
    assert any("Rete gemella" in n.text for n in win.ctx.notifications.items())
    t.alarm_table.selectRow(0)
    assert "Che cosa fare" in t.advice.text()
    # la Sentinella si spegne e si riaccende con le mie reti: il ripetitore non dichiarato è un impostore
    t.stop()
    qtbot.waitUntil(lambda: not t.active and not dev.wids_active, timeout=3000)
    t.alarms = []
    t.start()
    qtbot.waitUntil(lambda: any(a["type"] == "impostor" and a["bssid"] == "02:00:00:00:10:04" for a in t.alarms), timeout=8000)
    t.simulate("deauth")
    qtbot.waitUntil(lambda: any(a["type"] == "deauth" for a in t.alarms), timeout=8000)
    t.tabs.setCurrentIndex(2)
    t.refresh()
    qtbot.waitUntil(lambda: any(t.chan_table.item(r, 2).text() != "0" for r in range(13)), timeout=3000)
    assert "canale più libero" in t.suggest.text()
    shot(win, "modulo_sentinella_wifi")
    # rapporto: cassaforte (diagnostica, SIMULATO), testo e CSV
    t.save_report()
    item = next(i for i in win.ctx.vault.items("diagnostica") if i.name.startswith("sentinella-wifi-"))
    assert item.simulated and item.meta["allarmi"] == len(t.alarms)
    text = win.ctx.vault.get(item.id).decode()
    assert "SIMULATI" in text and "Qualcuno sta buttando giù la rete «Rete simulata - casa»" in text and "Le mie reti: «Rete simulata - casa» (1 router)." in text
    assert t.export_text(str(tmp_path / "r.txt")) and (tmp_path / "r.txt").read_text(encoding="utf-8") == t.report_text()
    assert t.export_csv(str(tmp_path / "r.csv"))
    assert (tmp_path / "r.csv").read_text(encoding="utf-8").startswith("tempo_s,tempo,tipo,")
    # «Le mie reti» rilette dal Polpo
    t.mine_table.setRowCount(0)
    t.load_mine()
    qtbot.waitUntil(lambda: t.mine_table.rowCount() == 1, timeout=3000)
    t.add_mine_row()
    t.mine_table.setItem(1, 0, QTableWidgetItem("Laboratorio"))
    t.mine_table.setItem(1, 1, QTableWidgetItem("02-00-00-00-30-01; zz"))
    assert not t.check_mine()
    assert t.mine[1] == {"ssid": "Laboratorio", "bssids": ["02:00:00:00:30:01"]} and "«zz»" in t.mine_notes.text()
    t.stop()
    qtbot.waitUntil(lambda: not dev.wids_active, timeout=3000)
    win.disconnect()
    qtbot.waitUntil(lambda: not t.b_start.isEnabled(), timeout=3000)
    assert not t.active


def test_tool_in_english(win):
    i18n.set_language("en")
    try:
        t = tool(win)
        t._on_alarm({"type": "deauth", "ssid": "Home", "bssid": "02:00:00:00:10:01", "channel": 6, "count": 12, "rssi": -50, "t_s": 3}, False)
        assert t.alarm_table.item(0, 2).text() == "Someone is knocking the network “Home” offline"
        t._on_alarm({"type": "deauth", "ssid": "Home", "bssid": "02:00:00:00:10:01", "channel": 6, "count": 12, "rssi": -50, "t_s": 3}, False)
        assert t.alarm_table.rowCount() == 1  # lo stesso allarme una volta sola
    finally:
        i18n.set_language("it")
