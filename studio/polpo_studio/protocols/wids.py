"""Sentinella Wi-Fi: la parte pura (allarmi spiegati, tabelle, «le mie reti», rapporto).

La Sentinella gira sul Polpo (comandi ``wids.start`` / ``wids.stop`` / ``wids.state``, eventi ``wids.alarm`` e
``wids.stats``: vedi studio/docs/PROTOCOLLO_POLPO_LINK.md, «Sentinella Wi-Fi»). Il Polpo ascolta soltanto le trame di
gestione e non trasmette niente; dei dispositivi delle persone non conosce nemmeno l'indirizzo: qui arrivano solo i
BSSID dei router.

Qui si mettono in parole gli allarmi, si preparano le tabelle delle reti e dei canali, si controlla e si scrive il
file delle «mie reti» (``/polpo/wifi/mie_reti.json``) e si compone il rapporto (testo e CSV). Copia JavaScript con
gli stessi risultati: site/assets/js/studio/protocolli/wids.js (casi di prova: site/tests/studio/casi/genera_wids.py).
I testi sono in italiano; per Polpo Studio per PC alcune funzioni li danno anche in inglese (``lingua="en"``).
"""

from __future__ import annotations

import json
import re
from typing import Any

PERCORSO_MIE_RETI = "/polpo/wifi/mie_reti.json"
MAX_RETI = 8  # reti nel file delle «mie reti» (e in ``mine`` di wids.start)
MAX_BSSID = 4  # router (BSSID) per rete
MAX_SSID_BYTE = 32
CANALI = 13  # la Sentinella ascolta i canali da 1 a 13
CANALI_LIBERI = (1, 6, 11)  # i tre canali a 2,4 GHz che non si sovrappongono
MAX_ALLARMI = 200  # quanti allarmi tiene Polpo Studio
MAX_AVVISI = 20
MAX_ANNIDAMENTO = 32  # livelli di elenchi e oggetti nel file delle mie reti

TIPI = ("deauth", "twin", "impostor", "beacon_flood")

# Nome breve di ogni tipo di allarme, e al plurale per i riassunti.
_NOME_TIPO = {
    "deauth": ("Disconnessioni forzate", "Forced disconnections"),
    "twin": ("Rete gemella", "Twin network"),
    "impostor": ("Rete imitata", "Imitated network"),
    "beacon_flood": ("Reti finte", "Fake networks"),
}
_CONTA_TIPO = {
    "deauth": ("attacco di disconnessione", "attacchi di disconnessione"),
    "twin": ("rete gemella", "reti gemelle"),
    "impostor": ("rete imitata", "reti imitate"),
    "beacon_flood": ("valanga di reti finte", "valanghe di reti finte"),
}
_DESCRIZIONE = {
    "deauth": ("Qualcuno sta buttando giù la rete {rete}", "Someone is knocking the network {rete} offline"),
    "twin": ("Rete gemella di {rete} con sicurezza più debole", "Twin of the network {rete} with weaker security"),
    "impostor": ("Qualcuno imita la tua rete {rete}", "Someone is imitating your network {rete}"),
    "beacon_flood": ("Centinaia di reti finte", "Hundreds of fake networks"),
}
_CONSIGLIO = {
    "deauth": (
        "Un dispositivo vicino manda trame di disconnessione: chi è collegato alla rete continua a perdere il "
        "collegamento. Se la rete è tua, sul router attiva WPA3 o la protezione delle trame di gestione (802.11w, PMF).",
        "A nearby device is sending disconnection frames: whoever is connected to the network keeps losing the "
        "connection. If the network is yours, turn on WPA3 or management frame protection (802.11w, PMF) on the router.",
    ),
    "twin": (
        "C'è una seconda rete con lo stesso nome ma meno protetta (per esempio aperta): può essere una trappola per "
        "leggere ciò che passa o rubare le password. Non collegarti alla copia; se il telefono te la propone, "
        "dimentica la rete e ricollegati controllando la protezione.",
        "There is a second network with the same name but less protection (for example open): it can be a trap to "
        "read the traffic or steal passwords. Do not connect to the copy; if your phone offers it, forget the "
        "network and reconnect checking the security.",
    ),
    "impostor": (
        "Un router che non è nell'elenco delle tue reti trasmette il nome della tua rete. Se è un tuo ripetitore "
        "nuovo, aggiungi il suo BSSID in «Le mie reti»; altrimenti qualcuno la sta imitando.",
        "A router that is not in your list of networks is broadcasting your network's name. If it is a new repeater "
        "of yours, add its BSSID in “My networks”; otherwise someone is imitating it.",
    ),
    "beacon_flood": (
        "Qualcuno annuncia molte reti finte tutte insieme, per confondere i telefoni vicini. Di solito è solo un "
        "disturbo: non collegarti a reti che non conosci.",
        "Someone is announcing many fake networks at once, to confuse nearby phones. It is usually just a "
        "nuisance: do not connect to networks you do not know.",
    ),
}
PROTEZIONI = {"open": "aperta", "wep": "WEP", "wpa": "WPA", "wpa2": "WPA2", "wpa3": "WPA3", "unknown": "sconosciuta"}
_PROTEZIONI_EN = {"open": "open", "unknown": "unknown"}

