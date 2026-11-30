#!/usr/bin/env python3
"""Genera i casi di prova «rete» (Rete del Polpo, 0.8.0) per la copia JavaScript di Polpo Studio.

Esegue la parte pura della Rete di Polpo Studio per PC (studio/polpo_studio/protocols/rete.py) su molti ingressi —
nomi di rete e password da controllare prima dell'invio, indirizzi IP e nomi per ping e DNS, risposte del Polpo a
net.saved, net.info, net.discover, net.ports, net.ping, net.dns e ui.profile (normali, al limite, sbagliate), errori da
spiegare e rapporti — e scrive i risultati in site/tests/studio/casi/rete/rete.json. Le prove in
site/tests/studio/rete/ controllano che site/assets/js/studio/protocolli/rete.js dia esattamente gli stessi risultati.

Uso, dalla radice del repository, con l'ambiente Python dello Studio:
    python site/tests/studio/casi/genera_rete.py
Rigenerare deve dare file identici byte per byte.

Convenzioni nei file (come wids): un errore è {"errore": {"tipo", "msg"}} con il nome della classe Python; i testi con
surrogati isolati sono {"cp": [codici]}. Le password qui sono inventate per le prove.
"""

from __future__ import annotations

import json
import random
from pathlib import Path
from typing import Any

from polpo_studio.protocols import rete as R

QUI = Path(__file__).resolve().parent
USCITA = QUI / "rete"


# ---------------- conversione in JSON ----------------


def ha_surrogati(s: str) -> bool:
    return any(0xD800 <= ord(c) <= 0xDFFF for c in s)


def J(x: Any) -> Any:
    """Valore Python → valore JSON (tuple come elenchi, testi con surrogati isolati come {"cp": [...]})."""
    if x is None or isinstance(x, (bool, int, float)):
        return x
    if isinstance(x, str):
        return {"cp": [ord(c) for c in x]} if ha_surrogati(x) else x
    if isinstance(x, (list, tuple)):
        return [J(v) for v in x]
    if isinstance(x, dict):
        return {str(k): J(v) for k, v in x.items()}
    raise TypeError(f"non convertibile: {x!r}")


def esito(f, *a, **k) -> dict[str, Any]:
    try:
        r = f(*a, **k)
    except R.ValoreNonValido as e:
        return {"errore": {"tipo": type(e).__name__, "msg": str(e)}}
    return {"ok": J(r)}


def scrivi(nome: str, dati: dict[str, Any]) -> None:
    USCITA.mkdir(parents=True, exist_ok=True)
    testo = json.dumps(dati, sort_keys=True, indent=1, ensure_ascii=False, allow_nan=False) + "\n"
    (USCITA / f"{nome}.json").write_text(testo, encoding="utf-8", newline="\n")
    print(f"{nome}.json: {sum(len(v) for v in dati.values() if isinstance(v, list))} casi")


# ---------------- ingressi ----------------

PEZZI = ["Casa", "casa", "Rete simulata - casa", "Bar", "Wi-Fi di Nonna", "è", "日本", "😀", " ", "a,b", "=1+1", "\t", "\n", "\x00", "\x7f",
         "\x85", "​", "﻿", "�", "\ud800", "x" * 32, "é" * 16, "é" * 17, "__proto__", "constructor"]  # fmt: skip
