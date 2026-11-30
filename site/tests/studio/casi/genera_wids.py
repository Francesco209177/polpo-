#!/usr/bin/env python3
"""Genera i casi di prova «wids» (Sentinella Wi-Fi) per la copia JavaScript di Polpo Studio.

Esegue la parte pura della Sentinella Wi-Fi di Polpo Studio per PC (studio/polpo_studio/protocols/wids.py) su molti
ingressi — allarmi, statistiche e stati come li manda il Polpo (normali, al limite, sbagliati), BSSID e nomi di rete,
file delle «mie reti» (validi, rovinati, casuali con semi fissi), aggiunte e tolte, argomenti di wids.start, rapporti
e CSV — e scrive i risultati in site/tests/studio/casi/wids/wids.json. Le prove in site/tests/studio/wids/ controllano
che site/assets/js/studio/protocolli/wids.js dia esattamente gli stessi risultati.

Uso, dalla radice del repository, con l'ambiente Python dello Studio:
    python site/tests/studio/casi/genera_wids.py
Rigenerare deve dare file identici byte per byte.

Convenzioni nei file (come nfc_vari): i byte sono testi esadecimali minuscoli; un errore è {"errore": {"tipo", "msg"}}
con il nome della classe Python; i testi con surrogati isolati sono {"cp": [codici]}.
"""

from __future__ import annotations

import json
import random
from pathlib import Path
from typing import Any

from polpo_studio.protocols import wids as W

QUI = Path(__file__).resolve().parent
USCITA = QUI / "wids"


# ---------------- conversione in JSON ----------------


def ha_surrogati(s: str) -> bool:
    return any(0xD800 <= ord(c) <= 0xDFFF for c in s)


def J(x: Any) -> Any:
    """Valore Python → valore JSON (byte in esadecimale, testi con surrogati isolati come {"cp": [...]})."""
    if x is None or isinstance(x, (bool, int, float)):
        return x
    if isinstance(x, str):
        return {"cp": [ord(c) for c in x]} if ha_surrogati(x) else x
    if isinstance(x, (bytes, bytearray)):
        return bytes(x).hex()
    if isinstance(x, (list, tuple)):
        return [J(v) for v in x]
    if isinstance(x, dict):
        return {str(k): J(v) for k, v in x.items()}
    raise TypeError(f"non convertibile: {x!r}")


def esito(f, *a, **k) -> dict[str, Any]:
    try:
        r = f(*a, **k)
    except (W.MieRetiNonValide, W.ArgomentoNonValido) as e:
        return {"errore": {"tipo": type(e).__name__, "msg": str(e)}}
    return {"ok": J(r)}


def scrivi(nome: str, dati: dict[str, Any]) -> None:
    USCITA.mkdir(parents=True, exist_ok=True)
    testo = json.dumps(dati, sort_keys=True, indent=1, ensure_ascii=False) + "\n"
    (USCITA / f"{nome}.json").write_text(testo, encoding="utf-8", newline="\n")
    print(f"{nome}.json: {sum(len(v) for v in dati.values() if isinstance(v, list))} casi")


# ---------------- ingressi ----------------

PEZZI_SSID = ["Casa", "casa", "Rete simulata - casa", "Ufficio 2.4", "Wi-Fi di Nonna", "è", "日本", "😀", "a,b", 'virgo"letta', " spazio ",
              "=SOMMA(1;2)", "+39", "-x", "@mio", "\t", "\n", "\x00", "\x7f", "\x85", " ", "﻿", "�", "\ud800", "x" * 32, "é" * 16, "é" * 17]  # fmt: skip
BSSID_PROVA = [
    "02:00:00:00:10:01", "02-00-00-00-10-01", "020000001001", "aa:bb:cc:dd:ee:f0", "AA:BB:CC:DD:EE:F0", " 02:00:00:00:10:01 ", "\t02:00:00:00:10:01\n",
    "FF:FF:FF:FF:FF:FF", "01:00:5E:00:00:01", "03:00:00:00:00:00", "00:00:00:00:00:00", "00:00:00:00:00:01", "02:00:00:00:10", "02:00:00:00:10:01:02",
    "02:00-00:00:10:01", "02::00:00:00:10:01", "0200.0000.1001", "02:00:00:00:10:0G", "02:00:00:00:10:0", "２:00:00:00:10:01", "02:00:00:00:10:01\n:",
    "", " ", " 02:00:00:00:10:01", "02:00:00:00:10:01 ", "﻿02:00:00:00:10:01", "02 00 00 00 10 01", "o2:00:00:00:10:01",
]  # fmt: skip
NON_TESTI: list[Any] = [None, 5, 2.5, True, [], {}, ["02:00:00:00:10:01"]]
AUTH = ["open", "wep", "wpa", "wpa2", "wpa3", "unknown", "WPA2", "", "wpa2-enterprise", 3, None]
TIPI = ["deauth", "twin", "impostor", "beacon_flood", "", "probe", "DEAUTH", "x" * 40, "\ud800", "a\nb", 7, None]