COLONNE_ALLARMI = ("Quando", "Tipo", "Che cosa succede", "BSSID", "Canale", "Segnale", "Quanti")
COLONNE_RETI = ("Rete", "BSSID", "Canale", "Protezione", "Segnale", "Tua")
COLONNE_CANALI = ("Canale", "Reti", "Trame", "Occupazione")
INTESTAZIONE_CSV = ("tempo_s", "tempo", "tipo", "descrizione", "ssid", "bssid", "canale", "segnale_dbm", "quanti", "simulato")

NOTA_PRIVACY = (
    "La Sentinella ascolta soltanto: il Polpo non trasmette niente. Dalle trame legge solo i BSSID dei router "
    "(indirizzi pubblici) e i nomi delle reti, mai gli indirizzi dei dispositivi delle persone."
)

_BSSID = re.compile(r"[0-9A-Fa-f]{2}([:-]?)[0-9A-Fa-f]{2}(?:\1[0-9A-Fa-f]{2}){4}")
_CONTROLLO = re.compile(r"[\x00-\x1f\x7f-\x9f]")
_SPAZI = " \t\r\n"
_BARRA = 20  # caratteri della barra di testo dell'occupazione


class MieRetiNonValide(ValueError):
    """Il file delle «mie reti», o una rete da aggiungere, non va bene: il messaggio spiega perché."""


class ArgomentoNonValido(ValueError):
    """Un valore per wids.start che il Polpo rifiuterebbe."""


# ---------------- piccoli strumenti ----------------


def _l(coppia: tuple[str, str], lingua: str) -> str:
    return coppia[1] if lingua == "en" else coppia[0]


def _intero(v: Any, minimo: int, massimo: int, predefinito: int = 0) -> int:
    """Un numero intero nell'intervallo (anche 3.0 vale 3, come in JavaScript), altrimenti ``predefinito``."""
    if isinstance(v, bool):
        return predefinito
    if isinstance(v, float) and v.is_integer():
        v = int(v)
    if isinstance(v, int) and minimo <= v <= massimo:
        return v
    return predefinito


def _testo(v: Any) -> str:
    return v if isinstance(v, str) else ""


def leggibile(testo: str, massimo: int = 0) -> str:
    """Il testo con i caratteri di controllo sostituiti da «�» (un nome di rete può contenere di tutto);
    con ``massimo`` al più quei caratteri, con «…» se è stato accorciato."""
    s = _CONTROLLO.sub("�", testo)
    if massimo and len(s) > massimo:
        s = s[:massimo] + "…"
    return s


def _plurale(n: int, uno: str, tanti: str) -> str:
    return f"{n} {uno if n == 1 else tanti}"


def _ha_surrogati(s: str) -> bool:
    return any(0xD800 <= ord(c) <= 0xDFFF for c in s)


# ---------------- BSSID e nomi di rete ----------------


def normalizza_bssid(testo: Any) -> str | None:
    """«aa-bb-cc-dd-ee-ff», «AABBCCDDEEFF»… → «AA:BB:CC:DD:EE:FF». None se non è il BSSID di un router
    (sei coppie di cifre esadecimali, non tutto zero, non un indirizzo di gruppo come FF:FF:FF:FF:FF:FF)."""
    if not isinstance(testo, str):
        return None
    s = testo.strip(_SPAZI)
    if not _BSSID.fullmatch(s):
        return None
    cifre = re.sub(r"[:-]", "", s).upper()
    primo = int(cifre[:2], 16)
    if primo & 1 or cifre == "000000000000":
        return None
    return ":".join(cifre[i : i + 2] for i in range(0, 12, 2))


