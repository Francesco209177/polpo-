"""Rete del Polpo (0.8.0): parte pura (protocols/rete.py), Polpo virtuale (net.* e ui.profile) e strumenti (senza schermo).

Le password vanno al Polpo una volta sola: qui si controlla che non tornino mai indietro (risposte, eventi), che non
finiscano nel registro delle attività, nei log, nelle impostazioni, nei rapporti o nei file di Polpo Studio.
"""

import json
import logging

import pytest

from polpo_studio.core import i18n
from polpo_studio.core.capability import Status, evaluate
from polpo_studio.core.catalog import MODULE_IDS, MODULES
from polpo_studio.devices.virtual_polpo import NET_AIR, VirtualPolpo
from polpo_studio.protocols import rete as R

from .helpers import LineCollector, send

FAST = dict(time_scale=0.01, latency=0.0, auto_confirm_delay=0.05)
CASA, BAR, UFFICIO = "Rete simulata - casa", "Rete simulata - bar", "Rete simulata - ufficio"
PW_CASA = NET_AIR[CASA]["password"]

# ---------------- parte pura ----------------


def test_ssid_and_password_checked_before_sending():
    assert R.errore_ssid("Casa") is None and R.errore_ssid("é" * 16) is None
    assert R.errore_ssid("é" * 17) == "il nome è più lungo di 32 byte (le lettere accentate contano per due)"
    assert R.errore_ssid("") == "manca il nome della rete" and R.errore_ssid(None) == "manca il nome della rete"
    assert "controllo" in R.errore_ssid("Ca\nsa") and "rovinati" in R.errore_ssid("a\ud800")
    assert R.errore_password("") is None  # rete aperta
    assert R.errore_password("12345678") is None and R.errore_password("a" * 63) is None
    assert "più corta di 8" in R.errore_password("1234567")
    assert "più lunga di 63 caratteri" in R.errore_password("a" * 64)
    assert "63 byte" in R.errore_password("è" * 32)
    assert "controllo" in R.errore_password("segreta\t123")
    assert R.errore_password("1234567", "en") == "the password is shorter than 8 characters (leave it empty for an open network)"
    assert R.argomenti_salva("Casa", "segreta123", True) == {"ssid": "Casa", "password": "segreta123", "mine": True}
    assert R.argomenti_salva("Bar", "", 1)["mine"] is False  # solo True vale «mia»
    with pytest.raises(R.ValoreNonValido) as e:
        R.argomenti_salva("Casa", "segreta\n12", True)
    assert "segreta" not in str(e.value) and str(e.value).startswith("La password contiene")


def test_addresses_names_and_subnets():
    assert R.normalizza_ipv4(" 192.168.1.1\n") == "192.168.1.1"
    for bad in ("192.168.01.1", "192.168.1.256", "192.168.1", "1.2.3.4.5", "١٩٢.١٦٨.١.١", "", None, 5):
        assert R.normalizza_ipv4(bad) is None, bad
    assert [R.ip_privato(x) for x in ("10.1.2.3", "172.16.0.1", "172.31.9.9", "172.32.0.1", "192.168.0.1", "8.8.8.8", "100.72.9.15")] == [
        True, True, True, False, True, False, False,
    ]  # fmt: skip
    assert R.stesso_24("192.168.1.20", "192.168.1.42") and not R.stesso_24("192.168.2.20", "192.168.1.42")
    assert R.prefisso("255.255.255.0") == 24 and R.prefisso("255.255.240.0") == 20 and R.prefisso("255.0.255.0") is None
    assert R.sottorete("10.1.2.3", "255.255.240.0") == "10.1.0.0/20"
    assert R.normalizza_host("Esempio.IT.") == "esempio.it" and R.normalizza_host("Stampante-HP.local") == "stampante-hp.local"
    assert R.normalizza_host("1.2.3") is None and R.errore_host("1.2.3").startswith("indirizzo IP non valido")
    assert "xn--" in R.errore_host("caffè.it")
    assert R.argomenti_ping("esempio.it", 4) == {"host": "esempio.it", "count": 4}
    with pytest.raises(R.ValoreNonValido, match="da 1 a 10"):
        R.argomenti_ping("esempio.it", 11)
    with pytest.raises(R.ValoreNonValido, match="scrivi un nome"):
        R.argomenti_dns("192.168.1.1")
    assert R.argomenti_porte(" 192.168.1.20 ") == {"ip": "192.168.1.20"}