NON_TESTI: list[Any] = [None, 5, 2.5, True, False, [], {}, ["Casa"]]
IP_PROVA = [
    "192.168.1.1", "192.168.1.42", "10.0.0.1", "10.255.255.254", "172.16.0.1", "172.31.255.255", "172.15.0.1", "172.32.0.1", "192.169.0.1",
    "8.8.8.8", "203.0.113.10", "100.72.9.15", "0.0.0.0", "255.255.255.255", "127.0.0.1", " 192.168.1.1 ", "\t10.0.0.1\n", "192.168.1.256",
    "192.168.01.1", "192.168.1", "192.168.1.1.1", "192.168..1", "192.168.1.1 x", "1234.1.1.1", "a.b.c.d", "", " ", "١٩٢.١٦٨.١.١", "192.168.1.1 ",
    "﻿192.168.1.1", "+1.2.3.4", "-1.2.3.4", "1e2.1.1.1", "0x7f.0.0.1", "00.0.0.0", "999.999.999.999",
]  # fmt: skip
HOST_PROVA = IP_PROVA + [
    "esempio.it", "Esempio.IT", "esempio.it.", "polpo.example", "router", "Stampante-HP.local", "a" * 63 + ".it", "a" * 64 + ".it", "-a.it", "a-.it",
    "a_b.it", "caffè.it", "xn--caff-8oa.it", "1.2.3", "1.2.3.4.5", "123", "1.2.3.a", "a..b", ".it", "it.", "..", ".", "a b.it", "a/b", "http://x",
    "localhost", ("a" * 60 + ".") * 4 + "it", ("a" * 60 + ".") * 4 + "abc", ("a" * 61 + ".") * 4 + "a", "😀.it", "日本.jp", "a\tb",
]  # fmt: skip
MASCHERE = ["255.255.255.0", "255.255.0.0", "255.0.0.0", "255.255.255.128", "255.255.255.252", "255.255.255.255", "0.0.0.0", "255.255.240.0",
            "255.0.255.0", "255.255.255.1", "128.0.0.0", "254.0.0.0", "255.255.255.256", "", None, "x"]  # fmt: skip
SERVIZI_PROVA = [
    "_ipp._tcp", "_ipp._tcp.local", "_ipp._tcp.local.", "_IPP._TCP", " _googlecast._tcp ", "_pdl-datastream._tcp", "_smb._tcp", "_afpovertcp._tcp",
    "_airplay._tcp", "_raop._tcp", "_http._tcp", "_https._tcp", "_hap._tcp", "_spotify-connect._tcp", "_workstation._tcp", "_device-info._tcp",
    "_esphomelib._tcp", "_mqtt._tcp", "_matter._udp", "googlecast", "ipp", "_sconosciuto._tcp", "ssdp:Linux/5.4 UPnP/1.0 MiniUPnPd/2.1", "SSDP:",
    "ssdp: ", "Linux/3.14 UPnP/1.0 router", "_ssdp:x", "", " ", "\n", "x" * 50, "a\tb", "日本", "😀", "\ud800", "__proto__", "constructor", "toString",
    "_constructor._tcp", "hasOwnProperty", "stampante", "chromecast", "airplay", "condivisione", "homekit", "spotify", "web", "upnp", "router",
    "multimediale", "Stampante", " web ",
]  # fmt: skip
CMD = ["net.save", "net.forget", "net.connect", "net.disconnect", "net.info", "net.discover", "net.ports", "net.ping", "net.dns", "net.saved", "ui.profile"]
CODICI = ["denied", "busy", "io_error", "unknown_cmd", "bad_args", "timeout", "too_large", "not_connected", "no_hardware", "", "boh\n"]
MESSAGGI = [
    "", "rifiutato sul Polpo", "la rete «Bar» non è salvata come tua", "la rete non è tua.", "indirizzo pubblico: solo indirizzi privati",
    "rete non privata", "fuori dal /24 del Polpo", "l'indirizzo è fuori dalla sottorete", "il Polpo non è collegato a una rete",
    "non collegato a nessuna rete", "not connected", "network is not mine", "public address", "outside subnet", "password sbagliata",
    "Password errata", "rete assente", "rete non trovata", "network not found", "la Sentinella Wi-Fi sta ascoltando", "Sentinel on",
    "nome non trovato (DNS)", "al massimo 8 reti salvate", "x" * 250, "a\nb", "...", "fine. ", "Già fatto", "è tardi", "\ud800", " spazi ",
    "La Sentinella è accesa: spegnila", "NON COLLEGATO", "indirizzo pubblico: solo i dispositivi della tua rete privata", "rete non mia",
    "la rete non è segnata come mia", "not your network", "la rete è tua ma fuori dal /24",
]  # fmt: skip


def testo_casuale(rnd: random.Random, massimo: int = 3) -> str:
    s = "".join(rnd.choice(PEZZI) for _ in range(rnd.choice(range(massimo + 1))))
    if rnd.random() < 0.3:
        s = "".join(rnd.choice("ABCdef 123-_.!àèì") for _ in range(rnd.randrange(1, 40)))
    return s