def bssid_casuale(rnd: random.Random) -> str:
    b = [rnd.randrange(256) for _ in range(6)]
    if rnd.random() < 0.85:
        b[0] &= 0xFE
    sep = rnd.choice([":", ":", "-", ""])
    s = sep.join(f"{x:02X}" if rnd.random() < 0.6 else f"{x:02x}" for x in b)
    r = rnd.random()
    if r < 0.08:
        s = s[:-1]
    elif r < 0.14:
        s = s.replace(s[rnd.randrange(len(s))], rnd.choice("gZ: -."), 1)
    elif r < 0.18:
        s = " " + s + "\n"
    return s


def ssid_casuale(rnd: random.Random) -> str:
    n = rnd.choice([0, 1, 1, 2, 3])
    s = "".join(rnd.choice(PEZZI_SSID) for _ in range(n))
    if rnd.random() < 0.3:
        s = "".join(rnd.choice("ABCdef 123-_.!àèì") for _ in range(rnd.randrange(1, 40)))
    return s


def numero_casuale(rnd: random.Random) -> Any:
    return rnd.choice([0, 1, 6, 13, 14, 15, -1, -48, -90, -127, -128, 20, 21, 2**32 - 1, 2**32, 3.0, 2.5, -0.0, True, False, None, "6", [6], rnd.randrange(-200, 300)])


def evento_casuale(rnd: random.Random) -> Any:
    if rnd.random() < 0.04:
        return rnd.choice([None, [], "allarme", 5])
    d: dict[str, Any] = {}
    for k, gen in (
        ("type", lambda: rnd.choice(TIPI)),
        ("ssid", lambda: ssid_casuale(rnd) if rnd.random() < 0.9 else rnd.choice(NON_TESTI)),
        ("bssid", lambda: bssid_casuale(rnd) if rnd.random() < 0.9 else rnd.choice(NON_TESTI)),
        ("channel", lambda: rnd.randrange(0, 15) if rnd.random() < 0.8 else numero_casuale(rnd)),
        ("count", lambda: rnd.randrange(0, 500) if rnd.random() < 0.8 else numero_casuale(rnd)),
        ("rssi", lambda: rnd.randrange(-100, -20) if rnd.random() < 0.8 else numero_casuale(rnd)),
        ("t_s", lambda: rnd.randrange(0, 20000) if rnd.random() < 0.8 else numero_casuale(rnd)),
        ("simulated", lambda: rnd.choice([True, False, 1, "true", None])),
    ):
        if rnd.random() < 0.92:
            d[k] = gen()
    return d


def rete_casuale(rnd: random.Random) -> Any:
    if rnd.random() < 0.03:
        return rnd.choice([None, "rete", 3])
    return {
        "ssid": ssid_casuale(rnd) if rnd.random() < 0.9 else rnd.choice(NON_TESTI),
        "bssid": bssid_casuale(rnd),
        "channel": rnd.randrange(0, 15) if rnd.random() < 0.9 else numero_casuale(rnd),
        "auth": rnd.choice(AUTH),
        "rssi": rnd.randrange(-95, -25) if rnd.random() < 0.85 else numero_casuale(rnd),
        "mine": rnd.choice([True, False, False, 1, None]),
    }


def stato_casuale(rnd: random.Random) -> Any:
    if rnd.random() < 0.03:
        return rnd.choice([None, [], "stato"])
    canali = [{"channel": c, "networks": rnd.randrange(0, 8), "frames": rnd.randrange(0, 3000) if rnd.random() < 0.8 else 0} for c in range(1, 14)]
    rnd.shuffle(canali)
    if rnd.random() < 0.3:
        canali = canali[: rnd.randrange(14)] + [rnd.choice([{"channel": 0}, {"channel": 99, "frames": 5}, "x", {"channel": 6, "frames": -3}])]
    if rnd.random() < 0.1:
        canali = [{"channel": c, "networks": 0, "frames": 0} for c in range(1, 14)]
    return {
        "active": rnd.choice([True, False, 1, None]),
        "channel": rnd.randrange(0, 14) if rnd.random() < 0.9 else numero_casuale(rnd),
        "frames": rnd.randrange(0, 100000),
        "networks": [rete_casuale(rnd) for _ in range(rnd.choice([0, 1, 3, 8, 45]))] if rnd.random() < 0.95 else "x",
        "channels": canali if rnd.random() < 0.95 else None,
        "alarms": [evento_casuale(rnd) for _ in range(rnd.choice([0, 1, 4, 25]))],
    }