def test_info_rows_and_discovery_rules():
    d = {"connected": True, "ssid": "Casa", "bssid": "02-00-00-00-10-01", "channel": 6, "rssi": -48, "ip": "192.168.1.42", "mask": "255.255.255.0",
         "gateway": "192.168.1.1", "dns": ["192.168.1.1", "x"], "mac": "02:00:00:00:42:42", "mine": True}  # fmt: skip
    i = R.info(d)
    assert i["bssid"] == "02:00:00:00:10:01" and i["dns"] == ["192.168.1.1"]
    righe = dict(map(tuple, R.righe_info(i)))
    assert righe["Segnale"] == "-48 dBm (ottimo)" and righe["Maschera di rete"] == "255.255.255.0 (/24)" and righe["Sottorete"] == "192.168.1.0/24 · privata"
    assert R.scoperta_possibile(i) is None and R.intervallo_scoperta(i) == "192.168.1.1–254"
    assert "non è salvata come tua" in R.scoperta_possibile(R.info({**d, "mine": False}))
    assert "non è privato" in R.scoperta_possibile(R.info({**d, "ip": "100.72.9.15"}))
    assert "non è collegato" in R.scoperta_possibile(R.info({}))
    assert dict(map(tuple, R.righe_info(i, "en")))["Signal"] == "-48 dBm (excellent)"
    assert R.righe_info(R.info({"mac": "02:00:00:00:42:42"})) == [["Stato", "non collegato a nessuna rete"], ["Indirizzo MAC del Polpo", "02:00:00:00:42:42"]]
    # una password, se mai arrivasse dal Polpo, non entra
    assert R.reti_salvate({"networks": [{"ssid": "Casa", "mine": True, "password": "x"}, {"ssid": "Casa"}, {"ssid": ""}]}) == [{"ssid": "Casa", "mine": True}]


def test_devices_ports_ping_and_report():
    i = R.info({"connected": True, "ssid": "Casa", "ip": "192.168.1.42", "mask": "255.255.255.0", "gateway": "192.168.1.1", "mine": True})
    devs = R.dispositivi({"devices": [
        {"ip": "192.168.1.20", "mac": "02:00:00:00:a0:20", "name": "Stampante-HP", "services": ["_ipp._tcp", "_pdl-datastream._tcp.local"]},
        {"ip": "192.168.1.1", "services": ["ssdp:Linux UPnP/1.0"]}, {"ip": "192.168.1.1"}, {"ip": "nope"},
    ]})  # fmt: skip
    assert [d["ip"] for d in devs] == ["192.168.1.1", "192.168.1.20"]
    assert R.righe_dispositivi(devs, i) == [
        ["192.168.1.1", "(senza nome) · router", "UPnP: Linux UPnP/1.0", "—"],
        ["192.168.1.20", "Stampante-HP · stampante", "Stampa (IPP), Stampa diretta", "02:00:00:00:A0:20"],
    ]
    aperte = R.porte({"open": [{"port": 9100, "service": "jetdirect"}, {"port": 23}, {"port": 23}, {"port": 8008, "service": "cast"}]})
    assert [p["port"] for p in aperte] == [23, 8008, 9100]
    assert R.righe_porte(aperte)[0][2].startswith("accesso remoto — attenzione: senza cifratura")
    assert R.righe_porte(aperte)[1][1:] == ["cast", "porta fuori dall'elenco delle 20 comuni"]
    assert R.testo_porte("192.168.1.20", []) == "Su 192.168.1.20 nessuna delle 20 porte comuni è aperta."
    p = R.ping({"ip": "203.0.113.10", "replies": [{"seq": 1, "ms": 21}, {"seq": 2, "ms": 23}, {"seq": 3, "ms": None}, {"seq": 4, "ms": 22.4}]}, "esempio.it")
    assert R.testo_ping(p) == "3 risposte su 4 da esempio.it (203.0.113.10) · perse 1 (25%) · minimo 21 ms · medio 22,0 ms · massimo 23 ms"
    assert R.testo_ping(p, "en").startswith("3 replies out of 4 from esempio.it") and "average 22.0 ms" in R.testo_ping(p, "en")
    assert R.grafico_ping(p["replies"]) == "▁█×▅" and R.grafico_ping([{"seq": 1, "ms": 5}] * 3) == "▄▄▄"
    assert R.righe_ping(p["replies"])[2] == ["3", "persa"]
    t = R.testo_rapporto(i, devs, creato="30/11/2026 10:00", firmware="0.8.0", porte_aperte={"192.168.1.20": aperte, "192.168.1.77": []}, risultato_ping=p)
    assert "Rete: «Casa» (tua) · sottorete 192.168.1.0/24 · router 192.168.1.1 · Polpo 192.168.1.42" in t
    assert "Porte aperte: 23 (Telnet), 8008 (cast), 9100 (JetDirect)" in t and "Su 192.168.1.77 nessuna delle 20 porte comuni è aperta." in t
    assert "▁█×▅" in t and t.endswith(R.NOTA_RAPPORTO + "\n") and "SIMULATI" not in t
    assert R.nome_file_rapporto("20261130-1000") == "rete-20261130-1000.txt"


