"""Rete del Polpo: la parte pura (controlli prima dell'invio, tabelle, ping, porte, profili della Home, rapporto).

Dalla 0.8.0 il Polpo si collega come un telefono alle reti Wi-Fi salvate e offre alcuni strumenti di rete (comandi
``net.*`` e ``ui.profile``: vedi studio/docs/PROTOCOLLO_POLPO_LINK.md, «Rete e strumenti di rete»). Le regole le fa
rispettare il Polpo: la scoperta dei dispositivi e le porte comuni solo sulla tua rete privata, nel /24 in cui sta il
Polpo; ping e DNS verso qualsiasi indirizzo. Le password vanno al Polpo una volta sola e non tornano mai indietro: qui si
controllano prima dell'invio e non si conservano da nessuna parte (né nelle impostazioni, né nei registri, né nei
rapporti).

Copia JavaScript con gli stessi risultati: site/assets/js/studio/protocolli/rete.js (casi di prova:
site/tests/studio/casi/genera_rete.py). I testi sono in italiano; per Polpo Studio per PC le funzioni che compaiono
sullo schermo li danno anche in inglese (``lingua="en"``).
"""

from __future__ import annotations

import re
from typing import Any

from .wids import leggibile, normalizza_bssid

MAX_SSID_BYTE = 32
MIN_PASSWORD = 8  # caratteri (WPA2/WPA3); vuota = rete aperta
MAX_PASSWORD = 63
MAX_RETI = 8  # reti salvate sul Polpo
MAX_DISPOSITIVI = 64  # risposta di net.discover
MAX_SERVIZI = 16  # servizi tenuti per dispositivo
MAX_DNS = 4  # server DNS mostrati in net.info
MAX_INDIRIZZI = 16  # indirizzi tenuti dalla risposta di net.dns
MIN_PING, MAX_PING = 1, 10
PING_PREDEFINITO = 4
MAX_MS = 60_000  # un tempo di risposta oltre questo valore non è credibile
MAX_HOST = 253

PROFILI = ("tutto", "radio", "rete", "casa")
APP_SEMPRE = ("File", "Diagnostica", "Impostazioni", "Info")
# Le app di ogni profilo della Home (come le elenca il contratto); «tutto» le mostra tutte.
APP_PROFILO: dict[str, tuple[str, ...]] = {
    "tutto": (),
    "radio": ("Infrarossi", "Radio 433 MHz", "NFC", "GPIO e I2C", "Script"),
    "rete": ("Wi-Fi", "Bluetooth", "Rete", "BadUSB"),
    "casa": ("Infrarossi", "Radio 433 MHz", "Rete", "Script"),
}
_NOMI_PROFILO = {"tutto": ("Tutto", "Everything"), "radio": ("Radio", "Radio"), "rete": ("Rete", "Network"), "casa": ("Casa", "Home")}

# Le 20 porte comuni che il Polpo prova (solo un tentativo di collegamento TCP, nessun dato inviato): numero, nome,
# che cos'è, e per alcune un consiglio per i dispositivi tuoi.
_PORTE: tuple[tuple[int, str, tuple[str, str], tuple[str, str] | None], ...] = (
    (21, "FTP", ("trasferimento di file", "file transfer"),
     ("senza cifratura: le password passano in chiaro", "unencrypted: passwords travel in clear text")),
    (22, "SSH", ("accesso remoto cifrato (terminale)", "encrypted remote access (terminal)"), None),
    (23, "Telnet", ("accesso remoto", "remote access"),
     ("senza cifratura: se non lo usi, spegnilo nelle impostazioni del dispositivo",
      "unencrypted: if you do not use it, turn it off in the device settings")),
    (25, "SMTP", ("invio di posta", "mail sending"), None),
    (53, "DNS", ("risoluzione dei nomi (di solito il router)", "name resolution (usually the router)"), None),
    (80, "HTTP", ("pagina web senza cifratura (spesso il pannello del dispositivo)", "unencrypted web page (often the device panel)"), None),
    (110, "POP3", ("ricezione di posta", "mail retrieval"), None),
    (139, "NetBIOS", ("condivisione di file di Windows (vecchia)", "Windows file sharing (old)"), None),
    (143, "IMAP", ("posta", "mail"), None),
    (443, "HTTPS", ("pagina web cifrata", "encrypted web page"), None),
    (445, "SMB", ("condivisione di file (Windows, NAS)", "file sharing (Windows, NAS)"), None),
    (515, "LPD", ("stampa (protocollo vecchio)", "printing (old protocol)"), None),
    (548, "AFP", ("condivisione di file Apple", "Apple file sharing"), None),
    (554, "RTSP", ("video in diretta (telecamere)", "live video (cameras)"),
     ("controlla che la telecamera abbia una password tua, non quella di fabbrica",
      "check that the camera has your own password, not the factory one")),
    (631, "IPP", ("stampa via rete (IPP, AirPrint)", "network printing (IPP, AirPrint)"), None),
    (1883, "MQTT", ("domotica (sensori, Home Assistant)", "home automation (sensors, Home Assistant)"), None),
    (3389, "RDP", ("desktop remoto di Windows", "Windows remote desktop"),
     ("se non lo usi, spegnilo: è tra i servizi più presi di mira", "if you do not use it, turn it off: it is one of the most targeted services")),
    (8080, "HTTP-alt", ("pannello web su una porta alternativa", "web panel on an alternative port"), None),
    (8443, "HTTPS-alt", ("pannello web cifrato su una porta alternativa", "encrypted web panel on an alternative port"), None),
    (9100, "JetDirect", ("stampa diretta (stampanti di rete)", "direct printing (network printers)"), None),
)  # fmt: skip
PORTE_COMUNI = tuple(p[0] for p in _PORTE)
_PORTA = {p[0]: p for p in _PORTE}