def password_casuale(rnd: random.Random) -> Any:
    r = rnd.random()
    if r < 0.05:
        return rnd.choice(NON_TESTI)
    if r < 0.12:
        return ""
    n = rnd.choice([1, 7, 8, 9, 20, 62, 63, 64, 70, rnd.randrange(1, 80)])
    alfabeto = rnd.choice(["abcdefgh12345678", "abcdefgh12345678!@#$ ", "àèìòù€😀日", "ab\tc\nd\x00\x7f\x85", "ab\ud800"])
    return "".join(rnd.choice(alfabeto) for _ in range(n))


def ip_casuale(rnd: random.Random, base: str | None = None) -> str:
    r = rnd.random()
    if base is not None and r < 0.6:
        return base.rsplit(".", 1)[0] + f".{rnd.randrange(0, 256)}"
    if r < 0.85:
        a = rnd.choice([10, 172, 192, 8, 100, 203, rnd.randrange(256)])
        b = {10: rnd.randrange(256), 172: rnd.choice([15, 16, 20, 31, 32]), 192: rnd.choice([168, 169])}.get(a, rnd.randrange(256))
        return f"{a}.{b}.{rnd.randrange(256)}.{rnd.randrange(256)}"
    return rnd.choice(IP_PROVA)


def mac_casuale(rnd: random.Random) -> Any:
    r = rnd.random()
    if r < 0.05:
        return rnd.choice(NON_TESTI)
    if r < 0.12:
        return rnd.choice(["", "zz", "FF:FF:FF:FF:FF:FF", "00:00:00:00:00:00", "01:00:5E:00:00:01"])
    b = [rnd.randrange(256) for _ in range(6)]
    b[0] &= 0xFE
    sep = rnd.choice([":", "-", ""])
    return sep.join(f"{x:02x}" if rnd.random() < 0.5 else f"{x:02X}" for x in b)


def numero_casuale(rnd: random.Random) -> Any:
    return rnd.choice([0, 1, 6, 13, 14, 15, -1, -40, -48, -50, -51, -60, -70, -80, -81, -127, -128, 20, 21, 3.0, 2.5, -0.0, True, None, "6", [6],
                       rnd.randrange(-200, 300)])  # fmt: skip


def info_casuale(rnd: random.Random) -> Any:
    if rnd.random() < 0.04:
        return rnd.choice([None, [], "info", 5])
    ip = ip_casuale(rnd)
    d: dict[str, Any] = {
        "connected": rnd.choice([True, True, True, False, 1, None]),
        "ssid": testo_casuale(rnd) if rnd.random() < 0.9 else rnd.choice(NON_TESTI),
        "bssid": mac_casuale(rnd),
        "channel": rnd.randrange(0, 15) if rnd.random() < 0.85 else numero_casuale(rnd),
        "rssi": rnd.randrange(-95, -30) if rnd.random() < 0.8 else numero_casuale(rnd),
        "ip": ip if rnd.random() < 0.9 else rnd.choice(IP_PROVA + NON_TESTI),
        "mask": rnd.choice(MASCHERE[:6]) if rnd.random() < 0.8 else rnd.choice(MASCHERE),
        "gateway": ip_casuale(rnd, ip) if rnd.random() < 0.9 else rnd.choice(IP_PROVA),
        "dns": [ip_casuale(rnd, ip) for _ in range(rnd.choice([0, 1, 2, 6]))] + rnd.choice([[], ["x"], [5], ["8.8.8.8", "8.8.8.8"]]),
        "mac": mac_casuale(rnd),
        "mine": rnd.choice([True, True, False, 1, "true", None]),
        "simulated": rnd.choice([True, False, None]),
    }
    for k in list(d):
        if rnd.random() < 0.06:
            del d[k]
    if rnd.random() < 0.05:
        d["password"] = "non-deve-uscire"
    return d


def dispositivo_casuale(rnd: random.Random, base: str) -> Any:
    if rnd.random() < 0.04:
        return rnd.choice([None, "x", 5, []])
    d = {
        "ip": ip_casuale(rnd, base) if rnd.random() < 0.95 else rnd.choice(IP_PROVA + NON_TESTI),
        "mac": mac_casuale(rnd),
        "name": rnd.choice(["Stampante-HP", "TV-Salotto", "NAS-Casa", "", "router.lan", testo_casuale(rnd)]) if rnd.random() < 0.9 else rnd.choice(NON_TESTI),
        "services": [rnd.choice(SERVIZI_PROVA) if rnd.random() < 0.9 else rnd.choice(NON_TESTI) for _ in range(rnd.choice([0, 0, 1, 2, 3, 20]))]
        if rnd.random() < 0.95 else rnd.choice(NON_TESTI),
    }  # fmt: skip
    for k in list(d):
        if rnd.random() < 0.05:
            del d[k]
    return d