def test_errors_explained_and_profiles():
    assert R.spiega_errore("net.save", "denied", "rifiutato sul Polpo") == "Rifiutato sullo schermo del Polpo: la rete non è stata salvata."
    t = R.spiega_errore("net.discover", "denied", "la rete «Bar» non è salvata come tua")
    assert t.startswith("Il Polpo non lo fa: la rete «Bar» non è salvata come tua.") and "«È una rete mia»" in t
    assert "rete privata" in R.spiega_errore("net.ports", "denied", "indirizzo pubblico")
    assert "/24" in R.spiega_errore("net.ports", "denied", "fuori dal /24 del Polpo")
    assert "spegni la Sentinella" in R.spiega_errore("net.connect", "busy", "la Sentinella Wi-Fi sta ascoltando")
    assert "Controlla la password" in R.spiega_errore("net.connect", "io_error", "password sbagliata")
    assert "0.8.0" in R.spiega_errore("net.saved", "unknown_cmd", "comando sconosciuto")
    assert "turn the Sentinel off" in R.spiega_errore("net.connect", "busy", "x", "en")
    assert R.testo_profilo("radio") == "Radio: Infrarossi, Radio 433 MHz, NFC, GPIO e I2C, Script; sempre File, Diagnostica, Impostazioni e Info."
    assert R.testo_profilo("tutto") == "Tutto: tutte le app." and R.app_profilo("tutto") == []
    assert R.app_profilo("rete") == ["Wi-Fi", "Bluetooth", "Rete", "BadUSB", "File", "Diagnostica", "Impostazioni", "Info"]
    assert R.app_profilo("casa")[:4] == ["Infrarossi", "Radio 433 MHz", "Rete", "Script"]
    assert "non lo conosce" in R.testo_profilo("giochi") and R.nome_profilo(["x"]) == "?"
    assert R.profilo({"profile": "casa"}) == {"profile": "casa", "profiles": ["tutto", "radio", "rete", "casa"]}
    with pytest.raises(R.ValoreNonValido):
        R.argomenti_profilo("giochi")


def test_catalog_module():
    m = MODULE_IDS["rete"]
    ids = [c.id for c in m.capabilities]
    assert ids == ["net.connect", "net.info", "net.discover", "net.ports", "net.ping", "net.dns", "net.signal", "net.attacks"]
    attacks = m.capabilities[-1]
    assert evaluate(attacks, {}).status == Status.NOT_AVAILABLE and "Esclusa per scelta" in str(attacks.unsupported)
    assert "Prove di password" in str(attacks.title)
    assert [x.id for x in MODULES].index("rete") == [x.id for x in MODULES].index("wifi") + 1
    assert "polpo.profile" in [c.id for c in MODULE_IDS["polpo"].capabilities]


# ---------------- Polpo virtuale ----------------


class AllLines(LineCollector):
    """Come LineCollector, ma tiene anche una copia di tutte le righe (per cercarci una password)."""

    def __init__(self):
        super().__init__()
        self.raw: list[bytes] = []

    def __call__(self, line: bytes):
        self.raw.append(line)
        super().__call__(line)


@pytest.fixture
def dev():
    d = VirtualPolpo(**FAST)
    out = AllLines()
    d.attach(out)
    d.out = out
    send(d, 1, "hello", {"client": "test"})
    assert out.reply(1)["ok"]
    yield d
    d.shutdown()


def call(dev, rid, cmd, args=None, timeout=5.0):
    send(dev, rid, cmd, args)
    return dev.out.reply(rid, timeout)