# Nomi dei servizi: le etichette brevi che dà il firmware 0.8.0 («stampante», «web»…) e i tipi annunciati in mDNS
# (senza «_» e senza «._tcp.local»), se un dispositivo li riporta così.
_SERVIZI: dict[str, tuple[str, str]] = {
    "stampante": ("Stampante", "Printer"),
    "chromecast": ("Chromecast", "Chromecast"),
    "condivisione": ("Condivisione di file", "File sharing"),
    "spotify": ("Spotify Connect", "Spotify Connect"),
    "web": ("Pagina web", "Web page"),
    "upnp": ("UPnP", "UPnP"),
    "router": ("Router", "Router"),
    "multimediale": ("Lettore multimediale (UPnP)", "Media player (UPnP)"),
    "googlecast": ("Chromecast", "Chromecast"),
    "ipp": ("Stampa (IPP)", "Printing (IPP)"),
    "ipps": ("Stampa (IPP)", "Printing (IPP)"),
    "printer": ("Stampa (LPD)", "Printing (LPD)"),
    "pdl-datastream": ("Stampa diretta", "Direct printing"),
    "airplay": ("AirPlay", "AirPlay"),
    "raop": ("AirPlay (audio)", "AirPlay (audio)"),
    "smb": ("Condivisione di file (SMB)", "File sharing (SMB)"),
    "afpovertcp": ("Condivisione di file Apple", "Apple file sharing"),
    "nfs": ("Condivisione di file (NFS)", "File sharing (NFS)"),
    "http": ("Pagina web", "Web page"),
    "https": ("Pagina web cifrata", "Encrypted web page"),
    "ssh": ("Accesso remoto (SSH)", "Remote access (SSH)"),
    "sftp-ssh": ("File via SSH", "Files over SSH"),
    "workstation": ("Computer", "Computer"),
    "device-info": ("Informazioni del dispositivo", "Device information"),
    "hap": ("HomeKit", "HomeKit"),
    "homekit": ("HomeKit", "HomeKit"),
    "spotify-connect": ("Spotify Connect", "Spotify Connect"),
    "scanner": ("Scanner", "Scanner"),
    "uscan": ("Scanner", "Scanner"),
    "uscans": ("Scanner", "Scanner"),
    "mqtt": ("MQTT (domotica)", "MQTT (home automation)"),
    "home-assistant": ("Home Assistant", "Home Assistant"),
    "esphomelib": ("ESPHome", "ESPHome"),
    "arduino": ("Arduino", "Arduino"),
    "matter": ("Matter", "Matter"),
    "matterc": ("Matter", "Matter"),
    "companion-link": ("Dispositivo Apple", "Apple device"),
    "sleep-proxy": ("Apple (riposo)", "Apple (sleep proxy)"),
    "daap": ("Musica condivisa", "Shared music"),
    "rtsp": ("Video in diretta (RTSP)", "Live video (RTSP)"),
    "amzn-wplay": ("Amazon (Fire TV, Echo)", "Amazon (Fire TV, Echo)"),
    "sonos": ("Sonos", "Sonos"),
}
_STAMPA = {"stampante", "ipp", "ipps", "printer", "pdl-datastream"}
_SCHERMI = {"chromecast", "multimediale", "spotify", "googlecast", "airplay", "raop", "amzn-wplay", "sonos", "spotify-connect"}
_ARCHIVI = {"condivisione", "smb", "afpovertcp", "nfs"}

COLONNE_RETI_SALVATE = ("Rete", "Tua", "Stato")
COLONNE_INFO = ("Cosa", "Valore")
COLONNE_DISPOSITIVI = ("IP", "Nome", "Servizi", "MAC")
COLONNE_PORTE = ("Porta", "Servizio", "Che cos'è")
COLONNE_PING = ("N.", "Tempo")
LIVELLI = "▁▂▃▄▅▆▇█"  # il grafico di testo del ping, dal più veloce al più lento
PERSA = "×"

NOTA_PASSWORD = (
    "La password va al Polpo una volta sola e non torna mai indietro: Polpo Studio non la conserva. Sul Polpo resta "
    "nella sua memoria interna, non cifrata: chi ha il Polpo in mano può usare le reti salvate."
)
NOTA_RAPPORTO = (
    "Il rapporto non contiene password: quelle delle reti restano sul Polpo e non escono mai. La scoperta e le porte "
    "funzionano solo sulla tua rete privata, nel /24 del Polpo; per le porte il Polpo prova soltanto a collegarsi alle "
    "20 porte comuni, senza inviare dati."
)

_CONTROLLO = re.compile(r"[\x00-\x1f\x7f-\x9f]")
_SPAZI = " \t\r\n"
_IPV4 = re.compile(r"(0|[1-9][0-9]{0,2})\.(0|[1-9][0-9]{0,2})\.(0|[1-9][0-9]{0,2})\.(0|[1-9][0-9]{0,2})")
_ETICHETTA = re.compile(r"[A-Za-z0-9](?:[A-Za-z0-9-]{0,61}[A-Za-z0-9])?")
_NUMERI_E_PUNTI = re.compile(r"[0-9.]+")
_SOLO_CIFRE = re.compile(r"[0-9]+")
_ASCII = re.compile(r"[\x00-\x7f]*")


class ValoreNonValido(ValueError):
    """Un valore che il Polpo rifiuterebbe (o che non ha senso inviare): il messaggio spiega perché."""


# ---------------- piccoli strumenti ----------------


def _l(coppia: tuple[str, str], lingua: str) -> str:
    return coppia[1] if lingua == "en" else coppia[0]


def _intero(v: Any, minimo: int, massimo: int, predefinito: Any = 0) -> Any:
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


def _ha_surrogati(s: str) -> bool:
    return any(0xD800 <= ord(c) <= 0xDFFF for c in s)


def _minuscole(s: str) -> str:
    """Solo le lettere A-Z diventano minuscole (così Python e JavaScript danno lo stesso risultato)."""
    return re.sub(r"[A-Z]", lambda m: m.group(0).lower(), s)


def _plurale(n: int, uno: str, tanti: str) -> str:
    return f"{n} {uno if n == 1 else tanti}"


def _maiuscola(s: str) -> str:
    """La prima lettera maiuscola, se è una lettera a-z (così Python e JavaScript danno lo stesso risultato)."""
    return s[0].upper() + s[1:] if s[:1] and "a" <= s[0] <= "z" else s


def _frase(messaggio: str) -> str:
    """«il nome è vuoto» → «Il nome è vuoto.»"""
    return _maiuscola(messaggio) + "."


def _messaggio(msg: Any) -> str:
    """Il messaggio d'errore del Polpo, leggibile e senza il punto finale."""
    m = leggibile(_testo(msg).strip(_SPAZI), 200)
    while m.endswith("."):
        m = m[:-1]
    return m


def nome_rete(ssid: Any, lingua: str = "it") -> str:
    """«Casa», con le virgolette; «senza nome» se manca."""
    s = _testo(ssid)
    if not s:
        return "with no name" if lingua == "en" else "senza nome"
    return f"“{leggibile(s, 40)}”" if lingua == "en" else f"«{leggibile(s, 40)}»"


# ---------------- controlli prima dell'invio ----------------


def errore_ssid(ssid: Any, lingua: str = "it") -> str | None:
    """Perché il nome della rete non va bene (None se va bene)."""
    if not isinstance(ssid, str) or ssid == "":
        return _l(("manca il nome della rete", "the network name is missing"), lingua)
    if _ha_surrogati(ssid):
        return _l(("il nome contiene caratteri rovinati", "the name contains broken characters"), lingua)
    if _CONTROLLO.search(ssid):
        return _l(("il nome contiene caratteri di controllo (a capo, tabulazioni…)", "the name contains control characters (new lines, tabs…)"), lingua)
    if len(ssid.encode("utf-8")) > MAX_SSID_BYTE:
        return _l(
            (f"il nome è più lungo di {MAX_SSID_BYTE} byte (le lettere accentate contano per due)",
             f"the name is longer than {MAX_SSID_BYTE} bytes (accented letters count as two)"),
            lingua,
        )  # fmt: skip
    return None