def porte_casuali(rnd: random.Random) -> Any:
    if rnd.random() < 0.04:
        return rnd.choice([None, [], "porte"])
    lista = []
    for _ in range(rnd.choice([0, 1, 2, 3, 5, 25])):
        if rnd.random() < 0.05:
            lista.append(rnd.choice([None, 80, "80", []]))
            continue
        p = rnd.choice(list(R.PORTE_COMUNI) * 3 + [8008, 0, 65535, 65536, -1, 2.0, 80.5, True, "22", None])
        lista.append({"port": p, "service": rnd.choice(["http", "ipp", "", "x\ny", "jetdirect", "sconosciuto" * 5, None, 5])})
    return {"open": lista}


def ping_casuale(rnd: random.Random) -> Any:
    if rnd.random() < 0.04:
        return rnd.choice([None, [], "ping"])
    n = rnd.choice([0, 1, 3, 4, 10, 12])
    base = rnd.choice([0, 1, 3, 20, 120, 59990])
    risposte = []
    for k in range(n):
        if rnd.random() < 0.05:
            risposte.append(rnd.choice([None, 5, "x"]))
            continue
        r = rnd.random()
        ms: Any = None if r < 0.2 else base + rnd.randrange(0, 15)
        if r > 0.92:
            ms = rnd.choice([2.5, 3.49, 0.5, 1.5, 7.0, -1, -0.0, 60000, 60001, True, "5", [5]])
        risposte.append({"seq": k + 1 if rnd.random() < 0.9 else numero_casuale(rnd), "ms": ms})
    d: dict[str, Any] = {"ip": rnd.choice(["192.168.1.1", "203.0.113.10", "", "x", None]), "replies": risposte}
    if rnd.random() < 0.5:
        d.update({"lost": 1, "min": 0, "avg": 3, "max": 9})  # quelli del Polpo: Studio li ricalcola
    if rnd.random() < 0.2:
        d["simulated"] = True
    return d


# ---------------- casi ----------------


def casi_costanti() -> dict[str, Any]:
    return {
        "max_ssid_byte": R.MAX_SSID_BYTE, "min_password": R.MIN_PASSWORD, "max_password": R.MAX_PASSWORD, "max_reti": R.MAX_RETI,
        "max_dispositivi": R.MAX_DISPOSITIVI, "max_servizi": R.MAX_SERVIZI, "max_dns": R.MAX_DNS, "max_indirizzi": R.MAX_INDIRIZZI,
        "min_ping": R.MIN_PING, "max_ping": R.MAX_PING, "ping_predefinito": R.PING_PREDEFINITO, "max_ms": R.MAX_MS, "max_host": R.MAX_HOST,
        "profili": list(R.PROFILI), "app_sempre": list(R.APP_SEMPRE), "app_profilo": {k: list(v) for k, v in R.APP_PROFILO.items()},
        "porte_comuni": list(R.PORTE_COMUNI), "porte": [[p, *R.servizio_porta(p)] for p in R.PORTE_COMUNI],
        "colonne_reti_salvate": list(R.COLONNE_RETI_SALVATE), "colonne_info": list(R.COLONNE_INFO), "colonne_dispositivi": list(R.COLONNE_DISPOSITIVI),
        "colonne_porte": list(R.COLONNE_PORTE), "colonne_ping": list(R.COLONNE_PING), "livelli": R.LIVELLI, "persa": R.PERSA,
        "nota_password": R.NOTA_PASSWORD, "nota_rapporto": R.NOTA_RAPPORTO,
    }  # fmt: skip


