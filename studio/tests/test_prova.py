"""Rapporto della «Prova sul vero»: lettura, tabella e testo per la segnalazione (casi condivisi con il firmware e
con la copia JavaScript: polpo/test/golden/prova_rapporto.json e prova_segnalazione.md).

Per rigenerare il testo atteso dopo una modifica voluta:  POLPO_AGGIORNA=1 pytest tests/test_prova.py
"""

from __future__ import annotations

import json
import os
from pathlib import Path

import pytest

from polpo_studio.protocols import prova

GOLDEN = Path(__file__).resolve().parents[2] / "polpo" / "test" / "golden"


def _esempio() -> dict:
    return prova.leggi_rapporto((GOLDEN / "prova_rapporto.json").read_bytes())


def test_legge_il_rapporto_del_firmware() -> None:
    r = _esempio()
    assert r["scheda"] == "Cardputer Adv"
    assert [p["id"] for p in r["passi"]] == list(prova.PASSI)
    assert prova.riassunto(r) == "8 va · 1 non va · 1 saltati · 1 non fatti"


def test_righe() -> None:
    righe = prova.righe(_esempio())
    assert righe[1] == ["Tastiera", "NON VA", "tasti diversi = 55", "il tasto | non risponde"]
    assert righe[3] == ["Batteria", "va", "livello (%) = 82, in carica = no", ""]
    assert righe[9] == ["Porta Grove", "va", "indirizzi = 0x28", ""]
    assert righe[10] == ["Prova di durata", "non fatto", "", ""]


def test_testo_segnalazione_come_atteso() -> None:
    testo = prova.testo_segnalazione(_esempio())
    file = GOLDEN / "prova_segnalazione.md"
    if os.environ.get("POLPO_AGGIORNA"):
        file.write_text(testo, encoding="utf-8")
    assert testo == file.read_text(encoding="utf-8")
    assert "il tasto \\| non risponde" in testo  # il | nelle celle non rompe la tabella


@pytest.mark.parametrize(
    "dati, motivo",
    [
        (b"non json", "JSON"),
        (b"[]", "non è un rapporto"),
        (json.dumps({"tipo": "altro"}).encode(), "non è un rapporto"),
        (json.dumps({"tipo": "polpo-prova"}).encode(), "Versione"),
        (json.dumps({"tipo": "polpo-prova", "versione": True, "passi": []}).encode(), "Versione"),
        (json.dumps({"tipo": "polpo-prova", "versione": 9, "passi": []}).encode(), "più nuova"),
        (json.dumps({"tipo": "polpo-prova", "versione": 1, "passi": [{"id": 3}]}).encode(), "rovinati"),
    ],
)
def test_rapporti_non_validi(dati: bytes, motivo: str) -> None:
    with pytest.raises(prova.RapportoNonValido, match=motivo):
        prova.leggi_rapporto(dati)


def test_ultimo_rapporto() -> None:
    assert prova.ultimo_rapporto(["prova-0007.json", "prova-0012.json", "wifi.csv", "prova-x.json"]) == "prova-0012.json"
    assert prova.ultimo_rapporto(["test_sd.txt"]) is None


class _StrumentoFinto:
    """Al posto del modulo Polpo: raccoglie i messaggi della riga di stato."""

    def __init__(self) -> None:
        self.messaggi: list[tuple[str, bool]] = []

    def say(self, text: str, error: bool = False) -> None:
        self.messaggi.append((text, error))


def test_scheda_apre_il_rapporto_e_salva_il_testo(qtbot, tmp_path) -> None:
    from polpo_studio.app.tools.prova_tab import ProvaTab

    strumento = _StrumentoFinto()
    scheda = ProvaTab(strumento)
    qtbot.addWidget(scheda)
    assert not any(b.isEnabled() for b in scheda.azioni)
    scheda.da_file(str(GOLDEN / "prova_rapporto.json"))
    assert scheda.tabella.rowCount() == len(prova.PASSI)
    assert scheda.tabella.item(1, 1).text() == "NON VA"
    assert all(b.isEnabled() for b in scheda.azioni)
    dest = tmp_path / "rapporto.md"
    scheda.salva(str(dest))
    assert dest.read_text(encoding="utf-8") == (GOLDEN / "prova_segnalazione.md").read_text(encoding="utf-8")
    rotto = tmp_path / "rotto.json"
    rotto.write_text("[]", encoding="utf-8")
    scheda.da_file(str(rotto))
    assert strumento.messaggi[-1][1] is True
