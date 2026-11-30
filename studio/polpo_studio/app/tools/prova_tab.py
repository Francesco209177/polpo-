"""Scheda «Prova sul vero» del modulo Polpo: apre il rapporto della prova guidata del Polpo (Diagnostica › Prova sul
vero, salvato in /polpo/logs/prova-NNNN.json), lo mostra e prepara il testo per una segnalazione su GitHub.

Niente rete: il testo si copia negli appunti o si salva in un file .md, poi lo incolli tu nella segnalazione.
"""

from __future__ import annotations

from pathlib import Path

from PySide6.QtGui import QGuiApplication
from PySide6.QtWidgets import QFileDialog, QHeaderView, QPlainTextEdit, QTableWidget, QTableWidgetItem, QVBoxLayout, QWidget

from ...core.i18n import tr
from ...protocols import prova
from ..widgets import label
from .common import ToolBase, button_row

CARTELLA = "/polpo/logs"


class ProvaTab(QWidget):
    def __init__(self, tool: ToolBase) -> None:
        super().__init__()
        self.tool = tool
        self.nome = "prova"
        v = QVBoxLayout(self)
        v.addWidget(label(tr(
            "La prova guidata del Polpo (Diagnostica › Prova sul vero) salva un rapporto sulla microSD. Qui lo apri e "
            "prepari il testo da mandare al progetto: serve a capire cosa funziona su un Cardputer vero.",
            "The Polpo's guided test (Diagnostics › Real-hardware test) saves a report on the microSD. Open it here and "
            "prepare the text to send to the project."), muted=True, wrap=True))
        row, _ = button_row(
            (tr("Leggi l'ultimo dal Polpo", "Read the latest from the Polpo"), self.dal_polpo),
            (tr("Apri un file…", "Open a file…"), self.da_file),
        )
        v.addLayout(row)
        self.riassunto = label("", wrap=True)
        v.addWidget(self.riassunto)
        self.tabella = QTableWidget(0, 4)
        self.tabella.setHorizontalHeaderLabels([tr("Passo", "Step"), tr("Esito", "Result"), tr("Dati", "Data"), tr("Nota", "Note")])
        self.tabella.horizontalHeader().setSectionResizeMode(2, QHeaderView.ResizeMode.Stretch)
        self.tabella.verticalHeader().setVisible(False)
        v.addWidget(self.tabella)
        self.testo = QPlainTextEdit()
        self.testo.setReadOnly(True)
        self.testo.setPlaceholderText(tr("Qui comparirà il testo per la segnalazione.", "The text for the report will appear here."))
        v.addWidget(self.testo)
        row, self.azioni = button_row(
            (tr("Copia il testo", "Copy the text"), self.copia),
            (tr("Salva il testo (.md)…", "Save the text (.md)…"), self.salva),
        )
        for b in self.azioni:
            b.setEnabled(False)
        v.addLayout(row)

    # ---------------- apertura ----------------

    def mostra(self, dati: bytes, origine: str) -> bool:
        try:
            r = prova.leggi_rapporto(dati)
        except prova.RapportoNonValido as e:
            self.tool.say(str(e), True)
            return False
        self.riassunto.setText(f"{r.get('scheda', '?')} · firmware {r.get('firmware', '?')} · {prova.riassunto(r)}")
        righe = prova.righe(r)
        self.tabella.setRowCount(len(righe))
        for i, riga in enumerate(righe):
            for j, cella in enumerate(riga):
                self.tabella.setItem(i, j, QTableWidgetItem(cella))
        self.tabella.resizeColumnToContents(0)
        self.tabella.resizeColumnToContents(1)
        self.testo.setPlainText(prova.testo_segnalazione(r))
        for b in self.azioni:
            b.setEnabled(True)
        self.nome = Path(origine).stem or "prova"
        self.tool.say(tr("Rapporto aperto: {o}.", "Report opened: {o}.", o=origine))
        return True

    def dal_polpo(self) -> None:
        def elenco(d: dict) -> None:
            nomi = [e.get("name", "") for e in d.get("entries", []) if not e.get("dir")]
            ultimo = prova.ultimo_rapporto(nomi)
            if ultimo is None:
                self.tool.say(tr("Sul Polpo non c'è ancora un rapporto: fai la prova in Diagnostica › Prova sul vero.",
                                 "There is no report on the Polpo yet: run the test in Diagnostics."), True)
                return
            percorso = f"{CARTELLA}/{ultimo}"
            self.tool.job(lambda c: c.read_file(percorso), lambda dati: self.mostra(dati, ultimo))

        self.tool.req("fs.list", {"path": CARTELLA}, elenco)

    def da_file(self, percorso: str | None = None) -> None:
        if percorso is None:
            percorso, _ = QFileDialog.getOpenFileName(self, tr("Apri il rapporto", "Open the report"), "", "JSON (*.json)")
            if not percorso:
                return
        try:
            dati = Path(percorso).read_bytes()
        except OSError as e:
            self.tool.say(str(e), True)
            return
        self.mostra(dati, Path(percorso).name)

    # ---------------- testo ----------------

    def copia(self) -> None:
        QGuiApplication.clipboard().setText(self.testo.toPlainText())
        self.tool.say(tr("Testo copiato: incollalo nella segnalazione «Prova sul vero» su GitHub.",
                         "Text copied: paste it into a «Prova sul vero» issue on GitHub."))

    def salva(self, dest: str | None = None) -> None:
        if dest is None:
            dest, _ = QFileDialog.getSaveFileName(self, tr("Salva il testo", "Save the text"), f"{self.nome}.md", "Markdown (*.md)")
            if not dest:
                return
        Path(dest).write_text(self.testo.toPlainText(), encoding="utf-8")
        self.tool.say(tr("Salvato in {d}", "Saved to {d}", d=dest))