def casi_controlli(rnd: random.Random) -> dict[str, list[Any]]:
    ssid_in = PEZZI + NON_TESTI + ["", "x" * 33, "é" * 16 + "a", "😀" * 8, "😀" * 8 + "a", "a\ud800b", " Casa ", "Ca\u0085sa"] + [testo_casuale(rnd) for _ in range(150)]
    ssid = [{"in": J(s), "r": R.errore_ssid(s), "nome": J(R.nome_rete(s))} for s in ssid_in]
    pw_in: list[Any] = ["", "1234567", "12345678", "a" * 63, "a" * 64, "è" * 8, "è" * 31 + "a", "è" * 32, "😀" * 8, "😀" * 31 + "a", "😀" * 32,
                        "pass word", "segreta\n12", "segreta\x7f12", "segreta\x8512", "seg\ud800reta1", " " * 8] + NON_TESTI  # fmt: skip
    pw_in += [password_casuale(rnd) for _ in range(200)]
    password = [{"in": J(p), "r": R.errore_password(p)} for p in pw_in]
    ipv4 = [{"in": J(t), "r": R.normalizza_ipv4(t), "privato": R.ip_privato(t)} for t in IP_PROVA + NON_TESTI + [ip_casuale(rnd) for _ in range(150)]]
    host = [{"in": J(t), "r": J(R.normalizza_host(t)), "errore": J(R.errore_host(t))} for t in HOST_PROVA + NON_TESTI + [testo_casuale(rnd) for _ in range(60)]]
    coppie = []
    for _ in range(120):
        a = ip_casuale(rnd)
        b = ip_casuale(rnd, a) if rnd.random() < 0.7 else rnd.choice(IP_PROVA + NON_TESTI)
        coppie.append({"a": J(a), "b": J(b), "r": R.stesso_24(a, b)})
    maschere = [{"ip": J(ip), "mask": J(m), "prefisso": R.prefisso(m), "sottorete": R.sottorete(ip, m)}
                for m in MASCHERE + [f"{rnd.randrange(256)}.{rnd.randrange(256)}.{rnd.randrange(256)}.{rnd.randrange(256)}" for _ in range(40)]
                for ip in ("192.168.1.42", "10.1.2.3", "x")]  # fmt: skip
    return {"ssid": ssid, "password": password, "ipv4": ipv4, "host": host, "stesso_24": coppie, "maschere": maschere}


def casi_argomenti(rnd: random.Random) -> dict[str, list[Any]]:
    salva = []
    for _ in range(220):
        ssid = rnd.choice(["Casa", "Bar", testo_casuale(rnd), rnd.choice(NON_TESTI)]) if rnd.random() < 0.95 else ""
        pw = password_casuale(rnd)
        mine = rnd.choice([True, False, 1, "true", None])
        salva.append({"ssid": J(ssid), "password": J(pw), "mine": J(mine), "r": esito(R.argomenti_salva, ssid, pw, mine)})
    rete = [{"ssid": J(s), "r": esito(R.argomenti_rete, s)} for s in PEZZI + NON_TESTI + ["", "x" * 33]]
    ping = []
    for h in HOST_PROVA + NON_TESTI:
        ping.append({"host": J(h), "quante": 4, "r": esito(R.argomenti_ping, h, 4)})
    for q in [1, 10, 0, 11, -1, 3.0, 2.5, True, None, "4", [4], 2**40]:
        ping.append({"host": "esempio.it", "quante": J(q), "r": esito(R.argomenti_ping, "esempio.it", q)})
    dns = [{"nome": J(h), "r": esito(R.argomenti_dns, h)} for h in HOST_PROVA + NON_TESTI]
    porte = [{"ip": J(h), "r": esito(R.argomenti_porte, h)} for h in IP_PROVA + NON_TESTI + ["esempio.it"]]
    profili = [{"p": J(p), "r": esito(R.argomenti_profilo, p)} for p in [*R.PROFILI, "Tutto", "", "giochi", None, 1, [], "__proto__", "constructor", "toString"]]
    return {"salva": salva, "rete": rete, "ping": ping, "dns": dns, "porte": porte, "argomenti_profilo": profili}