def errore_ssid(ssid: Any) -> str | None:
    """Perché il nome non può essere quello di una tua rete (None se va bene)."""
    if not isinstance(ssid, str) or ssid == "":
        return "manca il nome della rete"
    if _ha_surrogati(ssid):
        return "il nome contiene caratteri rovinati"
    if len(ssid.encode("utf-8")) > MAX_SSID_BYTE:
        return f"il nome è più lungo di {MAX_SSID_BYTE} byte"
    return None


def nome_rete(ssid: Any, bssid: Any = "", lingua: str = "it") -> str:
    """«Casa», oppure «senza nome (AA:BB:…)» per una rete nascosta."""
    s = _testo(ssid)
    if s:
        return f"«{leggibile(s, 40)}»" if lingua != "en" else f"“{leggibile(s, 40)}”"
    b = _testo(bssid)
    senza = "senza nome" if lingua != "en" else "with no name"
    return f"{senza} ({leggibile(b, 20)})" if b else senza


def ssid_visibile(ssid: Any) -> str:
    """Il nome da mostrare in una tabella: «(nascosta)» se manca."""
    s = _testo(ssid)
    return leggibile(s, 40) if s else "(nascosta)"


def protezione(auth: Any, lingua: str = "it") -> str:
    a = auth if isinstance(auth, str) and auth in PROTEZIONI else "unknown"
    return _PROTEZIONI_EN.get(a, PROTEZIONI[a]) if lingua == "en" else PROTEZIONI[a]


# ---------------- allarmi ----------------


def allarme(d: Any, simulato: bool = False) -> dict[str, Any]:
    """Un allarme ricevuto (evento ``wids.alarm`` o voce di ``alarms``), con i campi controllati."""
    d = d if isinstance(d, dict) else {}
    tipo = _testo(d.get("type"))
    return {
        "type": tipo,
        "ssid": _testo(d.get("ssid")),
        "bssid": normalizza_bssid(d.get("bssid")) or "",
        "channel": _intero(d.get("channel"), 0, 14),
        "count": _intero(d.get("count"), 0, 0xFFFFFFFF),
        "rssi": _intero(d.get("rssi"), -127, 20),
        "t_s": _intero(d.get("t_s"), 0, 0xFFFFFFFF),
        "simulated": bool(simulato) or d.get("simulated") is True,
    }


def nome_tipo(tipo: str, lingua: str = "it") -> str:
    if tipo in _NOME_TIPO:
        return _l(_NOME_TIPO[tipo], lingua)
    return ("Altro: " if lingua != "en" else "Other: ") + (leggibile(tipo, 24) or "?")


def descrizione(a: dict[str, Any], lingua: str = "it") -> str:
    """La frase dell'allarme, es. «Qualcuno sta buttando giù la rete «Casa»»."""
    t = a.get("type", "")
    if t in _DESCRIZIONE:
        return _l(_DESCRIZIONE[t], lingua).format(rete=nome_rete(a.get("ssid"), a.get("bssid"), lingua))
    if lingua == "en":
        return f"Unknown alarm “{leggibile(t, 24)}” about the network {nome_rete(a.get('ssid'), a.get('bssid'), lingua)}"
    return f"Allarme sconosciuto «{leggibile(t, 24)}» sulla rete {nome_rete(a.get('ssid'), a.get('bssid'), lingua)}"


def consiglio(tipo: str, lingua: str = "it") -> str:
    """Che cosa fare quando scatta un allarme di questo tipo."""
    if tipo in _CONSIGLIO:
        return _l(_CONSIGLIO[tipo], lingua)
    if lingua == "en":
        return "An alarm this version of Polpo Studio does not know: update Polpo Studio."
    return "Un allarme che questa versione di Polpo Studio non conosce: aggiorna Polpo Studio."


def tempo(t_s: int) -> str:
    """Secondi dall'accensione della Sentinella → «0:42», «12:05», «1:02:03»."""
    t = max(0, int(t_s))
    h, m, s = t // 3600, t % 3600 // 60, t % 60
    return f"{h}:{m:02d}:{s:02d}" if h else f"{m}:{s:02d}"