def mie_reti_casuali(rnd: random.Random) -> Any:
    voci = []
    for _ in range(rnd.choice([0, 1, 2, 3, 5, 9, 12])):
        r = rnd.random()
        if r < 0.05:
            voci.append(rnd.choice([None, "rete", 4, ["Casa"]]))
            continue
        v: dict[str, Any] = {}
        if rnd.random() < 0.95:
            v["ssid"] = rnd.choice(["Casa", "Ufficio", "Laboratorio", ssid_casuale(rnd)]) if rnd.random() < 0.95 else rnd.choice(NON_TESTI)
        if rnd.random() < 0.95:
            v["bssids"] = [bssid_casuale(rnd) if rnd.random() < 0.95 else rnd.choice(NON_TESTI) for _ in range(rnd.choice([0, 1, 2, 4, 6]))] if rnd.random() < 0.95 else "02:00:00:00:10:01"
        if rnd.random() < 0.05:
            v["extra"] = 1
        voci.append(v)
    return voci


# ---------------- casi ----------------


def casi_costanti() -> dict[str, Any]:
    return {
        "percorso": W.PERCORSO_MIE_RETI, "max_reti": W.MAX_RETI, "max_bssid": W.MAX_BSSID, "max_ssid_byte": W.MAX_SSID_BYTE,
        "canali": W.CANALI, "canali_liberi": list(W.CANALI_LIBERI), "max_allarmi": W.MAX_ALLARMI, "max_avvisi": W.MAX_AVVISI,
        "max_annidamento": W.MAX_ANNIDAMENTO, "tipi": list(W.TIPI), "protezioni": W.PROTEZIONI, "colonne_allarmi": list(W.COLONNE_ALLARMI),
        "colonne_reti": list(W.COLONNE_RETI), "colonne_canali": list(W.COLONNE_CANALI), "intestazione_csv": list(W.INTESTAZIONE_CSV),
        "nota_privacy": W.NOTA_PRIVACY,
    }  # fmt: skip


def casi_testi(rnd: random.Random) -> dict[str, list[Any]]:
    bssid = [{"in": J(b), "r": W.normalizza_bssid(b)} for b in BSSID_PROVA + NON_TESTI]
    bssid += [{"in": b, "r": W.normalizza_bssid(b)} for b in (bssid_casuale(rnd) for _ in range(300))]
    ssid_in = PEZZI_SSID + NON_TESTI + ["", "x" * 33, "é" * 16 + "a", "😀" * 8, "😀" * 8 + "a", "a\ud800b"] + [ssid_casuale(rnd) for _ in range(200)]
    ssid = [{"in": J(s), "r": W.errore_ssid(s)} for s in ssid_in]
    nomi = [{"ssid": J(s), "bssid": J(b), "rete": J(W.nome_rete(s, b)), "visibile": J(W.ssid_visibile(s))}
            for s, b in [(s, rnd.choice(["", "02:00:00:00:10:01", None, "x\n" * 30])) for s in ssid_in]]  # fmt: skip
    leggibili = [{"t": J(t), "m": m, "r": J(W.leggibile(t, m))} for t in PEZZI_SSID + ["😀" * 50, "a\ud800" * 30, "x" * 41, "x" * 40] for m in (0, 1, 24, 40)]
    protezioni = [{"in": J(a), "r": W.protezione(a)} for a in AUTH + [[], "__proto__", "constructor", "toString"]]
    tempi = [{"t": t, "r": W.tempo(t)} for t in [0, 1, 59, 60, 61, 599, 600, 3599, 3600, 3661, 35999, 36000, 86399, 86400, 359999, 2**32 - 1] + [rnd.randrange(0, 10**6) for _ in range(40)]]
    return {"bssid": bssid, "ssid": ssid, "nomi": nomi, "leggibile": leggibili, "protezione": protezioni, "tempo": tempi}