def errore_password(password: Any, lingua: str = "it") -> str | None:
    """Perché la password non va bene (None se va bene; vuota = rete aperta). Il messaggio non la ripete mai."""
    if not isinstance(password, str):
        return _l(("la password dev'essere un testo", "the password must be text"), lingua)
    if password == "":
        return None
    if _ha_surrogati(password):
        return _l(("la password contiene caratteri rovinati", "the password contains broken characters"), lingua)
    if _CONTROLLO.search(password):
        return _l(("la password contiene caratteri di controllo (a capo, tabulazioni…)", "the password contains control characters (new lines, tabs…)"), lingua)
    n = len(password)
    if n < MIN_PASSWORD:
        return _l(
            (f"la password è più corta di {MIN_PASSWORD} caratteri (per una rete aperta lasciala vuota)",
             f"the password is shorter than {MIN_PASSWORD} characters (leave it empty for an open network)"),
            lingua,
        )  # fmt: skip
    if n > MAX_PASSWORD:
        return _l((f"la password è più lunga di {MAX_PASSWORD} caratteri", f"the password is longer than {MAX_PASSWORD} characters"), lingua)
    if len(password.encode("utf-8")) > MAX_PASSWORD:
        return _l(
            (f"la password è più lunga di {MAX_PASSWORD} byte (le lettere accentate contano per due)",
             f"the password is longer than {MAX_PASSWORD} bytes (accented letters count as two)"),
            lingua,
        )  # fmt: skip
    return None


def argomenti_salva(ssid: Any, password: Any, mine: Any, lingua: str = "it") -> dict[str, Any]:
    """Gli argomenti di ``net.save``. Solleva ``ValoreNonValido`` (senza mai citare la password). Chi li usa li invia e
    li dimentica: la password non va conservata."""
    err = errore_ssid(ssid, lingua) or errore_password(password, lingua)
    if err is not None:
        raise ValoreNonValido(_frase(err))
    return {"ssid": ssid, "password": password, "mine": mine is True}


def argomenti_rete(ssid: Any, lingua: str = "it") -> dict[str, Any]:
    """Gli argomenti di ``net.connect`` e ``net.forget``."""
    err = errore_ssid(ssid, lingua)
    if err is not None:
        raise ValoreNonValido(_frase(err))
    return {"ssid": ssid}


# ---------------- indirizzi e nomi ----------------


def normalizza_ipv4(testo: Any) -> str | None:
    """«192.168.1.1» (anche con spazi attorno) → «192.168.1.1»; None se non sono quattro numeri da 0 a 255 (senza zeri
    iniziali, che alcuni programmi leggono in ottale)."""
    if not isinstance(testo, str):
        return None
    s = testo.strip(_SPAZI)
    m = _IPV4.fullmatch(s)
    if m is None or any(int(g) > 255 for g in m.groups()):
        return None
    return s


def _ottetti(ip: str) -> list[int]:
    return [int(x) for x in ip.split(".")]


def ipv4_numero(ip: str) -> int:
    a, b, c, d = _ottetti(ip)
    return ((a * 256 + b) * 256 + c) * 256 + d


def ip_privato(ip: Any) -> bool:
    """Dentro 10.0.0.0/8, 172.16.0.0/12 o 192.168.0.0/16 (le reti private di casa e d'ufficio)."""
    n = normalizza_ipv4(ip)
    if n is None:
        return False
    a, b, _c, _d = _ottetti(n)
    return a == 10 or (a == 172 and 16 <= b <= 31) or (a == 192 and b == 168)


def stesso_24(a: Any, b: Any) -> bool:
    """I due indirizzi stanno nello stesso /24 (i primi tre numeri uguali)."""
    x, y = normalizza_ipv4(a), normalizza_ipv4(b)
    return x is not None and y is not None and _ottetti(x)[:3] == _ottetti(y)[:3]


def prefisso(maschera: Any) -> int | None:
    """«255.255.255.0» → 24; None se non è una maschera di rete (gli 1 tutti a sinistra)."""
    m = normalizza_ipv4(maschera)
    if m is None:
        return None
    inv = 0xFFFFFFFF - ipv4_numero(m)
    if inv & (inv + 1):
        return None
    return 32 - (inv + 1).bit_length() + 1


def sottorete(ip: Any, maschera: Any) -> str:
    """«192.168.1.0/24», oppure "" se l'indirizzo o la maschera non vanno."""
    i, p = normalizza_ipv4(ip), prefisso(maschera)
    if i is None or p is None:
        return ""
    rete = [x & y for x, y in zip(_ottetti(i), _ottetti(normalizza_ipv4(maschera) or ""), strict=True)]
    return ".".join(str(x) for x in rete) + f"/{p}"


def normalizza_host(testo: Any) -> str | None:
    """Un indirizzo IPv4 oppure un nome (lettere senza accenti, cifre e «-», separati da punti): il nome in minuscolo e
    senza il punto finale. None se non va."""
    if not isinstance(testo, str):
        return None
    s = testo.strip(_SPAZI)
    ip = normalizza_ipv4(s)
    if ip is not None:
        return ip
    if s.endswith("."):
        s = s[:-1]
    if not s or len(s) > MAX_HOST:
        return None
    parti = s.split(".")
    if not all(_ETICHETTA.fullmatch(p) for p in parti):
        return None
    if all(_SOLO_CIFRE.fullmatch(p) for p in parti):
        return None  # sembra un indirizzo IP scritto male
    return _minuscole(s)


def errore_host(testo: Any, lingua: str = "it") -> str | None:
    """Perché non è un indirizzo o un nome a cui fare ping (None se va bene)."""
    if normalizza_host(testo) is not None:
        return None
    s = _testo(testo).strip(_SPAZI)
    if not s:
        return _l(("scrivi un indirizzo IP o un nome (es. 192.168.1.1 o esempio.it)", "type an IP address or a name (e.g. 192.168.1.1 or example.org)"), lingua)
    if _NUMERI_E_PUNTI.fullmatch(s):
        return _l(
            ("indirizzo IP non valido: quattro numeri da 0 a 255 separati da punti (es. 192.168.1.1)",
             "invalid IP address: four numbers from 0 to 255 separated by dots (e.g. 192.168.1.1)"),
            lingua,
        )  # fmt: skip
    if not _ASCII.fullmatch(s):
        return _l(
            ("solo lettere senza accenti, cifre, «-» e «.» (per un nome con accenti usa la forma xn--…)",
             "only letters without accents, digits, “-” and “.” (for a name with accents use the xn--… form)"),
            lingua,
        )  # fmt: skip
    if len(s) > MAX_HOST + 1:
        return _l((f"nome troppo lungo (al massimo {MAX_HOST} caratteri)", f"name too long (at most {MAX_HOST} characters)"), lingua)
    return _l(
        ("nome non valido: lettere, cifre e «-», separati da punti (es. esempio.it)",
         "invalid name: letters, digits and “-”, separated by dots (e.g. example.org)"),
        lingua,
    )  # fmt: skip