def conteggio(a: dict[str, Any], lingua: str = "it") -> str:
    """Quante trame (o reti nuove) hanno fatto scattare l'allarme."""
    n = a.get("count", 0)
    en = lingua == "en"
    if a.get("type") == "deauth":
        return _plurale(n, "disconnection frame", "disconnection frames") if en else _plurale(n, "trama di disconnessione", "trame di disconnessione")
    if a.get("type") == "beacon_flood":
        return _plurale(n, "new network", "new networks") if en else _plurale(n, "rete nuova", "reti nuove")
    return _plurale(n, "frame", "frames") if en else _plurale(n, "trama", "trame")


def segnale(rssi: int) -> str:
    return f"{rssi} dBm" if rssi else "—"


def canale(c: int) -> str:
    return str(c) if c else "—"


def riga_allarme(a: dict[str, Any], lingua: str = "it") -> list[str]:
    """Le celle di una riga della tabella degli allarmi (vedi ``COLONNE_ALLARMI``)."""
    return [
        tempo(a["t_s"]), nome_tipo(a["type"], lingua), descrizione(a, lingua), a["bssid"] or "—", canale(a["channel"]),
        segnale(a["rssi"]), conteggio(a, lingua),
    ]  # fmt: skip


def testo_allarme(a: dict[str, Any], lingua: str = "it") -> str:
    """Una riga per il registro e le notifiche."""
    en = lingua == "en"
    parti = [f"[{tempo(a['t_s'])}] {descrizione(a, lingua)}"]
    if a["channel"]:
        parti.append(f"{'channel' if en else 'canale'} {a['channel']}")
    parti.append(conteggio(a, lingua))
    if a["rssi"]:
        parti.append(segnale(a["rssi"]))
    if a.get("simulated"):
        parti.append("SIMULATED" if en else "SIMULATO")
    return " · ".join(parti)


def chiave_allarme(a: dict[str, Any]) -> list[Any]:
    """Lo stesso allarme arriva come evento e nelle risposte di ``wids.state``: questo lo riconosce."""
    return [a["type"], a["ssid"], a["bssid"], a["t_s"], a["count"]]


def _chiave(a: dict[str, Any]) -> tuple[Any, ...]:
    return tuple(chiave_allarme(a))


def unisci_allarmi(vecchi: list[dict[str, Any]], nuovi: list[dict[str, Any]], massimo: int = MAX_ALLARMI) -> list[dict[str, Any]]:
    """Gli allarmi già visti più quelli nuovi, senza doppioni (lo stesso allarme arriva come evento e in
    ``wids.state``); al più gli ultimi ``massimo``."""
    out = list(vecchi)
    viste = {_chiave(a) for a in out}
    for a in nuovi:
        k = _chiave(a)
        if k not in viste:
            viste.add(k)
            out.append(a)
    return out[-massimo:] if massimo > 0 else []


def riassunto_allarmi(allarmi: list[dict[str, Any]]) -> str:
    """«Nessun allarme.» oppure «3 allarmi: 2 attacchi di disconnessione, 1 rete gemella.»"""
    if not allarmi:
        return "Nessun allarme."
    conta: dict[str, int] = {}
    for a in allarmi:
        k = a["type"] if a["type"] in _CONTA_TIPO else "?"
        conta[k] = conta.get(k, 0) + 1
    parti = [_plurale(conta[t], *_CONTA_TIPO[t]) for t in TIPI if t in conta]
    if "?" in conta:
        parti.append(_plurale(conta["?"], "altro", "altri"))
    return f"{_plurale(len(allarmi), 'allarme', 'allarmi')}: {', '.join(parti)}."


# ---------------- statistiche e stato ----------------


def statistiche(d: Any) -> dict[str, int]:
    """L'evento ``wids.stats``, controllato."""
    d = d if isinstance(d, dict) else {}
    return {
        "frames": _intero(d.get("frames"), 0, 0xFFFFFFFF),
        "networks": _intero(d.get("networks"), 0, 0xFFFF),
        "channel": _intero(d.get("channel"), 0, CANALI),
    }