def test_virtual_saved_networks_and_connection(dev):
    assert call(dev, 2, "net.saved")["data"] == {"networks": [], "simulated": True}
    assert call(dev, 3, "net.info")["data"]["connected"] is False
    r = call(dev, 4, "net.save", {"ssid": CASA, "password": PW_CASA, "mine": True})
    assert r == {"id": 4, "ok": True, "data": {"ssid": CASA, "mine": True, "simulated": True}}
    # la password sbagliata non la dice nessuno: il Polpo prova e dice solo «password sbagliata»
    call(dev, 5, "net.save", {"ssid": UFFICIO, "password": "non-e-questa", "mine": True})
    assert call(dev, 6, "net.connect", {"ssid": UFFICIO})["error"] == {"code": "io_error", "msg": "password sbagliata"}
    assert call(dev, 7, "net.connect", {"ssid": "Sconosciuta"})["error"]["code"] == "io_error"
    info = call(dev, 8, "net.connect", {"ssid": CASA})["data"]
    assert info["connected"] and info["ip"] == "192.168.1.42" and info["mine"] is True and info["simulated"] is True
    assert dev.net_connected_ssid == CASA
    saved = call(dev, 9, "net.saved")["data"]["networks"]
    assert saved == [{"ssid": CASA, "mine": True}, {"ssid": UFFICIO, "mine": True}]
    # resta collegato anche dopo la fine della sessione, come il Polpo
    assert call(dev, 10, "bye")["ok"]
    assert dev.net_connected_ssid == CASA
    assert call(dev, 11, "hello", {"client": "test"})["ok"]
    assert call(dev, 12, "net.forget", {"ssid": CASA})["ok"] and dev.net_connected_ssid == ""
    assert call(dev, 13, "net.forget", {"ssid": CASA})["error"]["code"] == "io_error"
    assert call(dev, 14, "net.disconnect")["ok"]


def test_virtual_save_needs_confirmation_and_valid_arguments():
    answers = []

    def screen(title, body, respond):
        answers.append((title, body))
        respond(False)

    d = VirtualPolpo(confirm_handler=screen, **FAST)
    out = AllLines()
    d.attach(out)
    send(d, 1, "net.save", {"ssid": CASA, "password": PW_CASA, "mine": True})
    assert out.reply(1)["error"]["code"] == "not_connected"
    d.confirm_handler = None  # «Sì» al collegamento
    send(d, 2, "hello", {"client": "t"})
    assert out.reply(2)["ok"]
    d.confirm_handler = screen
    send(d, 3, "net.save", {"ssid": CASA, "password": PW_CASA, "mine": True})
    assert out.reply(3)["error"] == {"code": "denied", "msg": "rifiutato sul Polpo"}
    assert answers[0][0] == "Salvare la rete?" and CASA in answers[0][1] and "TUA" in answers[0][1] and PW_CASA not in answers[0][1]
    for rid, args in enumerate([{"ssid": "", "password": ""}, {"ssid": "x" * 33, "password": ""}, {"ssid": "A", "password": "corta"}, {"ssid": "A", "password": "a" * 64},
                                {"ssid": "A", "password": 12345678}, {"ssid": "A", "password": "", "mine": "sì"}, {"ssid": "A\n", "password": ""}], 10):  # fmt: skip
        send(d, rid, "net.save", args)
        r = out.reply(rid)
        assert r["error"]["code"] == "bad_args", args
        assert "corta" not in r["error"]["msg"] or "corta" == args.get("ssid")
    assert len(answers) == 1  # i valori sbagliati non arrivano nemmeno allo schermo
    d.confirm_handler = None
    for k in range(8):
        send(d, 30 + k, "net.save", {"ssid": f"R{k}", "password": ""})
        assert out.reply(30 + k)["ok"]
    send(d, 40, "net.save", {"ssid": "R9", "password": ""})
    assert out.reply(40)["error"]["code"] == "too_large"
    send(d, 41, "net.save", {"ssid": "R3", "password": "", "mine": True})  # una già salvata si aggiorna
    assert out.reply(41)["ok"]
    d.shutdown()