def caso_allarme(d: Any, sim: bool) -> dict[str, Any]:
    a = W.allarme(d, sim)
    return {
        "d": J(d), "sim": sim, "a": J(a), "riga": J(W.riga_allarme(a)), "testo": J(W.testo_allarme(a)), "descrizione": J(W.descrizione(a)),
        "nome_tipo": J(W.nome_tipo(a["type"])), "consiglio": W.consiglio(a["type"]), "conteggio": W.conteggio(a), "chiave": J(W.chiave_allarme(a)),
    }  # fmt: skip


def casi_allarmi(rnd: random.Random) -> dict[str, list[Any]]:
    fissi = [
        {"type": "deauth", "ssid": "Casa", "bssid": "02:00:00:00:10:01", "channel": 6, "count": 25, "rssi": -48, "t_s": 42},
        {"type": "deauth", "ssid": "", "bssid": "02:00:00:00:10:01", "channel": 6, "count": 1, "rssi": -48, "t_s": 3725},
        {"type": "twin", "ssid": "Casa", "bssid": "02:00:00:00:66:01", "channel": 6, "count": 1, "rssi": -41, "t_s": 12},
        {"type": "impostor", "ssid": "Laboratorio", "bssid": "02:00:00:00:66:02", "channel": 1, "count": 3, "rssi": 0, "t_s": 0},
        {"type": "beacon_flood", "ssid": "Rete finta 24", "bssid": "02:00:00:00:F0:18", "channel": 6, "count": 30, "rssi": -64, "t_s": 14, "simulated": True},
        {"type": "beacon_flood", "count": 1},
        {"type": "probe", "ssid": "x", "bssid": "zz"},
        {"type": "deauth", "ssid": "=1+1", "bssid": "02:00:00:00:10:01", "channel": 14, "count": 2**32 - 1, "rssi": -127, "t_s": 2**32 - 1},
        {"type": "deauth", "channel": 15, "count": 2**32, "rssi": -128, "t_s": -1},
        {"type": "deauth", "channel": 6.0, "count": 2.5, "rssi": True, "t_s": "5"},
        {"type": "twin", "ssid": "\ud800x", "bssid": "02:00:00:00:66:01"},
        {}, None, [], "deauth",
    ]
    allarmi = [caso_allarme(d, s) for d in fissi for s in (False, True)]
    allarmi += [caso_allarme(evento_casuale(rnd), rnd.random() < 0.2) for _ in range(250)]
    unisci = []
    for _ in range(60):
        base = [evento_casuale(rnd) for _ in range(rnd.randrange(0, 8))]
        nuovi = [rnd.choice(base) if base and rnd.random() < 0.4 else evento_casuale(rnd) for _ in range(rnd.randrange(0, 8))]
        massimo = rnd.choice([0, 1, 3, 5, 200])
        v, n = [W.allarme(x) for x in base], [W.allarme(x) for x in nuovi]
        unisci.append({"vecchi": J(base), "nuovi": J(nuovi), "massimo": massimo, "r": J(W.unisci_allarmi(v, n, massimo))})
    riassunti = []
    for _ in range(80):
        lista = [evento_casuale(rnd) for _ in range(rnd.choice([0, 1, 2, 5, 12]))]
        riassunti.append({"allarmi": J(lista), "r": W.riassunto_allarmi([W.allarme(x) for x in lista])})
    return {"allarmi": allarmi, "unisci": unisci, "riassunti": riassunti}


def casi_stato(rnd: random.Random) -> dict[str, list[Any]]:
    statistiche = []
    for d in [{"frames": 1, "networks": 1, "channel": 1}, {"frames": 0, "networks": 0, "channel": 0}, {"frames": 1234, "networks": 7, "channel": 6}, {}, None, "x",
              {"frames": -1, "networks": 2**16, "channel": 14}, {"frames": 2**32 - 1, "networks": 2**16 - 1, "channel": 13}] + [
              {"frames": numero_casuale(rnd), "networks": numero_casuale(rnd), "channel": numero_casuale(rnd)} for _ in range(60)]:  # fmt: skip
        s = W.statistiche(d)
        for scelto in (0, 6):
            statistiche.append({"d": J(d), "scelto": scelto, "s": s, "testo": W.testo_statistiche(s, scelto)})
    stati = []
    for d in [None, {}, {"active": True}] + [stato_casuale(rnd) for _ in range(80)]:
        sim = rnd.random() < 0.3
        st = W.stato(d, sim)
        stati.append({
            "d": J(d), "sim": sim, "r": J(st), "righe_reti": J(W.righe_reti(st["networks"])),
            "ordine": [r["bssid"] for r in W.ordina_reti(st["networks"])], "righe_canali": W.righe_canali(st["channels"], st["channel"]),
            "barre": W.barre_canali(st["channels"]), "consigliato": W.canale_consigliato(st["channels"]),
            "testo_consigliato": W.testo_canale_consigliato(W.canale_consigliato(st["channels"])),
        })  # fmt: skip
    barre = [{"f": f, "r": W.barra_testo(f)} for f in [0, 0.001, 0.024, 0.025, 0.026, 0.05, 0.5, 0.975, 0.99, 1] + [rnd.random() for _ in range(30)]]
    return {"statistiche": statistiche, "stati": stati, "barre_testo": barre}