def testo_statistiche(s: dict[str, int], scelto: int = 0, lingua: str = "it") -> str:
    """«1234 trame di gestione · 7 reti · canale 6 (li ascolta tutti, da 1 a 13)»."""
    if lingua == "en":
        ch = f"channel {canale(s['channel'])}" + (" (listening to all of them, 1 to 13)" if scelto == 0 else "")
        return " · ".join([_plurale(s["frames"], "management frame", "management frames"), _plurale(s["networks"], "network", "networks"), ch])
    ch = f"canale {canale(s['channel'])}" + (" (li ascolta tutti, da 1 a 13)" if scelto == 0 else "")
    return " · ".join([_plurale(s["frames"], "trama di gestione", "trame di gestione"), _plurale(s["networks"], "rete", "reti"), ch])


def _rete(d: Any) -> dict[str, Any]:
    d = d if isinstance(d, dict) else {}
    auth = d.get("auth")
    return {
        "ssid": _testo(d.get("ssid")),
        "bssid": normalizza_bssid(d.get("bssid")) or "",
        "channel": _intero(d.get("channel"), 0, 14),
        "auth": auth if isinstance(auth, str) and auth in PROTEZIONI else "unknown",
        "rssi": _intero(d.get("rssi"), -127, 20),
        "mine": d.get("mine") is True,
    }


def canali(lista: Any) -> list[dict[str, int]]:
    """Sempre 13 voci, dal canale 1 al 13 (quelle mancanti o rovinate valgono zero)."""
    per: dict[int, dict[str, int]] = {}
    for x in lista if isinstance(lista, list) else []:
        if not isinstance(x, dict):
            continue
        c = _intero(x.get("channel"), 1, CANALI)
        if c and c not in per:
            per[c] = {"channel": c, "networks": _intero(x.get("networks"), 0, 0xFFFF), "frames": _intero(x.get("frames"), 0, 0xFFFFFFFF)}
    return [per.get(c, {"channel": c, "networks": 0, "frames": 0}) for c in range(1, CANALI + 1)]


def stato(d: Any, simulato: bool = False) -> dict[str, Any]:
    """La risposta di ``wids.state``, controllata."""
    d = d if isinstance(d, dict) else {}
    reti = d.get("networks")
    allarmi = d.get("alarms")
    return {
        "active": d.get("active") is True,
        "channel": _intero(d.get("channel"), 0, CANALI),
        "frames": _intero(d.get("frames"), 0, 0xFFFFFFFF),
        "networks": [_rete(x) for x in reti[:40]] if isinstance(reti, list) else [],
        "channels": canali(d.get("channels")),
        "alarms": [allarme(x, simulato) for x in allarmi[-20:]] if isinstance(allarmi, list) else [],
    }


def ordina_reti(reti: list[dict[str, Any]]) -> list[dict[str, Any]]:
    """Le reti viste, le tue per prime e poi dalla più forte (a parità, nell'ordine in cui sono arrivate)."""
    ordine = sorted(range(len(reti)), key=lambda i: (0 if reti[i]["mine"] else 1, -reti[i]["rssi"] if reti[i]["rssi"] else 999, i))
    return [reti[i] for i in ordine]


def righe_reti(reti: list[dict[str, Any]], lingua: str = "it") -> list[list[str]]:
    """Le righe della tabella delle reti, nell'ordine di ``ordina_reti`` (vedi ``COLONNE_RETI``)."""
    en = lingua == "en"
    return [
        [
            ssid_visibile(r["ssid"]) if r["ssid"] or not en else "(hidden)", r["bssid"] or "—", canale(r["channel"]),
            protezione(r["auth"], lingua), segnale(r["rssi"]), ("yes" if en else "sì") if r["mine"] else "",
        ]  # fmt: skip
        for r in ordina_reti(reti)
    ]


def barre_canali(lista: list[dict[str, int]]) -> list[dict[str, Any]]:
    """Per il grafico: ogni canale con la sua parte (0…1) rispetto al canale con più trame."""
    massimo = max((c["frames"] for c in lista), default=0)
    return [{"canale": c["channel"], "reti": c["networks"], "trame": c["frames"], "frazione": c["frames"] / massimo if massimo else 0} for c in lista]


def barra_testo(frazione: float) -> str:
    n = int(frazione * _BARRA + 0.5)
    return "█" * n if n else ("▏" if frazione > 0 else "")


def righe_canali(lista: list[dict[str, int]], attuale: int = 0) -> list[list[str]]:
    """La tabella dei canali (vedi ``COLONNE_CANALI``); il canale che il Polpo sta ascoltando è segnato."""
    return [
        [str(b["canale"]) + (" ◀" if b["canale"] == attuale else ""), str(b["reti"]), str(b["trame"]), barra_testo(b["frazione"])]
        for b in barre_canali(lista)
    ]