def argomenti_ping(host: Any, quante: Any = PING_PREDEFINITO, lingua: str = "it") -> dict[str, Any]:
    """Gli argomenti di ``net.ping``."""
    h = normalizza_host(host)
    if h is None:
        raise ValoreNonValido(_frase(errore_host(host, lingua) or ""))
    n = _intero(quante, MIN_PING, MAX_PING, -1)
    if n < 0:
        raise ValoreNonValido(_l((f"Quante volte: da {MIN_PING} a {MAX_PING}.", f"How many times: from {MIN_PING} to {MAX_PING}."), lingua))
    return {"host": h, "count": n}


def argomenti_dns(nome: Any, lingua: str = "it") -> dict[str, Any]:
    """Gli argomenti di ``net.dns``: un nome, non un indirizzo."""
    if normalizza_ipv4(nome) is not None:
        raise ValoreNonValido(_l(("Per il DNS scrivi un nome (es. esempio.it), non un indirizzo IP.", "For DNS type a name (e.g. example.org), not an IP address."), lingua))
    h = normalizza_host(nome)
    if h is None:
        raise ValoreNonValido(_frase(errore_host(nome, lingua) or ""))
    return {"name": h}


def argomenti_porte(ip: Any, lingua: str = "it") -> dict[str, Any]:
    """Gli argomenti di ``net.ports``: l'indirizzo IP di un dispositivo (le regole le controlla il Polpo)."""
    n = normalizza_ipv4(ip)
    if n is None:
        raise ValoreNonValido(_l(("Scrivi l'indirizzo IP di un dispositivo (es. 192.168.1.20).", "Type the IP address of a device (e.g. 192.168.1.20)."), lingua))
    return {"ip": n}


# ---------------- reti salvate e informazioni ----------------


def reti_salvate(d: Any) -> list[dict[str, Any]]:
    """La risposta di ``net.saved``: ``[{ssid, mine}]``, al più 8, senza doppioni. Qualunque altro campo (una password,
    se mai arrivasse) è ignorato e non entra in Polpo Studio."""
    d = d if isinstance(d, dict) else {}
    lista = d.get("networks")
    out: list[dict[str, Any]] = []
    for x in lista if isinstance(lista, list) else []:
        if not isinstance(x, dict):
            continue
        ssid = x.get("ssid")
        if not isinstance(ssid, str) or ssid == "" or any(r["ssid"] == ssid for r in out):
            continue
        out.append({"ssid": ssid, "mine": x.get("mine") is True})
        if len(out) == MAX_RETI:
            break
    return out


def righe_reti_salvate(reti: list[dict[str, Any]], collegata: str = "", lingua: str = "it") -> list[list[str]]:
    """Le righe della tabella delle reti salvate (vedi ``COLONNE_RETI_SALVATE``)."""
    en = lingua == "en"
    return [
        [leggibile(r["ssid"], 40), ("yes" if en else "sì") if r["mine"] else "", ("connected" if en else "collegato") if collegata and r["ssid"] == collegata else ""]
        for r in reti
    ]


def info(d: Any, simulato: bool = False) -> dict[str, Any]:
    """La risposta di ``net.info`` (e di ``net.connect``), con i campi controllati."""
    d = d if isinstance(d, dict) else {}
    dns = d.get("dns")
    server: list[str] = []
    for x in dns if isinstance(dns, list) else []:
        n = normalizza_ipv4(x)
        if n is not None and n not in server:
            server.append(n)
    return {
        "connected": d.get("connected") is True,
        "ssid": _testo(d.get("ssid")),
        "bssid": normalizza_bssid(d.get("bssid")) or "",
        "channel": _intero(d.get("channel"), 0, 14),
        "rssi": _intero(d.get("rssi"), -127, 20),
        "ip": normalizza_ipv4(d.get("ip")) or "",
        "mask": normalizza_ipv4(d.get("mask")) or "",
        "gateway": normalizza_ipv4(d.get("gateway")) or "",
        "dns": server[:MAX_DNS],
        "mac": normalizza_bssid(d.get("mac")) or "",
        "mine": d.get("mine") is True,
        "simulated": bool(simulato) or d.get("simulated") is True,
    }


def qualita_segnale(rssi: int, lingua: str = "it") -> str:
    if not rssi:
        return ""
    for soglia, parola in ((-50, ("ottimo", "excellent")), (-60, ("buono", "good")), (-70, ("discreto", "fair")), (-80, ("debole", "weak"))):
        if rssi >= soglia:
            return _l(parola, lingua)
    return _l(("molto debole", "very weak"), lingua)


def segnale(rssi: int, lingua: str = "it") -> str:
    """«-48 dBm (ottimo)», oppure «—»."""
    return f"{rssi} dBm ({qualita_segnale(rssi, lingua)})" if rssi else "—"


def scoperta_possibile(i: dict[str, Any], lingua: str = "it") -> str | None:
    """None se il Polpo può cercare dispositivi e porte sulla rete a cui è collegato; altrimenti il perché (le stesse
    regole che applica il Polpo, che resta l'unico a decidere)."""
    if not i["connected"]:
        return _l(("il Polpo non è collegato a nessuna rete: collegalo a una rete salvata", "the Polpo is not connected to any network: connect it to a saved network"), lingua)
    if not i["mine"]:
        return _l(
            (f"la rete {nome_rete(i['ssid'])} non è salvata come tua: dispositivi e porte si cercano solo sulla tua rete",
             f"the network {nome_rete(i['ssid'], 'en')} is not saved as yours: devices and ports are only searched on your own network"),
            lingua,
        )  # fmt: skip
    if not i["ip"]:
        return _l(("il Polpo non ha ancora un indirizzo IP", "the Polpo has no IP address yet"), lingua)
    if not ip_privato(i["ip"]):
        return _l(
            (f"l'indirizzo del Polpo ({i['ip']}) non è privato: si cerca solo nelle reti private (10.x, 172.16–31.x, 192.168.x)",
             f"the Polpo's address ({i['ip']}) is not private: searching only works in private networks (10.x, 172.16–31.x, 192.168.x)"),
            lingua,
        )  # fmt: skip
    return None