def test_virtual_discovery_and_ports_only_on_my_private_network(dev):
    assert call(dev, 2, "net.discover")["error"] == {"code": "denied", "msg": "il Polpo non è collegato a una rete Wi-Fi"}
    call(dev, 3, "net.save", {"ssid": BAR, "password": "", "mine": False})
    assert call(dev, 4, "net.connect", {"ssid": BAR})["data"]["mine"] is False
    r = call(dev, 5, "net.discover")
    assert r["error"] == {"code": "denied", "msg": 'la rete "Rete simulata - bar" non è salvata come tua: dispositivi e porte si guardano solo sulla tua rete'}
    assert "«È una rete mia»" in R.spiega_errore("net.discover", "denied", r["error"]["msg"])
    assert call(dev, 6, "net.ports", {"ip": "172.20.4.23"})["error"]["code"] == "denied"
    # un ufficio con un indirizzo non privato: anche se dichiarato tuo, niente
    call(dev, 7, "net.save", {"ssid": UFFICIO, "password": NET_AIR[UFFICIO]["password"], "mine": True})
    call(dev, 8, "net.connect", {"ssid": UFFICIO})
    r = call(dev, 9, "net.discover")
    assert r["error"]["code"] == "denied" and "non è privato" in r["error"]["msg"]
    assert R.motivo_rifiuto(r["error"]["msg"]) == "non_privata"
    # la casa, tua
    call(dev, 10, "net.save", {"ssid": CASA, "password": PW_CASA, "mine": True})
    call(dev, 11, "net.connect", {"ssid": CASA})
    devs = R.dispositivi(call(dev, 12, "net.discover")["data"])
    assert [d["name"] for d in devs] == ["Router simulato", "Stampante-HP", "TV-Salotto", "NAS-Casa", ""]
    assert devs[2]["services"] == ["chromecast"] and R.tipo_dispositivo(devs[0]) == "router" and R.tipo_dispositivo(devs[3]).startswith("archivio")
    ports = call(dev, 13, "net.ports", {"ip": "192.168.1.20"})["data"]
    assert [p["port"] for p in ports["open"]] == [80, 631, 9100] and ports["simulated"] is True
    assert [p["port"] for p in call(dev, 14, "net.ports", {"ip": "192.168.1.40"})["data"]["open"]] == [80, 139, 445]
    assert call(dev, 15, "net.ports", {"ip": "192.168.1.99"})["data"]["open"] == []
    for rid, ip, motivo in ((16, "192.168.2.20", "fuori_rete"), (17, "8.8.8.8", "non_privata"), (21, "192.168.1.42", "altro")):
        r = call(dev, rid, "net.ports", {"ip": ip})
        assert r["error"]["code"] == "denied" and R.motivo_rifiuto(r["error"]["msg"]) == motivo, r
    for rid, args in ((18, {"ip": "esempio.it"}), (19, {}), (20, {"ip": " 192.168.1.20"})):
        assert call(dev, rid, "net.ports", args)["error"]["code"] == "bad_args"


def test_virtual_ping_dns_and_sentinel_exclusive(dev):
    assert call(dev, 2, "net.ping", {"host": "esempio.it", "count": 4})["error"]["code"] == "io_error"  # non collegato
    call(dev, 3, "net.save", {"ssid": CASA, "password": PW_CASA, "mine": True})
    # la Sentinella accesa: il Polpo non si collega (e viceversa)
    assert call(dev, 4, "wids.start", {"channel": 0})["ok"]
    r = call(dev, 5, "net.connect", {"ssid": CASA})
    assert r["error"]["code"] == "busy" and "Sentinella" in r["error"]["msg"]
    assert call(dev, 6, "wids.stop")["ok"]
    assert call(dev, 7, "net.connect", {"ssid": CASA})["ok"]
    r = call(dev, 8, "wids.start", {"channel": 0})
    assert r["error"]["code"] == "busy" and not dev.wids_active
    p = call(dev, 9, "net.ping", {"host": "esempio.it", "count": 10})["data"]
    assert p["ip"] == "203.0.113.10" and len(p["replies"]) == 10 and p["lost"] == 1 and p["replies"][2]["ms"] is None
    norm = R.ping(p, "esempio.it")
    assert R.statistiche_ping(norm["replies"])["persi"] == 1 and "×" in R.grafico_ping(norm["replies"])
    p = call(dev, 10, "net.ping", {"host": "192.168.1.1", "count": 2})["data"]
    assert [r["ms"] for r in p["replies"]] == [3, 5]
    p = call(dev, 11, "net.ping", {"host": "192.168.1.200", "count": 3})["data"]
    assert p["lost"] == 3 and p["min"] is None
    assert call(dev, 12, "net.ping", {"host": "esempio.it", "count": 11})["error"]["code"] == "bad_args"
    assert call(dev, 13, "net.ping", {"host": "nessuno.example", "count": 1})["error"]["code"] == "io_error"
    assert call(dev, 14, "net.dns", {"name": "polpo.example"})["data"]["addresses"] == ["198.51.100.7", "198.51.100.8"]
    assert call(dev, 15, "net.dns", {"name": "Stampante-HP.local"})["data"]["addresses"] == ["192.168.1.20"]
    assert call(dev, 16, "net.dns", {"name": "nessuno.example"})["error"]["code"] == "io_error"
    assert call(dev, 17, "net.dns", {"name": "1.2.3.4"})["error"]["code"] == "bad_args"