def canale_consigliato(lista: list[dict[str, int]]) -> int | None:
    """Tra 1, 6 e 11 il più libero (meno reti, poi meno trame); None se non si è ancora sentito niente."""
    if not any(c["frames"] or c["networks"] for c in lista):
        return None
    per = {c["channel"]: c for c in lista}
    vuoto = {"networks": 0, "frames": 0}
    return min(CANALI_LIBERI, key=lambda c: (per.get(c, vuoto)["networks"], per.get(c, vuoto)["frames"], c))


def testo_canale_consigliato(c: int | None, lingua: str = "it") -> str:
    if lingua == "en":
        if c is None:
            return "Listen on all channels for a few seconds to find out which one is the least crowded."
        return f"For your network the least crowded channel is {c} (among 1, 6 and 11, the three that do not overlap)."
    if c is None:
        return "Ascolta qualche secondo su tutti i canali per sapere qual è il più libero."
    return f"Per la tua rete il canale più libero è il {c} (tra 1, 6 e 11, i tre che non si sovrappongono)."


# ---------------- «le mie reti» ----------------


def normalizza_mie_reti(voci: Any) -> dict[str, Any]:
    """Controlla e mette in ordine le «mie reti»: BSSID scritti tutti allo stesso modo, senza doppioni, reti con lo
    stesso nome unite, al più 8 reti e 4 BSSID per rete. Ciò che non va è tolto, con un avviso che lo spiega.

    Restituisce ``{"reti": [{"ssid", "bssids"}], "avvisi": [testi]}``; solleva ``MieRetiNonValide`` se ``voci`` non
    è nemmeno un elenco."""
    if not isinstance(voci, list):
        raise MieRetiNonValide('Le mie reti devono essere un elenco: [{"ssid": "…", "bssids": ["AA:BB:CC:DD:EE:FF"]}].')
    avvisi: list[str] = []
    ordine: list[str] = []
    bssid_di: dict[str, list[str]] = {}
    for i, v in enumerate(voci, 1):
        if not isinstance(v, dict):
            avvisi.append(f"Voce {i}: non è una rete, tolta.")
            continue
        ssid = v.get("ssid")
        err = errore_ssid(ssid)
        if err is not None:
            nome = f" ({nome_rete(ssid)})" if isinstance(ssid, str) and ssid else ""
            avvisi.append(f"Voce {i}{nome}: {err}, tolta.")
            continue
        nome = nome_rete(ssid)
        if ssid in bssid_di:
            avvisi.append(f"{nome} compare più volte: i suoi BSSID sono stati uniti.")
        else:
            ordine.append(ssid)
            bssid_di[ssid] = []
        grezzi = v.get("bssids")
        if not isinstance(grezzi, list):
            grezzi = []
        for b in grezzi:
            n = normalizza_bssid(b)
            if n is None:
                if isinstance(b, str):
                    avvisi.append(f"{nome}: «{leggibile(b, 40)}» non è il BSSID di un router (es. AA:BB:CC:DD:EE:FF), tolto.")
                else:
                    avvisi.append(f"{nome}: un BSSID non è un testo, tolto.")
            elif n not in bssid_di[ssid]:
                bssid_di[ssid].append(n)
    reti: list[dict[str, Any]] = []
    for ssid in ordine:
        nome = nome_rete(ssid)
        bs = bssid_di[ssid]
        if not bs:
            avvisi.append(f"{nome}: nessun BSSID valido, rete tolta (servono i BSSID dei tuoi router).")
            continue
        if len(bs) > MAX_BSSID:
            avvisi.append(f"{nome}: al massimo {MAX_BSSID} BSSID per rete, tolti gli altri ({len(bs) - MAX_BSSID}).")
            bs = bs[:MAX_BSSID]
        reti.append({"ssid": ssid, "bssids": bs})
    if len(reti) > MAX_RETI:
        avvisi.append(f"Al massimo {MAX_RETI} reti: tolte le ultime ({len(reti) - MAX_RETI}).")
        reti = reti[:MAX_RETI]
    if len(avvisi) > MAX_AVVISI:
        avvisi = avvisi[: MAX_AVVISI - 1] + [f"…e altri {len(avvisi) - MAX_AVVISI + 1} problemi."]
    return {"reti": reti, "avvisi": avvisi}