def intervallo_scoperta(i: dict[str, Any]) -> str:
    """«192.168.1.1–254»: gli indirizzi che il Polpo prova (il /24 in cui sta); "" se non ha un indirizzo."""
    if not i["ip"]:
        return ""
    a, b, c, _d = _ottetti(i["ip"])
    return f"{a}.{b}.{c}.1–254"


def righe_info(i: dict[str, Any], lingua: str = "it") -> list[list[str]]:
    """Le righe del riquadro delle informazioni sulla rete (vedi ``COLONNE_INFO``)."""
    en = lingua == "en"
    si, no = ("yes", "no") if en else ("sì", "no")
    mac = [_l(("Indirizzo MAC del Polpo", "Polpo MAC address"), lingua), i["mac"] or "—"]
    if not i["connected"]:
        return [[_l(("Stato", "Status"), lingua), _l(("non collegato a nessuna rete", "not connected to any network"), lingua)], mac]
    p = prefisso(i["mask"])
    rete = sottorete(i["ip"], i["mask"])
    if rete:
        rete += " · " + (_l(("privata", "private"), lingua) if ip_privato(i["ip"]) else _l(("non privata", "not private"), lingua))
    return [
        [_l(("Stato", "Status"), lingua), _l(("collegato", "connected"), lingua)],
        [_l(("Rete", "Network"), lingua), nome_rete(i["ssid"], lingua)],
        [_l(("Tua", "Yours"), lingua), si if i["mine"] else no],
        [_l(("Router (BSSID)", "Router (BSSID)"), lingua), i["bssid"] or "—"],
        [_l(("Canale", "Channel"), lingua), str(i["channel"]) if i["channel"] else "—"],
        [_l(("Segnale", "Signal"), lingua), segnale(i["rssi"], lingua)],
        [_l(("Indirizzo del Polpo", "Polpo address"), lingua), i["ip"] or "—"],
        [_l(("Maschera di rete", "Subnet mask"), lingua), f"{i['mask']} (/{p})" if p is not None else (i["mask"] or "—")],
        [_l(("Sottorete", "Subnet"), lingua), rete or "—"],
        [_l(("Router (gateway)", "Router (gateway)"), lingua), i["gateway"] or "—"],
        ["DNS", ", ".join(i["dns"]) or "—"],
        mac,
    ]


# ---------------- dispositivi della tua rete ----------------


def _servizio_chiave(s: str) -> str:
    k = _minuscole(s.strip(_SPAZI))
    for fine in (".local.", ".local"):
        if k.endswith(fine):
            k = k[: -len(fine)]
    for fine in ("._tcp", "._udp"):
        if k.endswith(fine):
            k = k[: -len(fine)]
    return k[1:] if k.startswith("_") else k


def nome_servizio(s: Any, lingua: str = "it") -> str:
    """«_ipp._tcp.local» → «Stampa (IPP)»; «ssdp:Linux UPnP/1.0» → «UPnP: Linux UPnP/1.0»; gli altri come arrivano."""
    t = _testo(s).strip(_SPAZI)
    k = _servizio_chiave(t)
    if k in _SERVIZI:
        return _l(_SERVIZI[k], lingua)
    if k.startswith("ssdp:"):
        resto = t[5:].strip(_SPAZI)
        return "UPnP: " + leggibile(resto, 40) if resto else "UPnP"
    if "upnp" in k:
        return "UPnP: " + leggibile(t, 40)
    return leggibile(t, 40) or "?"


def _dispositivo(x: Any) -> dict[str, Any] | None:
    if not isinstance(x, dict):
        return None
    ip = normalizza_ipv4(x.get("ip"))
    if ip is None:
        return None
    servizi: list[str] = []
    lista = x.get("services")
    for s in lista if isinstance(lista, list) else []:
        if isinstance(s, str) and s.strip(_SPAZI) and s not in servizi:
            servizi.append(s)
    return {"ip": ip, "mac": normalizza_bssid(x.get("mac")) or "", "name": _testo(x.get("name")), "services": servizi[:MAX_SERVIZI]}


def dispositivi(d: Any) -> list[dict[str, Any]]:
    """La risposta di ``net.discover``: i dispositivi con un indirizzo valido, al più 64, uno per indirizzo, in ordine
    di indirizzo."""
    d = d if isinstance(d, dict) else {}
    lista = d.get("devices")
    out: list[dict[str, Any]] = []
    visti: set[str] = set()
    for x in lista if isinstance(lista, list) else []:
        v = _dispositivo(x)
        if v is None or v["ip"] in visti:
            continue
        visti.add(v["ip"])
        out.append(v)
        if len(out) == MAX_DISPOSITIVI:
            break
    return sorted(out, key=lambda v: ipv4_numero(v["ip"]))


def tipo_dispositivo(v: dict[str, Any], i: dict[str, Any] | None = None, lingua: str = "it") -> str:
    """Che cosa sembra: «router», «questo Polpo», «stampante», «TV o casse», «archivio di rete (NAS)», oppure ""."""
    if i is not None and i["ip"] and v["ip"] == i["ip"]:
        return _l(("questo Polpo", "this Polpo"), lingua)
    if i is not None and i["gateway"] and v["ip"] == i["gateway"]:
        return "router"
    chiavi = {_servizio_chiave(s) for s in v["services"]}
    if "router" in chiavi:
        return "router"
    if chiavi & _STAMPA:
        return _l(("stampante", "printer"), lingua)
    if chiavi & _SCHERMI:
        return _l(("TV o casse", "TV or speakers"), lingua)
    if chiavi & _ARCHIVI:
        return _l(("archivio di rete (NAS) o computer", "network storage (NAS) or computer"), lingua)
    return ""


def testo_servizi(v: dict[str, Any], lingua: str = "it") -> str:
    nomi: list[str] = []
    for s in v["services"]:
        n = nome_servizio(s, lingua)
        if n not in nomi:
            nomi.append(n)
    return ", ".join(nomi) or "—"


def righe_dispositivi(lista: list[dict[str, Any]], i: dict[str, Any] | None = None, lingua: str = "it") -> list[list[str]]:
    """Le righe della tabella dei dispositivi (vedi ``COLONNE_DISPOSITIVI``)."""
    righe = []
    for v in lista:
        nome = leggibile(v["name"], 40) or _l(("(senza nome)", "(no name)"), lingua)
        tipo = tipo_dispositivo(v, i, lingua)
        righe.append([v["ip"], f"{nome} · {tipo}" if tipo else nome, testo_servizi(v, lingua), v["mac"] or "—"])
    return righe


# ---------------- porte comuni ----------------