def test_virtual_home_profile(dev):
    assert call(dev, 2, "ui.profile")["data"] == {"profile": "tutto", "profiles": ["tutto", "radio", "rete", "casa"]}
    assert call(dev, 3, "ui.profile", {"profile": "casa"})["data"]["profile"] == "casa"
    assert dev.profile == "casa"
    assert call(dev, 4, "ui.profile", {"profile": "giochi"})["error"]["code"] == "bad_args"
    assert call(dev, 5, "ui.profile", {"profile": 1})["error"]["code"] == "bad_args"
    assert call(dev, 6, "ui.profile")["data"]["profile"] == "casa"


def test_virtual_password_never_comes_back(dev):
    secret = "Segreta-del-Test-42"
    call(dev, 2, "net.save", {"ssid": "Rete con segreto", "password": secret, "mine": True})
    call(dev, 3, "net.save", {"ssid": CASA, "password": PW_CASA, "mine": True})
    for rid, cmd, args in [(4, "net.saved", None), (5, "net.info", None), (6, "net.connect", {"ssid": "Rete con segreto"}),
                           (7, "net.connect", {"ssid": CASA}), (8, "net.info", None), (9, "net.discover", None),
                           (10, "net.ports", {"ip": "192.168.1.1"}), (11, "net.ping", {"host": "192.168.1.1", "count": 1}),
                           (12, "net.dns", {"name": "esempio.it"}), (13, "net.save", {"ssid": CASA, "password": "corta"})]:  # fmt: skip
        call(dev, rid, cmd, args)
    sent_back = b"\n".join(dev.out.raw)
    assert sent_back and secret.encode() not in sent_back and PW_CASA.encode() not in sent_back

    def keys(x):
        if isinstance(x, dict):
            return set(x) | set().union(*(keys(v) for v in x.values()))
        if isinstance(x, list):
            return set().union(*(keys(v) for v in x)) if x else set()
        return set()

    assert all("password" not in keys(json.loads(line)) for line in dev.out.raw)  # nessun campo «password» in uscita


def test_virtual_net_needs_session():
    d = VirtualPolpo(**FAST)
    out = LineCollector()
    d.attach(out)
    for rid, cmd in enumerate(["net.saved", "net.info", "net.discover", "ui.profile"], 1):
        send(d, rid, cmd)
        assert out.reply(rid)["error"]["code"] == "not_connected"
    d.shutdown()


# ---------------- strumenti (senza schermo) ----------------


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


def tool(win, key="rete"):
    win.show_page(key)
    return win.pages[key].tools_box.itemAt(0).widget()


def rows(t, table):
    return [[table.item(r, c).text() for c in range(table.columnCount())] for r in range(table.rowCount())]


def test_tool_without_polpo(win, tmp_path):
    t = tool(win)
    assert not t.b_save.isEnabled() and not t.virtual.isVisible()
    t.refresh_saved()
    assert "Collega prima il Polpo" in t.status.text()
    statuses = {r.cap.id: r.badge.property("status") for r in win.pages["rete"].rows}
    assert statuses["net.connect"] == Status.NEEDS_HARDWARE.value and statuses["net.attacks"] == Status.NOT_AVAILABLE.value
    assert t.export_text(str(tmp_path / "r.txt")) and "il Polpo non era collegato" in (tmp_path / "r.txt").read_text(encoding="utf-8")
    t.port_ip.setText("192.168.1")
    t.check_ports()
    assert "indirizzo IP di un dispositivo" in t.status.text()