def _rifiuta_costante(nome: str) -> Any:
    raise ValueError(f"valore non ammesso in JSON: {nome}")


def _annidamento(testo: str) -> int:
    """Quanti elenchi e oggetti uno dentro l'altro, al massimo (fuori dai testi)."""
    massimo = livello = 0
    in_testo = escape = False
    for c in testo:
        if in_testo:
            if escape:
                escape = False
            elif c == "\\":
                escape = True
            elif c == '"':
                in_testo = False
        elif c == '"':
            in_testo = True
        elif c in "[{":
            livello += 1
            massimo = max(massimo, livello)
        elif c in "]}":
            livello -= 1
    return massimo


def leggi_mie_reti(dati: bytes | str) -> dict[str, Any]:
    """Il file ``mie_reti.json`` letto dal Polpo: ``{"reti", "avvisi"}`` come ``normalizza_mie_reti``.
    Un file vuoto è un elenco vuoto; un file rovinato solleva ``MieRetiNonValide``."""
    if isinstance(dati, (bytes, bytearray)):
        try:
            testo = bytes(dati).decode("utf-8")
        except UnicodeDecodeError as e:
            raise MieRetiNonValide("Il file delle mie reti non è un testo UTF-8.") from e
    else:
        testo = dati
    if testo.startswith("﻿"):
        testo = testo[1:]
    if testo.strip(_SPAZI) == "":
        return {"reti": [], "avvisi": []}
    try:
        if _annidamento(testo) > MAX_ANNIDAMENTO:
            raise ValueError("troppi livelli")
        voci = json.loads(testo, parse_constant=_rifiuta_costante)
    except (ValueError, RecursionError) as e:
        raise MieRetiNonValide("Il file delle mie reti non è un JSON valido.") from e
    return normalizza_mie_reti(voci)


def scrivi_mie_reti(reti: list[dict[str, Any]]) -> str:
    """Il testo del file ``mie_reti.json`` (le reti vanno prima messe in ordine con ``normalizza_mie_reti``): come lo
    scrive il Polpo, una rete per riga, facile da leggere e da correggere a mano."""
    if not reti:
        return "[]\n"
    righe = [
        '  {"ssid": ' + json.dumps(r["ssid"], ensure_ascii=False) + ', "bssids": [' + ", ".join(json.dumps(b) for b in r["bssids"]) + "]}"
        for r in reti
    ]
    return "[\n" + ",\n".join(righe) + "\n]\n"


def _copia(reti: list[dict[str, Any]]) -> list[dict[str, Any]]:
    return [{"ssid": r["ssid"], "bssids": list(r["bssids"])} for r in reti]


def aggiungi_rete(reti: list[dict[str, Any]], ssid: Any, bssid: Any) -> list[dict[str, Any]]:
    """Le reti con in più il router ``bssid`` della rete ``ssid`` (anche una rete nuova). Solleva
    ``MieRetiNonValide`` se il nome o il BSSID non vanno bene, o se si superano i limiti."""
    err = errore_ssid(ssid)
    if err is not None:
        raise MieRetiNonValide(err[0].upper() + err[1:] + ".")
    b = normalizza_bssid(bssid)
    if b is None:
        mostra = leggibile(bssid, 40) if isinstance(bssid, str) else "?"
        raise MieRetiNonValide(f"«{mostra}» non è il BSSID di un router (es. AA:BB:CC:DD:EE:FF).")
    out = _copia(reti)
    for r in out:
        if r["ssid"] == ssid:
            if b in r["bssids"]:
                return out
            if len(r["bssids"]) >= MAX_BSSID:
                raise MieRetiNonValide(f"{nome_rete(ssid)} ha già {MAX_BSSID} BSSID: è il massimo.")
            r["bssids"].append(b)
            return out
    if len(out) >= MAX_RETI:
        raise MieRetiNonValide(f"Ci sono già {MAX_RETI} reti: è il massimo.")
    out.append({"ssid": ssid, "bssids": [b]})
    return out