def casi_risposte(rnd: random.Random) -> dict[str, list[Any]]:
    salvate = []
    fissi: list[Any] = [None, {}, {"networks": "x"}, {"networks": [{"ssid": "Casa", "mine": True, "password": "segreta123"}, {"ssid": "Bar"}]},
                        {"networks": [{"ssid": "Casa"}, {"ssid": "Casa", "mine": True}, {"ssid": ""}, {"ssid": 5}, "x", None]},
                        {"networks": [{"ssid": f"R{k}", "mine": k % 2 == 0} for k in range(12)]}]  # fmt: skip
    for _ in range(80):
        fissi.append({"networks": [{"ssid": testo_casuale(rnd) if rnd.random() < 0.9 else rnd.choice(NON_TESTI), "mine": rnd.choice([True, False, 1, None])}
                                   for _ in range(rnd.choice([0, 1, 3, 9]))]})  # fmt: skip
    for d in fissi:
        r = R.reti_salvate(d)
        collegata = rnd.choice(["", "Casa", r[0]["ssid"] if r else "x"])
        salvate.append({"d": J(d), "r": J(r), "collegata": J(collegata), "righe": J(R.righe_reti_salvate(r, collegata))})
    infos = []
    for d in [None, {}, {"connected": False, "mac": "02:00:00:00:42:42"}] + [info_casuale(rnd) for _ in range(160)]:
        sim = rnd.random() < 0.3
        i = R.info(d, sim)
        infos.append({"d": J(d), "sim": sim, "r": J(i), "righe": J(R.righe_info(i)), "scoperta": J(R.scoperta_possibile(i)),
                      "intervallo": R.intervallo_scoperta(i), "segnale": R.segnale(i["rssi"])})  # fmt: skip
    servizi = [{"in": J(s), "r": J(R.nome_servizio(s))} for s in SERVIZI_PROVA + NON_TESTI]
    scoperte = []
    for _ in range(80):
        i = R.info(info_casuale(rnd))
        base = i["ip"] or "192.168.1.42"
        if rnd.random() < 0.05:
            d: Any = rnd.choice([None, {}, {"devices": "x"}])
        else:
            devs = [dispositivo_casuale(rnd, base) for _ in range(rnd.choice([0, 1, 4, 10, 70]))]
            if i["gateway"] and rnd.random() < 0.5:
                devs.append({"ip": i["gateway"], "mac": "02:00:00:00:A0:01", "services": ["_http._tcp"]})
            if i["ip"] and rnd.random() < 0.3:
                devs.append({"ip": i["ip"], "name": "polpo"})
            d = {"devices": devs}
        lista = R.dispositivi(d)
        con_info = rnd.random() < 0.8
        scoperte.append({"d": J(d), "info": J(i) if con_info else None, "r": J(lista), "righe": J(R.righe_dispositivi(lista, i if con_info else None)),
                         "tipi": J([R.tipo_dispositivo(v, i if con_info else None) for v in lista]), "servizi": J([R.testo_servizi(v) for v in lista])})  # fmt: skip
    porte = []
    for _ in range(120):
        d = porte_casuali(rnd)
        p = R.porte(d)
        ip = rnd.choice(["192.168.1.20", "10.0.0.5"])
        porte.append({"d": J(d), "r": J(p), "righe": J(R.righe_porte(p)), "testo": J(R.testo_porte(ip, p)), "ip": ip})
    pings = []
    for _ in range(160):
        d = ping_casuale(rnd)
        host = rnd.choice(["", "esempio.it", "192.168.1.1", "x" * 70, "a\nb"])
        sim = rnd.random() < 0.2
        p = R.ping(d, host, sim)
        pings.append({"d": J(d), "host": J(host), "sim": sim, "r": J(p), "statistiche": J(R.statistiche_ping(p["replies"])), "testo": J(R.testo_ping(p)),
                      "righe": J(R.righe_ping(p["replies"])), "grafico": R.grafico_ping(p["replies"]), "punti": J(R.punti_ping(p["replies"]))})  # fmt: skip
    dns = []
    for d in [None, {}, {"addresses": "x"}, {"addresses": []}, {"addresses": ["203.0.113.10", "203.0.113.10", "x", 5, " 198.51.100.7 "]}] + [
        {"addresses": [ip_casuale(rnd) if rnd.random() < 0.8 else rnd.choice(IP_PROVA + NON_TESTI) for _ in range(rnd.choice([0, 1, 3, 20]))]} for _ in range(40)
    ]:  # fmt: skip
        a = R.indirizzi_dns(d)
        nome = rnd.choice(["esempio.it", "x" * 70, "a\nb"])
        dns.append({"d": J(d), "nome": nome, "r": a, "testo": J(R.testo_dns(nome, a))})
    return {"salvate": salvate, "info": infos, "servizi": servizi, "scoperte": scoperte, "porte_aperte": porte, "pings": pings, "dns_risposte": dns}