def porte(d: Any) -> list[dict[str, Any]]:
    """La risposta di ``net.ports``: ``[{port, service}]`` senza doppioni, in ordine di numero."""
    d = d if isinstance(d, dict) else {}
    lista = d.get("open")
    out: dict[int, dict[str, Any]] = {}
    for x in lista if isinstance(lista, list) else []:
        if not isinstance(x, dict):
            continue
        p = _intero(x.get("port"), 1, 65535)
        if p and p not in out:
            out[p] = {"port": p, "service": _testo(x.get("service"))}
    return [out[p] for p in sorted(out)][: len(PORTE_COMUNI)]


def servizio_porta(porta: int, servizio: str = "", lingua: str = "it") -> tuple[str, str]:
    """Il nome e la spiegazione di una porta; per una fuori dall'elenco, il nome che ha dato il Polpo."""
    if porta in _PORTA:
        _n, nome, cosa, attenzione = _PORTA[porta]
        testo = _l(cosa, lingua)
        if attenzione is not None:
            testo += _l((" — attenzione: ", " — careful: "), lingua) + _l(attenzione, lingua)
        return nome, testo
    return leggibile(servizio, 24) or "?", _l(("porta fuori dall'elenco delle 20 comuni", "port outside the list of 20 common ones"), lingua)


def righe_porte(aperte: list[dict[str, Any]], lingua: str = "it") -> list[list[str]]:
    """Le righe della tabella delle porte aperte (vedi ``COLONNE_PORTE``)."""
    return [[str(p["port"]), *servizio_porta(p["port"], p["service"], lingua)] for p in aperte]


def elenco_porte(aperte: list[dict[str, Any]]) -> str:
    """«80 (HTTP), 631 (IPP)»."""
    return ", ".join(f"{p['port']} ({servizio_porta(p['port'], p['service'])[0]})" for p in aperte)


def testo_porte(ip: str, aperte: list[dict[str, Any]], lingua: str = "it") -> str:
    n, tot = len(aperte), len(PORTE_COMUNI)
    if lingua == "en":
        if not n:
            return f"On {ip} none of the {tot} common ports is open."
        return f"On {ip} {n} of the {tot} common ports {'is' if n == 1 else 'are'} open: {elenco_porte(aperte)}."
    if not n:
        return f"Su {ip} nessuna delle {tot} porte comuni è aperta."
    return f"Su {ip} {'è aperta' if n == 1 else 'sono aperte'} {n} delle {tot} porte comuni: {elenco_porte(aperte)}."


# ---------------- ping ----------------