def test_tool_with_virtual_polpo(win, qtbot, tmp_path, caplog):
    from .test_gui import shot

    caplog.set_level(logging.DEBUG)
    win.connect_virtual()
    qtbot.waitUntil(lambda: win.ctx.devices.connected, timeout=5000)
    t = tool(win)
    dev = win.ctx.devices.virtual
    qtbot.waitUntil(lambda: t.b_save.isEnabled() and t.virtual.isVisibleTo(t), timeout=3000)
    qtbot.waitUntil(lambda: {r.cap.id: r.badge.property("status") for r in win.pages["rete"].rows}["net.discover"] == Status.SIMULATED.value, timeout=3000)
    # una password sbagliata non parte
    t.ssid_edit.setText(CASA)
    t.pw_edit.setText("corta")
    t.save_network()
    assert "più corta di 8" in t.status.text() and t.pw_edit.text() == "corta"
    assert t.pw_edit.echoMode() == t.pw_edit.EchoMode.Password
    t.pw_show.setChecked(True)
    assert t.pw_edit.echoMode() == t.pw_edit.EchoMode.Normal
    # la rete di casa, tua: il campo della password si svuota subito
    t.pw_edit.setText(PW_CASA)
    t.mine_box.setChecked(True)
    t.save_network()
    assert t.pw_edit.text() == "" and not t.pw_show.isChecked() and t.pw_edit.echoMode() == t.pw_edit.EchoMode.Password
    assert not t.pw_edit.isUndoAvailable()  # Ctrl+Z non la riporta indietro
    assert "Conferma sullo schermo del Polpo" in t.status.text()
    qtbot.waitUntil(lambda: t.saved_table.rowCount() == 1, timeout=5000)
    assert rows(t, t.saved_table) == [[CASA, "sì", ""]]
    # il bar, aperto e non tuo
    t.ssid_edit.setText(BAR)
    t.save_network()
    qtbot.waitUntil(lambda: t.saved_table.rowCount() == 2, timeout=5000)
    # collegamento al bar: dispositivi rifiutati, con il motivo spiegato
    t.saved_table.selectRow(1)
    t.connect_selected()
    qtbot.waitUntil(lambda: t.info is not None and t.info["ssid"] == BAR, timeout=5000)
    assert "non tua" in t.conn_line.text() and "no, perché la rete «Rete simulata - bar» non è salvata come tua" in t.discover_hint.text()
    t.discover()
    qtbot.waitUntil(lambda: "Il Polpo non lo fa" in t.status.text(), timeout=5000)
    assert "«È una rete mia»" in t.status.text() and t.devices == []
    # la casa: dispositivi, porte della stampante, una porta fuori dal /24
    t.saved_table.selectRow(0)
    t.connect_selected()
    qtbot.waitUntil(lambda: t.info is not None and t.info["ssid"] == CASA, timeout=5000)
    assert rows(t, t.saved_table)[0] == [CASA, "sì", "collegato"] and "192.168.1.1–254" in t.discover_hint.text()
    t.tabs.setCurrentIndex(2)
    t.discover()
    qtbot.waitUntil(lambda: t.dev_table.rowCount() == 5, timeout=5000)
    assert rows(t, t.dev_table)[1] == ["192.168.1.20", "Stampante-HP · stampante", "Stampante, Pagina web", "02:00:00:00:A0:20"]
    assert rows(t, t.dev_table)[0][1:3] == ["Router simulato · router", "Pagina web, UPnP, Router"]
    t.dev_table.selectRow(1)
    assert t.port_ip.text() == "192.168.1.20"
    t.check_ports()
    qtbot.waitUntil(lambda: t.port_table.rowCount() == 3, timeout=5000)
    assert [r[0] for r in rows(t, t.port_table)] == ["80", "631", "9100"] and "sono aperte 3 delle 20" in t.port_summary.text()
    t.port_ip.setText("192.168.2.20")
    t.check_ports()
    qtbot.waitUntil(lambda: "Il Polpo non lo fa" in t.status.text(), timeout=5000)
    assert "/24" in t.status.text() and t.port_table.rowCount() == 0
    shot(win, "modulo_rete")
    # ping con una risposta persa, DNS
    t.tabs.setCurrentIndex(3)
    t.host_edit.setText("esempio.it")
    t.count_box.setValue(5)
    t.run_ping()
    qtbot.waitUntil(lambda: t.last_ping is not None, timeout=5000)
    assert t.ping_summary.text().startswith("4 risposte su 5 da esempio.it (203.0.113.10) · perse 1 (20%)")
    assert "×" in t.sparkline.text() and len(t.chart.points) == 5 and "persa" in t.chart.accessibleDescription()
    shot(win, "modulo_rete_ping")
    t.dns_edit.setText("polpo.example")
    t.run_dns()
    qtbot.waitUntil(lambda: "198.51.100.7" in t.dns_result.text(), timeout=5000)
    t.dns_edit.setText("nessuno.example")
    t.run_dns()
    qtbot.waitUntil(lambda: "nome non trovato" in t.status.text().lower(), timeout=5000)
    # la Sentinella e la rete non vanno insieme: spiegato
    t.disconnect_network()
    qtbot.waitUntil(lambda: dev.net_connected_ssid == "", timeout=3000)
    win.ctx.devices.request("wids.start", {"channel": 0}).result(timeout=3)
    t.saved_table.selectRow(0)
    t.connect_selected()
    qtbot.waitUntil(lambda: "spegni la Sentinella" in t.status.text(), timeout=5000)
    win.ctx.devices.request("wids.stop").result(timeout=3)
    # rapporto nella cassaforte e su file, segnato SIMULATO
    t.tabs.setCurrentIndex(4)
    t.save_report()
    item = next(i for i in win.ctx.vault.items("diagnostica") if i.name.startswith("rete-"))
    assert item.simulated and item.meta == {"tipo": "rete", "dispositivi": 5}
    text = win.ctx.vault.get(item.id).decode()
    assert "SIMULATI" in text and "Stampante-HP (stampante)" in text and "Porte aperte: 80 (HTTP), 631 (IPP), 9100 (JetDirect)" in text and "Ping: 4 risposte su 5" in text
    assert t.export_text(str(tmp_path / "r.txt"))
    # la password non è da nessuna parte in Polpo Studio
    win.ctx.settings.set("theme", win.ctx.settings.get("theme"))
    places = [e.message for e in win.ctx.activity.entries()] + [n.text for n in win.ctx.notifications.items()] + [text, t.report_text(), t.status.text(), caplog.text]
    assert all(PW_CASA not in p for p in places)
    for f in (tmp_path / "dati").rglob("*"):
        if f.is_file():
            assert PW_CASA.encode() not in f.read_bytes(), f
    assert PW_CASA.encode() not in (tmp_path / "r.txt").read_bytes()
    assert any(e.category == "rete" and "salvata sul Polpo come tua" in e.message for e in win.ctx.activity.entries())
    # il Polpo virtuale invece la ricorda (come il Polpo vero, nella sua memoria)
    assert any(n["password"] == PW_CASA for n in dev._net_saved)
    # dimenticare chiede conferma
    from polpo_studio.app.tools import common

    asked = []
    common_confirm = common.confirm_sensitive
    common.confirm_sensitive = lambda *a, **k: asked.append(a) or True
    try:
        t.saved_table.selectRow(1)
        t.forget_selected()
        qtbot.waitUntil(lambda: t.saved_table.rowCount() == 1, timeout=5000)
    finally:
        common.confirm_sensitive = common_confirm
    assert asked and BAR in asked[0][2]
    win.disconnect()
    qtbot.waitUntil(lambda: not t.b_save.isEnabled(), timeout=3000)


