"""Il rapporto della «Prova sul vero» del Polpo (firmware: src/apps/prova_app.cpp, polpo_core/src/polpo/prova/).

Il Polpo salva sulla microSD /polpo/logs/prova-NNNN.json; qui lo si legge, lo si mostra e se ne fa il testo per una
segnalazione su GitHub. Parte pura, con la stessa copia in JavaScript (site/assets/js/studio/protocolli/prova.js):
le due danno lo stesso testo per i casi di polpo/test/golden/prova_*.
"""

from __future__ import annotations

import json
from typing import Any

# I passi nello stesso ordine del firmware (polpo_core/src/polpo/prova/rapporto.cpp).
PASSI: dict[str, str] = {
    "schermo": "Schermo",
    "tastiera": "Tastiera",
    "suono": "Suono",
    "batteria": "Batteria",
    "microsd": "microSD",
    "memoria": "Memoria",
    "wifi": "Wi-Fi",
    "bluetooth": "Bluetooth",
    "infrarossi": "Infrarossi",
    "grove": "Porta Grove",
    "durata": "Prova di durata",
}

ESITI: dict[str, str] = {"va": "va", "non_va": "NON VA", "saltato": "saltato", "da_fare": "non fatto"}

# Come mostrare le chiavi dei dati misurati (le altre: «_» diventa uno spazio).
ETICHETTE: dict[str, str] = {
    "livello": "livello (%)",
    "totale_mb": "totale (MB)",
    "scrittura_ms": "scrittura (ms)",
    "lettura_ms": "lettura (ms)",
    "scrittura_kbs": "scrittura (KB/s)",
    "lettura_kbs": "lettura (KB/s)",
    "libera_kb": "libera (KB)",
    "blocco_max_kb": "blocco più grande (KB)",
    "pausa_max_ms": "pausa massima (ms)",
    "memoria_min_kb": "memoria minima (KB)",
    "memoria_persa_kb": "memoria persa (KB)",
}

VERSIONE_MASSIMA = 1
NOME_FILE = "prova-"  # i rapporti sono /polpo/logs/prova-NNNN.json


class RapportoNonValido(ValueError):
    """Il file non è un rapporto della prova sul vero (o è di una versione più nuova)."""


def leggi_rapporto(dati: bytes | str) -> dict[str, Any]:
    """Il rapporto come dizionario, controllato: tipo, versione, passi con id ed esito."""
    try:
        r = json.loads(dati)
    except (ValueError, UnicodeDecodeError) as e:
        raise RapportoNonValido("Il file non è un JSON valido.") from e
    if not isinstance(r, dict) or r.get("tipo") != "polpo-prova":
        raise RapportoNonValido("Il file non è un rapporto della prova sul vero.")
    versione = r.get("versione")
    if not isinstance(versione, int) or isinstance(versione, bool) or versione < 1:
        raise RapportoNonValido("Versione del rapporto mancante.")
    if versione > VERSIONE_MASSIMA:
        raise RapportoNonValido("Il rapporto è di una versione più nuova: aggiorna Polpo Studio.")
    passi = r.get("passi")
    if not isinstance(passi, list) or not all(isinstance(p, dict) and isinstance(p.get("id"), str) and isinstance(p.get("esito"), str) for p in passi):
        raise RapportoNonValido("I passi del rapporto sono rovinati.")
    return r


def _valore(v: Any) -> str:
    if isinstance(v, bool):
        return "sì" if v else "no"
    if isinstance(v, list):
        return ", ".join(_valore(x) for x in v) or "nessuno"
    if v is None:
        return "—"
    return str(v)


def testo_dati(dati: Any) -> str:
    """I numeri misurati in un passo: «chiave = valore» separati da virgole, nell'ordine del file."""
    if not isinstance(dati, dict) or not dati:
        return ""
    return ", ".join(f"{ETICHETTE.get(k, k.replace('_', ' '))} = {_valore(v)}" for k, v in dati.items())


def riassunto(r: dict[str, Any]) -> str:
    conta = {"va": 0, "non_va": 0, "saltato": 0, "da_fare": 0}
    for p in r["passi"]:
        conta[p["esito"] if p["esito"] in conta else "da_fare"] += 1
    return f"{conta['va']} va · {conta['non_va']} non va · {conta['saltato']} saltati · {conta['da_fare']} non fatti"


def righe(r: dict[str, Any]) -> list[list[str]]:
    """Le righe della tabella: [passo, esito, dati misurati, nota]."""
    return [
        [PASSI.get(p["id"], p["id"]), ESITI.get(p["esito"], p["esito"]), testo_dati(p.get("dati")), str(p.get("nota", ""))]
        for p in r["passi"]
    ]


def _cella(t: str) -> str:
    return t.replace("\\", "\\\\").replace("|", "\\|").replace("\n", " ")


def testo_segnalazione(r: dict[str, Any]) -> str:
    """Il testo in Markdown da incollare in una segnalazione su GitHub (modulo «Prova sul vero»)."""
    righe_md = [
        "### Prova sul vero",
        "",
        f"- Scheda: {_valore(r.get('scheda'))}",
        f"- Firmware: {_valore(r.get('firmware'))} ({_valore(r.get('commit'))})",
        f"- Avvio numero: {_valore(r.get('avvio'))}, durata della prova: {_valore(r.get('durata_s'))} s",
        f"- Esito: {riassunto(r)}",
        "",
        "| Passo | Esito | Dati | Nota |",
        "|---|---|---|---|",
    ]
    righe_md += ["| " + " | ".join(_cella(c) for c in riga) + " |" for riga in righe(r)]
    righe_md += [
        "",
        "<details><summary>Rapporto completo (JSON)</summary>",
        "",
        "```json",
        json.dumps(r, ensure_ascii=False, indent=2),
        "```",
        "",
        "</details>",
        "",
    ]
    return "\n".join(righe_md)


def ultimo_rapporto(nomi: list[str]) -> str | None:
    """Tra i nomi dei file di /polpo/logs, il rapporto più recente (numero di avvio più alto)."""
    scelti = [n for n in nomi if n.startswith(NOME_FILE) and n.endswith(".json") and n[len(NOME_FILE):-5].isdigit()]
    return max(scelti, key=lambda n: int(n[len(NOME_FILE):-5])) if scelti else None