def togli_bssid(reti: list[dict[str, Any]], ssid: str, bssid: str) -> list[dict[str, Any]]:
    """Le reti senza quel router; una rete senza più router sparisce."""
    out = []
    for r in _copia(reti):
        if r["ssid"] == ssid:
            r["bssids"] = [b for b in r["bssids"] if b != bssid]
            if not r["bssids"]:
                continue
        out.append(r)
    return out


def togli_rete(reti: list[dict[str, Any]], ssid: str) -> list[dict[str, Any]]:
    return [r for r in _copia(reti) if r["ssid"] != ssid]


def testo_mie_reti(reti: list[dict[str, Any]]) -> str:
    """««Casa» (2 router), «Laboratorio» (1 router)» oppure «nessuna»."""
    if not reti:
        return "nessuna"
    return ", ".join(f"{nome_rete(r['ssid'])} ({_plurale(len(r['bssids']), 'router', 'router')})" for r in reti)


def argomenti_avvio(canale_scelto: Any, reti: list[dict[str, Any]] | None = None) -> dict[str, Any]:
    """Gli argomenti di ``wids.start``: il canale (0 = tutti, oppure 1–13) e, se le hai, le tue reti.
    ``reti`` None = il Polpo usa il suo file delle mie reti."""
    c = _intero(canale_scelto, 0, CANALI, -1)
    if c < 0:
        raise ArgomentoNonValido("Canale non valido: 0 per ascoltarli tutti, oppure da 1 a 13.")
    args: dict[str, Any] = {"channel": c}
    if reti is not None:
        args["mine"] = normalizza_mie_reti(reti)["reti"]
    return args


# ---------------- rapporto ----------------


def _csv(v: str) -> str:
    if v[:1] in ("=", "+", "-", "@", "\t", "\r"):
        v = "'" + v  # un foglio di calcolo non deve scambiare un nome di rete per una formula
    if any(c in v for c in ',"\r\n') or v != v.strip(" "):
        v = '"' + v.replace('"', '""') + '"'
    return v


def csv_allarmi(allarmi: list[dict[str, Any]]) -> str:
    """Gli allarmi in CSV (separati da virgole, UTF-8), una riga per allarme."""
    righe = [",".join(INTESTAZIONE_CSV)]
    for a in allarmi:
        righe.append(",".join([
            str(a["t_s"]), tempo(a["t_s"]), _csv(a["type"]), _csv(descrizione(a)), _csv(a["ssid"]), a["bssid"],
            str(a["channel"]), str(a["rssi"]) if a["rssi"] else "", str(a["count"]), "sì" if a.get("simulated") else "no",
        ]))  # fmt: skip
    return "\n".join(righe) + "\n"


def testo_rapporto(allarmi: list[dict[str, Any]], *, creato: str, firmware: str = "", mie_reti: list[dict[str, Any]] | None = None) -> str:
    """Il rapporto in testo semplice: riassunto, un paragrafo per allarme, che cosa fare, le tue reti, privacy."""
    righe = ["Sentinella Wi-Fi — rapporto degli allarmi", f"Creato il {creato}" + (f" · Polpo: firmware {leggibile(firmware, 40)}" if firmware else "")]
    if any(a.get("simulated") for a in allarmi):
        righe.append("ATTENZIONE: contiene allarmi SIMULATI (dal Polpo virtuale): non sono attacchi veri.")
    righe += ["", riassunto_allarmi(allarmi)]
    for i, a in enumerate(allarmi, 1):
        dettagli = [f"canale {canale(a['channel'])}", f"segnale {segnale(a['rssi'])}", conteggio(a), f"BSSID {a['bssid'] or '—'}"]
        if a.get("simulated"):
            dettagli.append("SIMULATO")
        righe += ["", f"{i}. [{tempo(a['t_s'])} dall'accensione] {descrizione(a)}", "   " + " · ".join(dettagli)]
    tipi = [t for t in TIPI if any(a["type"] == t for a in allarmi)]
    if tipi:
        righe += ["", "Che cosa fare"]
        righe += [f"- {nome_tipo(t)}: {consiglio(t)}" for t in tipi]
    if mie_reti is not None:
        righe += ["", f"Le mie reti: {testo_mie_reti(mie_reti)}."]
    righe += ["", NOTA_PRIVACY]
    return "\n".join(righe) + "\n"


def nome_file_rapporto(quando: str, estensione: str = "txt") -> str:
    """``quando`` come «20261130-0942»."""
    return f"sentinella-wifi-{quando}.{estensione}"