def casi_errori(rnd: random.Random) -> dict[str, list[Any]]:
    errori = [{"cmd": c, "codice": k, "msg": J(m), "r": J(R.spiega_errore(c, k, m))} for c in CMD for k in CODICI for m in rnd.sample(MESSAGGI, 6)]
    errori += [{"cmd": c, "codice": k, "msg": J(m), "r": J(R.spiega_errore(c, k, m))} for c in ("net.discover", "net.connect") for k in ("denied", "io_error", "busy") for m in MESSAGGI]
    errori += [{"cmd": "net.ports", "codice": "denied", "msg": J(m), "r": J(R.spiega_errore("net.ports", "denied", m))} for m in NON_TESTI]
    motivi = [{"msg": J(m), "r": R.motivo_rifiuto(m)} for m in MESSAGGI + NON_TESTI]
    return {"errori": errori, "motivi": motivi}


def casi_profili(rnd: random.Random) -> dict[str, list[Any]]:
    risposte = [{"d": J(d), "r": J(R.profilo(d))} for d in [None, {}, {"profile": "radio", "profiles": ["tutto", "radio", "rete", "casa"]},
                {"profile": "giochi", "profiles": ["tutto", "giochi", "giochi", "", 5]}, {"profile": 5, "profiles": "x"},
                {"profile": "casa", "profiles": [f"p{k}" for k in range(20)]}]]  # fmt: skip
    nomi = []
    for p in [*R.PROFILI, "Tutto", "", "giochi", "x" * 30, "a\nb", None, 1, [], "__proto__", "constructor", "toString", "\ud800"]:
        nomi.append({"p": J(p), "nome": J(R.nome_profilo(p)), "app": R.app_profilo(p), "testo": J(R.testo_profilo(p))})
    return {"profili_risposte": risposte, "profili": nomi}


def casi_rapporto(rnd: random.Random) -> dict[str, list[Any]]:
    rapporti = []
    for _ in range(70):
        d = info_casuale(rnd) if rnd.random() < 0.9 else None
        sim = rnd.random() < 0.2
        i = R.info(d, sim) if d is not None else None
        base = (i["ip"] if i else "") or "192.168.1.42"
        lista = R.dispositivi({"devices": [dispositivo_casuale(rnd, base) for _ in range(rnd.choice([0, 1, 3, 8]))]})
        aperte: dict[str, Any] = {}
        for v in lista:
            if rnd.random() < 0.4:
                aperte[v["ip"]] = R.porte(porte_casuali(rnd))
        for _k in range(rnd.choice([0, 0, 1, 2])):
            ip = R.normalizza_ipv4(ip_casuale(rnd, base))
            if ip is not None and ip not in aperte:
                aperte[ip] = R.porte(porte_casuali(rnd))
        p = R.ping(ping_casuale(rnd), rnd.choice(["esempio.it", ""]), rnd.random() < 0.1) if rnd.random() < 0.6 else None
        creato = rnd.choice(["30/11/2026 10:00", "01/01/2027 00:00"])
        firmware = rnd.choice(["", "0.8.0", "0.8.0-virtuale", "x\n" * 30])
        simulato = rnd.random() < 0.15
        rapporti.append({
            "info": J(i), "lista": J(lista), "porte": J(aperte) if aperte or rnd.random() < 0.5 else None, "ping": J(p), "creato": creato,
            "firmware": J(firmware), "simulato": simulato,
            "r": J(R.testo_rapporto(i, lista, creato=creato, firmware=firmware, porte_aperte=aperte or None, risultato_ping=p, simulato=simulato)),
        })  # fmt: skip
    nomi = [{"quando": q, "est": e, "r": R.nome_file_rapporto(q, e)} for q in ("20261130-1000", "x") for e in ("txt", "csv")]
    return {"rapporti": rapporti, "nomi_file": nomi}


def main() -> None:
    dati: dict[str, Any] = {"costanti": casi_costanti()}
    for seme, f in ((1, casi_controlli), (2, casi_argomenti), (3, casi_risposte), (4, casi_errori), (5, casi_profili), (6, casi_rapporto)):
        dati.update(f(random.Random(f"rete-{seme}")))
    scrivi("rete", dati)


if __name__ == "__main__":
    main()