def _ms(v: Any) -> int | None:
    if isinstance(v, bool) or not isinstance(v, (int, float)) or v != v or v < 0 or v > MAX_MS:
        return None
    return int(v) if isinstance(v, int) else int((v + 0.5) // 1)


def ping(d: Any, host: str = "", simulato: bool = False) -> dict[str, Any]:
    """La risposta di ``net.ping``: l'indirizzo e le risposte (``ms`` None se persa), al più 10. Le statistiche si
    ricalcolano con ``statistiche_ping``."""
    d = d if isinstance(d, dict) else {}
    lista = d.get("replies")
    risposte: list[dict[str, Any]] = []
    for k, x in enumerate(lista if isinstance(lista, list) else []):
        if len(risposte) == MAX_PING:
            break
        x = x if isinstance(x, dict) else {}
        risposte.append({"seq": _intero(x.get("seq"), 0, 0xFFFF, k + 1), "ms": _ms(x.get("ms"))})
    return {"host": _testo(host), "ip": normalizza_ipv4(d.get("ip")) or "", "replies": risposte, "simulated": bool(simulato) or d.get("simulated") is True}


def statistiche_ping(risposte: list[dict[str, Any]]) -> dict[str, Any]:
    """Inviati, ricevuti, persi (anche in percentuale), minimo, medio (in decimi di ms) e massimo."""
    tempi = [r["ms"] for r in risposte if r["ms"] is not None]
    inviati, ricevuti = len(risposte), len(tempi)
    persi = inviati - ricevuti
    return {
        "inviati": inviati,
        "ricevuti": ricevuti,
        "persi": persi,
        "percento_persi": (200 * persi + inviati) // (2 * inviati) if inviati else 0,
        "min": min(tempi) if tempi else None,
        "medio_decimi": (20 * sum(tempi) + ricevuti) // (2 * ricevuti) if tempi else None,
        "max": max(tempi) if tempi else None,
    }


def _decimi(t: int, lingua: str) -> str:
    return f"{t // 10}{'.' if lingua == 'en' else ','}{t % 10}"


def _destinazione(p: dict[str, Any]) -> str:
    h, ip = p["host"], p["ip"]
    if h and ip and h != ip:
        return f"{leggibile(h, 60)} ({ip})"
    return leggibile(h, 60) or ip or "?"


def testo_ping(p: dict[str, Any], lingua: str = "it") -> str:
    """«3 risposte su 4 da esempio.it (203.0.113.10) · perse 1 (25%) · minimo 21 ms · medio 23,7 ms · massimo 26 ms»."""
    s = statistiche_ping(p["replies"])
    dove = _destinazione(p)
    en = lingua == "en"
    if not s["inviati"]:
        return "No results." if en else "Nessun risultato."
    if not s["ricevuti"]:
        if en:
            return f"No reply from {dove} in {_plurale(s['inviati'], 'attempt', 'attempts')} (all lost)."
        return f"Nessuna risposta da {dove} su {_plurale(s['inviati'], 'tentativo', 'tentativi')} (tutte perse)."
    if en:
        parti = [
            f"{_plurale(s['ricevuti'], 'reply', 'replies')} out of {s['inviati']} from {dove}", f"lost {s['persi']} ({s['percento_persi']}%)",
            f"minimum {s['min']} ms", f"average {_decimi(s['medio_decimi'], lingua)} ms", f"maximum {s['max']} ms",
        ]  # fmt: skip
    else:
        parti = [
            f"{_plurale(s['ricevuti'], 'risposta', 'risposte')} su {s['inviati']} da {dove}", f"perse {s['persi']} ({s['percento_persi']}%)",
            f"minimo {s['min']} ms", f"medio {_decimi(s['medio_decimi'], lingua)} ms", f"massimo {s['max']} ms",
        ]  # fmt: skip
    return " · ".join(parti)


def righe_ping(risposte: list[dict[str, Any]], lingua: str = "it") -> list[list[str]]:
    """Le righe della tabella del ping (vedi ``COLONNE_PING``)."""
    persa = "lost" if lingua == "en" else "persa"
    return [[str(r["seq"]), f"{r['ms']} ms" if r["ms"] is not None else persa] for r in risposte]


def grafico_ping(risposte: list[dict[str, Any]]) -> str:
    """Il ping in una riga di testo: una barretta per risposta, dalla più veloce (▁) alla più lenta (█), «×» per una
    persa; se sono tutte uguali, barrette a metà. Es. «▂▃×▁█»."""
    tempi = [r["ms"] for r in risposte if r["ms"] is not None]
    mn, mx = (min(tempi), max(tempi)) if tempi else (0, 0)
    out = []
    for r in risposte:
        if r["ms"] is None:
            out.append(PERSA)
        elif mx == mn:
            out.append(LIVELLI[3])
        else:
            out.append(LIVELLI[(14 * (r["ms"] - mn) + mx - mn) // (2 * (mx - mn))])
    return "".join(out)


def punti_ping(risposte: list[dict[str, Any]]) -> list[dict[str, Any]]:
    """Per il grafico a linee: ogni risposta con la sua altezza (0…1 rispetto alla più lenta; None se persa)."""
    tempi = [r["ms"] for r in risposte if r["ms"] is not None]
    mx = max(tempi) if tempi else 0
    return [{"seq": r["seq"], "ms": r["ms"], "frazione": None if r["ms"] is None else (r["ms"] / mx if mx else 0)} for r in risposte]


# ---------------- DNS ----------------


def indirizzi_dns(d: Any) -> list[str]:
    """La risposta di ``net.dns``: gli indirizzi IPv4 validi, senza doppioni."""
    d = d if isinstance(d, dict) else {}
    lista = d.get("addresses")
    out: list[str] = []
    for x in lista if isinstance(lista, list) else []:
        n = normalizza_ipv4(x)
        if n is not None and n not in out:
            out.append(n)
    return out[:MAX_INDIRIZZI]


def testo_dns(nome: str, indirizzi: list[str], lingua: str = "it") -> str:
    n = leggibile(nome, 60)
    if lingua == "en":
        return f"{n} → {', '.join(indirizzi)}" if indirizzi else f"{n}: no address found."
    return f"{n} → {', '.join(indirizzi)}" if indirizzi else f"{n}: nessun indirizzo trovato."


# ---------------- errori spiegati ----------------


_NON_TUA = ("come tua", "non è tua", "non tua", "come mia", "non è mia", "non mia", "propria", "not mine", "not yours", "mine")


def motivo_rifiuto(msg: Any) -> str:
    """Di che tipo è il rifiuto (``denied``) del Polpo, dal suo messaggio: ``non_collegato``, ``non_tua``,
    ``non_privata``, ``fuori_rete`` o ``altro``."""
    m = _minuscole(_testo(msg))
    if "non collegat" in m or "non è collegat" in m or "not connected" in m:
        return "non_collegato"
    if any(k in m for k in _NON_TUA):
        return "non_tua"
    if "privat" in m or "pubblic" in m or "public" in m:
        return "non_privata"
    if "/24" in m or "sottorete" in m or "subnet" in m or "fuori" in m:
        return "fuori_rete"
    return "altro"


_CONSIGLIO_RIFIUTO = {
    "non_collegato": ("Collega prima il Polpo a una rete salvata.", "First connect the Polpo to a saved network."),
    "non_tua": (
        "Dispositivi e porte si cercano solo sulla tua rete: se questa rete è tua, dimenticala e salvala di nuovo con «È una rete mia».",
        "Devices and ports are only searched on your own network: if this network is yours, forget it and save it again with “It's my network”.",
    ),
    "non_privata": (
        "Funziona solo dentro una rete privata (10.x, 172.16–31.x, 192.168.x): niente indirizzi pubblici.",
        "It only works inside a private network (10.x, 172.16–31.x, 192.168.x): no public addresses.",
    ),
    "fuori_rete": (
        "Si possono controllare solo i dispositivi del /24 in cui sta il Polpo (per esempio da 192.168.1.1 a 192.168.1.254).",
        "Only devices in the Polpo's /24 can be checked (for example from 192.168.1.1 to 192.168.1.254).",
    ),
    "altro": (
        "Regole: solo sulla tua rete, privata, nel /24 in cui sta il Polpo.",
        "Rules: only on your own private network, within the Polpo's /24.",
    ),
}


def spiega_errore(cmd: str, codice: str, msg: Any = "", lingua: str = "it") -> str:
    """Un errore del Polpo a un comando ``net.*`` o ``ui.profile``, spiegato (il messaggio del Polpo resta citato)."""
    m = _messaggio(msg)
    en = lingua == "en"
    if codice == "unknown_cmd":
        return _l(
            ("Questo Polpo non ha gli strumenti di rete: aggiorna il firmware alla 0.8.0 o più recente.",
             "This Polpo has no network tools: update the firmware to 0.8.0 or later."),
            lingua,
        )  # fmt: skip
    if codice == "denied":
        if cmd == "net.save":
            return _l(("Rifiutato sullo schermo del Polpo: la rete non è stata salvata.", "Refused on the Polpo screen: the network was not saved."), lingua)
        if cmd in ("net.discover", "net.ports"):
            testa = (f"The Polpo will not do it: {m}." if m else "The Polpo will not do it.") if en else (f"Il Polpo non lo fa: {m}." if m else "Il Polpo non lo fa.")
            return testa + " " + _l(_CONSIGLIO_RIFIUTO[motivo_rifiuto(msg)], lingua)
        return (f"Refused on the Polpo: {m}." if m else "Refused on the Polpo.") if en else (f"Rifiutato sul Polpo: {m}." if m else "Rifiutato sul Polpo.")
    if codice == "busy":
        testa = (f"The Polpo is busy: {m}." if m else "The Polpo is busy.") if en else (f"Il Polpo è occupato: {m}." if m else "Il Polpo è occupato.")
        if cmd == "net.connect" or "sentinella" in _minuscole(m) or "sentinel" in _minuscole(m):
            return testa + " " + _l(
                ("La Sentinella Wi-Fi e il collegamento a una rete non vanno insieme: spegni la Sentinella (modulo Sentinella Wi-Fi) e riprova.",
                 "The Wi-Fi Sentinel and a network connection do not go together: turn the Sentinel off (Wi-Fi Sentinel module) and try again."),
                lingua,
            )  # fmt: skip
        return testa + " " + _l(("Riprova tra poco.", "Try again shortly."), lingua)
    if codice == "io_error":
        if cmd == "net.connect":
            testa = (f"Connection failed: {m}." if m else "Connection failed.") if en else (f"Collegamento non riuscito: {m}." if m else "Collegamento non riuscito.")
            basso = _minuscole(m)
            if "password" in basso:
                return testa + " " + _l(("Controlla la password: dimentica la rete e salvala di nuovo.", "Check the password: forget the network and save it again."), lingua)
            if "assente" in basso or "trovat" in basso or "not found" in basso or "absent" in basso:
                return testa + " " + _l(("La rete non si sente: avvicina il Polpo al router.", "The network cannot be heard: move the Polpo closer to the router."), lingua)
            return testa
        if not m:
            return _l(("Errore del Polpo.", "Polpo error."), lingua)
        return _maiuscola(m) + "."
    if codice == "too_large" and cmd == "net.save":
        return _l((f"Sul Polpo ci sono già {MAX_RETI} reti salvate: dimenticane una.", f"There are already {MAX_RETI} networks saved on the Polpo: forget one."), lingua)
    if codice == "bad_args":
        return (f"Value not accepted by the Polpo: {m}." if m else "Value not accepted by the Polpo.") if en else (f"Valore non accettato dal Polpo: {m}." if m else "Valore non accettato dal Polpo.")
    if codice == "timeout":
        return _l(("Il Polpo non ha risposto in tempo.", "The Polpo did not answer in time."), lingua)
    if not m:
        return _l((f"Errore del Polpo ({leggibile(_testo(codice), 24)}).", f"Polpo error ({leggibile(_testo(codice), 24)})."), lingua)
    return _maiuscola(m) + "."


# ---------------- profili della Home ----------------


def profilo(d: Any) -> dict[str, Any]:
    """La risposta di ``ui.profile``: il profilo in uso e quelli che il Polpo conosce."""
    d = d if isinstance(d, dict) else {}
    lista = d.get("profiles")
    noti: list[str] = []
    for x in lista if isinstance(lista, list) else []:
        if isinstance(x, str) and x and x not in noti:
            noti.append(x)
    return {"profile": _testo(d.get("profile")), "profiles": noti[:16] or list(PROFILI)}


def _profilo_noto(p: Any) -> bool:
    return isinstance(p, str) and p in APP_PROFILO


def nome_profilo(p: Any, lingua: str = "it") -> str:
    if _profilo_noto(p):
        return _l(_NOMI_PROFILO[p], lingua)
    return leggibile(_testo(p), 24) or "?"


def app_profilo(p: Any) -> list[str]:
    """Le app che la Home mostra con questo profilo (vuoto per «tutto», che le mostra tutte), più quelle che ci sono
    sempre."""
    if not _profilo_noto(p):
        return []
    return [*APP_PROFILO[p], *APP_SEMPRE] if APP_PROFILO[p] else []


def testo_profilo(p: Any, lingua: str = "it") -> str:
    """«Radio: Infrarossi, Radio 433 MHz, NFC, GPIO e I2C, Script; sempre File, Diagnostica, Impostazioni e Info.»"""
    en = lingua == "en"
    if not _profilo_noto(p):
        if en:
            return f"Profile “{nome_profilo(p, lingua)}”: this version of Polpo Studio does not know it."
        return f"Profilo «{nome_profilo(p)}»: questa versione di Polpo Studio non lo conosce."
    if not APP_PROFILO[p]:
        return f"{nome_profilo(p, lingua)}: " + ("all the apps." if en else "tutte le app.")
    sempre = ", ".join(APP_SEMPRE[:-1]) + (" and " if en else " e ") + APP_SEMPRE[-1]
    return f"{nome_profilo(p, lingua)}: {', '.join(APP_PROFILO[p])}; " + (f"always {sempre}." if en else f"sempre {sempre}.")


def argomenti_profilo(p: Any, lingua: str = "it") -> dict[str, Any]:
    if not _profilo_noto(p):
        raise ValoreNonValido(_l(("Profilo sconosciuto: tutto, radio, rete o casa.", "Unknown profile: tutto, radio, rete or casa."), lingua))
    return {"profile": p}


# ---------------- rapporto ----------------


def testo_rapporto(
    i: dict[str, Any] | None,
    lista: list[dict[str, Any]],
    *,
    creato: str,
    firmware: str = "",
    porte_aperte: dict[str, list[dict[str, Any]]] | None = None,
    risultato_ping: dict[str, Any] | None = None,
    simulato: bool = False,
) -> str:
    """Il rapporto in testo semplice: la rete (senza password), i dispositivi trovati, le porte controllate, il ping."""
    porte_aperte = porte_aperte or {}
    righe = ["Rete — rapporto della mia rete", f"Creato il {creato}" + (f" · Polpo: firmware {leggibile(firmware, 40)}" if firmware else "")]
    if simulato or (i is not None and i["simulated"]) or (risultato_ping is not None and risultato_ping["simulated"]):
        righe.append("ATTENZIONE: dati SIMULATI (dal Polpo virtuale): non sono una rete vera.")
    righe.append("")
    if i is None or not i["connected"]:
        righe.append("Rete: il Polpo non era collegato a nessuna rete.")
    else:
        parti = [f"Rete: {nome_rete(i['ssid'])}" + (" (tua)" if i["mine"] else " (non tua)")]
        rete = sottorete(i["ip"], i["mask"])
        if rete:
            parti.append(f"sottorete {rete}")
        if i["gateway"]:
            parti.append(f"router {i['gateway']}")
        if i["ip"]:
            parti.append(f"Polpo {i['ip']}")
        righe.append(" · ".join(parti))
        dettagli = [f"Segnale {segnale(i['rssi'])}"]
        if i["channel"]:
            dettagli.append(f"canale {i['channel']}")
        if i["dns"]:
            dettagli.append(f"DNS {', '.join(i['dns'])}")
        righe.append(" · ".join(dettagli))
    righe += ["", f"Dispositivi trovati: {len(lista)}" if lista else "Dispositivi: nessuno trovato (o ricerca non eseguita)."]
    for k, v in enumerate(lista, 1):
        nome = leggibile(v["name"], 40) or "(senza nome)"
        tipo = tipo_dispositivo(v, i)
        righe += ["", f"{k}. {v['ip']} · {nome}" + (f" ({tipo})" if tipo else ""), f"   Servizi: {testo_servizi(v)} · MAC {v['mac'] or '—'}"]
        if v["ip"] in porte_aperte:
            aperte = porte_aperte[v["ip"]]
            righe.append(f"   Porte aperte: {elenco_porte(aperte)}" if aperte else "   Porte aperte: nessuna delle 20 comuni")
    altre = [ip for ip in porte_aperte if all(v["ip"] != ip for v in lista)]
    for ip in sorted(altre, key=lambda x: ipv4_numero(normalizza_ipv4(x) or "0.0.0.0")):
        righe += ["", testo_porte(ip, porte_aperte[ip])]
    if risultato_ping is not None:
        righe += ["", f"Ping: {testo_ping(risultato_ping)}"]
        if risultato_ping["replies"]:
            righe.append(f"   {grafico_ping(risultato_ping['replies'])}  (una barretta per risposta, dalla più veloce ▁ alla più lenta █; {PERSA} = persa)")
    righe += ["", NOTA_RAPPORTO]
    return "\n".join(righe) + "\n"


def nome_file_rapporto(quando: str, estensione: str = "txt") -> str:
    """``quando`` come «20261130-0942»."""
    return f"rete-{quando}.{estensione}"