def file_mie_reti(rnd: random.Random) -> list[bytes]:
    validi = [
        b"", b"  \n", b"[]", b"\xef\xbb\xbf[]", "﻿﻿[]".encode(),
        json.dumps([{"ssid": "Casa", "bssids": ["02:00:00:00:10:01"]}]).encode(),
        json.dumps([{"ssid": "Casa", "bssids": ["02:00:00:00:10:01", "02-00-00-00-10-01", "zz", 7]}, {"ssid": "Casa", "bssids": ["02:00:00:00:10:04"]},
                    {"ssid": "", "bssids": ["02:00:00:00:10:05"]}, {"ssid": "x" * 33, "bssids": ["02:00:00:00:10:05"]}, {"ssid": "Vuota", "bssids": []}, "rete"]).encode(),
        json.dumps([{"ssid": f"R{i}", "bssids": [f"02:00:00:00:{i:02X}:{j:02X}" for j in range(6)]} for i in range(10)]).encode(),
        json.dumps([{"ssid": "é日😀", "bssids": ["02:00:00:00:10:01"]}], ensure_ascii=False).encode(),
        json.dumps([{"ssid": "a\u0000b\"c\\d\n \u007f", "bssids": ["02:00:00:00:10:01"]}], ensure_ascii=False).encode(),
        b'[{"ssid": "\\ud800", "bssids": ["02:00:00:00:10:01"]}]', b'[{"ssid": "\\ud83d\\ude00", "bssids": ["02:00:00:00:10:01"]}]',
        b'[{"ssid": "A", "ssid": "B", "bssids": ["02:00:00:00:10:01"]}]', b'[{"__proto__": 1, "ssid": "A", "bssids": ["02:00:00:00:10:01"]}]',
        b'{"ssid": "A"}', b"5", b'"x"', b"null", b"[NaN]", b"[Infinity]", b"[-Infinity]", b"[1e400]", b'[{"ssid": 1e400}]', b"[1,]", b"[", b"{",
        b"\xff\xfe[]", b"\xc0\xaf", b"\xed\xa0\x80", b"[\"\xe8\"]", b"[\"\t\"]", b"[01]", b"[.5]", b"[+1]", b"[] x", b"[]\n\n",
        b"[" * 32 + b"]" * 32, b"[" * 33 + b"]" * 33, b'["[[[[' + b"[" * 40 + b'"]', b'[{"ssid": "a\\"[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[[", "bssids": []}]',
        json.dumps([{"ssid": f"Rete {i}", "bssids": ["zz"] * 3} for i in range(12)]).encode(),
    ]  # fmt: skip
    for _ in range(150):
        validi.append(json.dumps(mie_reti_casuali(rnd), ensure_ascii=rnd.random() < 0.5).encode("utf-8", "surrogatepass"))
    # file rovinati: byte cambiati, tolti o aggiunti a caso
    for _ in range(150):
        b = bytearray(json.dumps(mie_reti_casuali(rnd), ensure_ascii=False).encode("utf-8", "surrogatepass"))
        for _k in range(rnd.choice([1, 1, 2, 4])):
            if not b:
                break
            i = rnd.randrange(len(b))
            op = rnd.random()
            if op < 0.4:
                b[i] = rnd.choice([rnd.randrange(256), ord(rnd.choice('[]{}",:\\ ')), rnd.randrange(0x20, 0x7F)])
            elif op < 0.7:
                del b[i]
            else:
                b.insert(i, rnd.randrange(256))
        validi.append(bytes(b))
    return validi