def test_polpo_tools_home_profile(win, qtbot):
    win.connect_virtual()
    qtbot.waitUntil(lambda: win.ctx.devices.connected, timeout=5000)
    t = tool(win, "polpo")
    t.tabs.setCurrentIndex(5)
    assert t.tabs.tabText(5) == "Home del Polpo" and t.tabs.tabText(3) == "Reti vicine"
    t.read_profile()
    qtbot.waitUntil(lambda: "Profilo in uso sul Polpo: Tutto." in t.profile_now.text(), timeout=3000)
    t.profile_box.setCurrentIndex(t.profile_box.findData("radio"))
    assert t.profile_apps.text() == R.testo_profilo("radio")
    t.set_profile()
    qtbot.waitUntil(lambda: win.ctx.devices.virtual.profile == "radio", timeout=3000)
    qtbot.waitUntil(lambda: "ora usa il profilo Radio" in t.status.text(), timeout=3000)
    assert any(e.category == "polpo" and "profilo Radio" in e.message for e in win.ctx.activity.entries())


def test_tool_in_english(win):
    i18n.set_language("en")
    try:
        t = tool(win)
        t._apply_info({"connected": True, "ssid": "Home", "ip": "192.168.1.42", "mask": "255.255.255.0", "rssi": -65, "mine": False})
        assert "Connected to “Home” (not yours)" in t.conn_line.text() and "signal -65 dBm (fair)" in t.conn_line.text()
        assert "no, because the network “Home” is not saved as yours" in t.discover_hint.text()
        assert t.info_table.item(0, 0).text() == "Status"
    finally:
        i18n.set_language("it")