def casi_mie_reti(rnd: random.Random) -> dict[str, list[Any]]:
    letture = []
    for dati in file_mie_reti(rnd):
        e = esito(W.leggi_mie_reti, dati)
        caso = {"dati": dati.hex(), "r": e}
        if "ok" in e:
            caso["scritto"] = J(W.scrivi_mie_reti(W.leggi_mie_reti(dati)["reti"]))
        letture.append(caso)
    normalizza = [{"voci": J(v), "r": esito(W.normalizza_mie_reti, v)} for v in [None, "x", {}, 5, [None], [{}], [{"ssid": "A"}]] + [mie_reti_casuali(rnd) for _ in range(120)]]
    aggiungi = []
    for _ in range(80):
        reti = W.normalizza_mie_reti(mie_reti_casuali(rnd))["reti"]
        for _k in range(rnd.choice([1, 3, 6])):
            if reti and rnd.random() < 0.5:
                ssid = rnd.choice(reti)["ssid"]
            else:
                ssid = rnd.choice(["Casa", "Nuova", "", None, "x" * 33, "a\ud800", ssid_casuale(rnd)])
            bssid = rnd.choice([bssid_casuale(rnd), bssid_casuale(rnd), "FF:FF:FF:FF:FF:FF", None, 5])
            e = esito(W.aggiungi_rete, reti, ssid, bssid)
            aggiungi.append({"reti": J(reti), "ssid": J(ssid), "bssid": J(bssid), "r": e})
            if "ok" in e:
                reti = W.aggiungi_rete(reti, ssid, bssid)
    togli = []
    for _ in range(60):
        reti = W.normalizza_mie_reti(mie_reti_casuali(rnd))["reti"]
        if reti and rnd.random() < 0.8:
            r = rnd.choice(reti)
            ssid, bssid = r["ssid"], rnd.choice(r["bssids"] + ["02:00:00:00:99:99"])
        else:
            ssid, bssid = "Nessuna", "02:00:00:00:99:99"
        togli.append({"reti": J(reti), "ssid": J(ssid), "bssid": bssid, "bssid_r": J(W.togli_bssid(reti, ssid, bssid)), "rete_r": J(W.togli_rete(reti, ssid)),
                      "testo": J(W.testo_mie_reti(reti))})  # fmt: skip
    avvio = []
    for c in [0, 1, 6, 13, 14, -1, 1.0, 1.5, True, False, None, "6", [6], 2**40]:
        for reti in (None, [], [{"ssid": "Casa", "bssids": ["02-00-00-00-10-01"]}, {"ssid": "", "bssids": []}]):
            avvio.append({"canale": J(c), "reti": J(reti), "r": esito(W.argomenti_avvio, c, reti)})
    for _ in range(40):
        reti, c = mie_reti_casuali(rnd), rnd.randrange(0, 14)
        avvio.append({"canale": c, "reti": J(reti), "r": esito(W.argomenti_avvio, c, reti)})
    return {"letture": letture, "normalizza": normalizza, "aggiungi": aggiungi, "togli": togli, "avvio": avvio}


def casi_rapporto(rnd: random.Random) -> dict[str, list[Any]]:
    csv = []
    rapporti = []
    for _ in range(80):
        lista = [evento_casuale(rnd) for _ in range(rnd.choice([0, 1, 3, 8]))]
        sim = rnd.random() < 0.3
        allarmi = [W.allarme(x, sim) for x in lista]
        csv.append({"allarmi": J(lista), "sim": sim, "r": J(W.csv_allarmi(allarmi))})
        mie = rnd.choice([None, [], W.normalizza_mie_reti(mie_reti_casuali(rnd))["reti"]])
        creato = rnd.choice(["30/11/2026 10:00", "01/01/2027 00:00"])
        firmware = rnd.choice(["", "0.7.0", "0.7.0-virtuale", "x\n" * 30])
        rapporti.append({"allarmi": J(lista), "sim": sim, "creato": creato, "firmware": J(firmware), "mie_reti": J(mie),
                         "r": J(W.testo_rapporto(allarmi, creato=creato, firmware=firmware, mie_reti=mie))})  # fmt: skip
    nomi = [{"quando": q, "est": e, "r": W.nome_file_rapporto(q, e)} for q in ("20261130-1000", "x") for e in ("txt", "csv")]
    return {"csv": csv, "rapporti": rapporti, "nomi_file": nomi}


def main() -> None:
    dati: dict[str, Any] = {"costanti": casi_costanti()}
    for semi, f in ((1, casi_testi), (2, casi_allarmi), (3, casi_stato), (4, casi_mie_reti), (5, casi_rapporto)):
        dati.update(f(random.Random(f"wids-{semi}")))
    scrivi("wids", dati)


if __name__ == "__main__":
    main()
