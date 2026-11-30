"""Modulo Rete: il Polpo si collega alle tue reti Wi-Fi e offre alcuni strumenti di rete (firmware 0.8.0 o più recente).

Reti salvate (``net.saved``; aggiungi con ``net.save``, che chiede conferma sullo schermo del Polpo; dimentica con
``net.forget``), collegamento (``net.connect`` / ``net.disconnect``), informazioni (``net.info``), dispositivi della tua
rete (``net.discover``) e porte comuni di uno di essi (``net.ports``), ping con grafico (``net.ping``), DNS
(``net.dns``) e il rapporto (cassaforte o file). Le regole le fa rispettare il Polpo: dispositivi e porte solo sulla rete
salvata come tua, privata, nel /24 del Polpo; quando rifiuta (``denied``) qui si spiega perché.

La password va al Polpo una volta sola: il campo si svuota appena la richiesta parte e Polpo Studio non la scrive da
nessuna parte (impostazioni, registro delle attività, rapporti). La parte pura è in protocols/rete.py.
"""

from __future__ import annotations

import time
from pathlib import Path
from typing import Any

from PySide6.QtCore import QPointF, QRectF, Qt
from PySide6.QtGui import QColor, QPainter, QPainterPath, QPen
from PySide6.QtWidgets import (
    QCheckBox,
    QFileDialog,
    QFormLayout,
    QHBoxLayout,
    QHeaderView,
    QLineEdit,
    QPlainTextEdit,
    QSpinBox,
    QTableWidget,
    QTableWidgetItem,
    QTabWidget,
    QVBoxLayout,
    QWidget,
)

from ...core.i18n import language, tr
from ...devices.link_client import LinkError
from ...protocols import rete
from ..themes import effective_accent, palette
from ..widgets import Card, label
from . import common
from .common import ToolBase, button_row, sim_suffix

T_SAVE = 35.0  # conferma sullo schermo del Polpo (20 s) e scrittura
T_CONNECT = 30.0
T_DISCOVER = 60.0  # 254 indirizzi, poi mDNS e SSDP
T_PORTS = 20.0  # 20 porte × 300 ms
T_DNS = 10.0


def _table(headers: list[str], stretch: int = 0) -> QTableWidget:
    t = QTableWidget(0, len(headers))
    t.setHorizontalHeaderLabels(headers)
    t.verticalHeader().setVisible(False)
    t.setEditTriggers(QTableWidget.EditTrigger.NoEditTriggers)
    t.setSelectionBehavior(QTableWidget.SelectionBehavior.SelectRows)
    t.setSelectionMode(QTableWidget.SelectionMode.SingleSelection)
    t.horizontalHeader().setSectionResizeMode(QHeaderView.ResizeMode.ResizeToContents)
    t.horizontalHeader().setSectionResizeMode(stretch, QHeaderView.ResizeMode.Stretch)
    return t


def _fill(t: QTableWidget, rows: list[list[str]]) -> None:
    t.setRowCount(len(rows))
    for r, row in enumerate(rows):
        for c, v in enumerate(row):
            t.setItem(r, c, QTableWidgetItem(v))


def _selected_row(t: QTableWidget) -> int | None:
    rows = t.selectionModel().selectedRows()
    return rows[0].row() if rows else None


class PingChart(QWidget):
    """Il ping come linea: un punto per risposta (tempo in ms, asse da 0 alla più lenta), una × per le perse."""

    def __init__(self, ctx) -> None:
        super().__init__()
        self.ctx = ctx
        self.points: list[dict[str, Any]] = []
        self.top = 0
        self.setMinimumHeight(160)
        self.setAccessibleName(tr("Grafico del ping", "Ping chart"))

    def set_replies(self, replies: list[dict[str, Any]]) -> None:
        self.points = rete.punti_ping(replies)
        times = [p["ms"] for p in self.points if p["ms"] is not None]
        self.top = max(times) if times else 0
        lost = tr("persa", "lost")
        parts = [f"{p['seq']}: {p['ms']} ms" if p["ms"] is not None else f"{p['seq']}: {lost}" for p in self.points]
        self.setAccessibleDescription(tr("Tempi di risposta: ", "Reply times: ") + ", ".join(parts))
        self.update()

    def paintEvent(self, _e) -> None:  # noqa: N802 (Qt)
        p = QPainter(self)
        p.setRenderHint(QPainter.RenderHint.Antialiasing)
        theme = self.ctx.settings.get("theme")
        pal = palette(theme)
        accent = QColor(effective_accent(theme, self.ctx.settings.get("accent")))
        p.fillRect(self.rect(), QColor(pal.panel))
        left, right, top, bottom = 52, 14, 14, 26
        w, h = self.width() - left - right, self.height() - top - bottom
        p.setPen(QColor(pal.muted))
        p.drawLine(left, top + h, left + w, top + h)
        p.drawLine(left, top, left, top + h)
        if not self.points:
            p.drawText(QRectF(0, 0, self.width(), self.height()), Qt.AlignmentFlag.AlignCenter, tr("Nessun ping ancora", "No ping yet"))
            return
        p.drawText(QRectF(0, top - 8, left - 6, 16), Qt.AlignmentFlag.AlignRight | Qt.AlignmentFlag.AlignVCenter, f"{self.top} ms")
        p.drawText(QRectF(0, top + h - 8, left - 6, 16), Qt.AlignmentFlag.AlignRight | Qt.AlignmentFlag.AlignVCenter, "0")
        n = len(self.points)
        step = w / max(n - 1, 1)

        def xy(i: int, frac: float) -> QPointF:
            return QPointF(left + (i * step if n > 1 else w / 2), top + h - frac * h)

        path = QPainterPath()
        started = False
        for i, pt in enumerate(self.points):
            if pt["frazione"] is None:
                started = False  # una persa interrompe la linea
                continue
            q = xy(i, pt["frazione"])
            if started:
                path.lineTo(q)
            else:
                path.moveTo(q)
                started = True
        p.setPen(QPen(accent, 2.5))
        p.drawPath(path)
        for i, pt in enumerate(self.points):
            x = xy(i, 0).x()
            p.setPen(QColor(pal.text))
            p.drawText(QRectF(x - 14, top + h + 4, 28, 16), Qt.AlignmentFlag.AlignCenter, str(pt["seq"]))
            if pt["frazione"] is None:
                p.setPen(QPen(QColor("#d9534f"), 2.5))
                c = xy(i, 0)
                p.drawLine(QPointF(c.x() - 5, c.y() - 5), QPointF(c.x() + 5, c.y() + 5))
                p.drawLine(QPointF(c.x() - 5, c.y() + 5), QPointF(c.x() + 5, c.y() - 5))
            else:
                p.setPen(QPen(accent, 2))
                p.setBrush(QColor(pal.panel))
                p.drawEllipse(xy(i, pt["frazione"]), 3.5, 3.5)


class ReteTools(ToolBase):
    category = "rete"

    def __init__(self, ctx, bridge) -> None:
        super().__init__(ctx, bridge)
        self.saved: list[dict[str, Any]] = []
        self.info: dict[str, Any] | None = None  # l'ultima risposta di net.info (o net.connect)
        self.devices: list[dict[str, Any]] = []
        self.open_ports: dict[str, list[dict[str, Any]]] = {}  # indirizzo → porte aperte, per il rapporto
        self.last_ping: dict[str, Any] | None = None
        self.simulated_data = False  # qualcosa di ciò che si vede viene dal Polpo virtuale

        self.root.addWidget(
            label(
                tr(
                    "Il Polpo si collega alle tue reti Wi-Fi come un telefono. Dispositivi e porte si cercano solo sulla rete salvata "
                    "come tua, privata, nel /24 in cui sta il Polpo: lo decide il Polpo. Ping e DNS funzionano ovunque.",
                    "The Polpo connects to your Wi-Fi networks like a phone. Devices and ports are only searched on the network saved "
                    "as yours, private, within the Polpo's /24: the Polpo decides. Ping and DNS work anywhere.",
                ),
                muted=True,
                wrap=True,
            )
        )
        self.conn_line = label(tr("Collegamento alla rete: premi «Aggiorna» in Informazioni.", "Network connection: press “Refresh” in Info."), wrap=True, selectable=True)
        self.conn_line.setAccessibleName(tr("Collegamento del Polpo alla rete", "Polpo network connection"))
        self.root.addWidget(self.conn_line)
        self.tabs = QTabWidget()
        self.tabs.addTab(self._saved_tab(), tr("Reti salvate", "Saved networks"))
        self.tabs.addTab(self._info_tab(), tr("Informazioni", "Info"))
        self.tabs.addTab(self._devices_tab(), tr("Dispositivi", "Devices"))
        self.tabs.addTab(self._ping_tab(), tr("Ping e DNS", "Ping and DNS"))
        self.tabs.addTab(self._report_tab(), tr("Rapporto", "Report"))
        self.root.addWidget(self.tabs)
        self.root.addWidget(self._virtual_card())
        self.finish()
        self.on_connection_changed()
        self._update_report()

    # ---------------- schede ----------------

    def _saved_tab(self) -> QWidget:
        w = QWidget()
        v = QVBoxLayout(w)
        self.saved_table = _table([tr("Rete", "Network"), tr("Tua", "Yours"), tr("Stato", "Status")], 0)
        self.saved_table.setAccessibleName(tr("Reti salvate sul Polpo", "Networks saved on the Polpo"))
        v.addWidget(self.saved_table)
        row, (self.b_saved, self.b_connect, self.b_disconnect, self.b_forget) = button_row(
            (tr("Aggiorna", "Refresh"), self.refresh_saved),
            (tr("Collega", "Connect"), self.connect_selected),
            (tr("Scollega", "Disconnect"), self.disconnect_network),
            (tr("Dimentica", "Forget"), self.forget_selected),
        )
        v.addLayout(row)

        card = Card(tr("Aggiungi una rete", "Add a network"))
        form = QFormLayout()
        self.ssid_edit = QLineEdit()
        self.ssid_edit.setAccessibleName(tr("Nome della rete (SSID)", "Network name (SSID)"))
        self.ssid_edit.setMaxLength(64)
        form.addRow(tr("Nome della rete (SSID)", "Network name (SSID)"), self.ssid_edit)
        self.pw_edit = QLineEdit()
        self.pw_edit.setEchoMode(QLineEdit.EchoMode.Password)
        self.pw_edit.setInputMethodHints(Qt.InputMethodHint.ImhHiddenText | Qt.InputMethodHint.ImhSensitiveData | Qt.InputMethodHint.ImhNoPredictiveText)
        self.pw_edit.setAccessibleName(tr("Password della rete", "Network password"))
        self.pw_edit.setPlaceholderText(tr("vuota per una rete aperta", "empty for an open network"))
        self.pw_show = QCheckBox(tr("Mostra", "Show"))
        self.pw_show.setAccessibleName(tr("Mostra la password", "Show the password"))
        self.pw_show.toggled.connect(lambda on: self.pw_edit.setEchoMode(QLineEdit.EchoMode.Normal if on else QLineEdit.EchoMode.Password))
        pw_row = QHBoxLayout()
        pw_row.addWidget(self.pw_edit, 1)
        pw_row.addWidget(self.pw_show)
        form.addRow(tr("Password", "Password"), pw_row)
        self.mine_box = QCheckBox(tr("È una rete mia (così si possono cercare dispositivi e porte)", "It's my network (so devices and ports can be searched)"))
        form.addRow("", self.mine_box)
        card.body.addLayout(form)
        row, (self.b_save,) = button_row((tr("Salva sul Polpo", "Save to the Polpo"), self.save_network))
        self.b_save.setProperty("primary", "true")
        card.body.addLayout(row)
        card.body.addWidget(
            label(
                tr(rete.NOTA_PASSWORD + " Il Polpo chiede conferma sul suo schermo.",
                   "The password goes to the Polpo only once and never comes back: Polpo Studio does not keep it. On the Polpo it stays in "
                   "its internal memory, not encrypted: whoever holds the Polpo can use the saved networks. The Polpo asks for "
                   "confirmation on its screen."),
                muted=True,
                wrap=True,
            )
        )  # fmt: skip
        v.addWidget(card)
        return w

    def _info_tab(self) -> QWidget:
        w = QWidget()
        v = QVBoxLayout(w)
        row, (self.b_info,) = button_row((tr("Aggiorna", "Refresh"), self.refresh_info))
        v.addLayout(row)
        self.info_table = _table([tr("Cosa", "What"), tr("Valore", "Value")], 1)
        self.info_table.setAccessibleName(tr("Informazioni sulla rete", "Network information"))
        v.addWidget(self.info_table)
        self.discover_hint = label("", wrap=True, selectable=True)
        v.addWidget(self.discover_hint)
        card = Card(tr("Cercatore di segnale (sul Polpo)", "Signal finder (on the Polpo)"))
        card.body.addWidget(
            label(
                tr(
                    "Sul Polpo, in Wi-Fi › Cercatore di segnale: scegli il router e il Polpo suona più in fretta man mano che ti "
                    "avvicini. Si usa con il Polpo in mano: da qui non c'è niente da comandare.",
                    "On the Polpo, in Wi-Fi › Signal finder: pick the router and the Polpo beeps faster as you get closer. "
                    "It is used with the Polpo in your hand: there is nothing to control from here.",
                ),
                muted=True,
                wrap=True,
            )
        )
        v.addWidget(card)
        v.addStretch(1)
        return w

    def _devices_tab(self) -> QWidget:
        w = QWidget()
        v = QVBoxLayout(w)
        self.devices_hint = label(
            tr(
                "Il Polpo chiede chi c'è agli indirizzi del suo /24 (ARP) e ascolta i nomi annunciati (mDNS, SSDP). Niente pagine "
                "scaricate, niente indirizzi pubblici.",
                "The Polpo asks who is at the addresses of its /24 (ARP) and listens to announced names (mDNS, SSDP). No pages "
                "downloaded, no public addresses.",
            ),
            muted=True,
            wrap=True,
        )
        v.addWidget(self.devices_hint)
        row, (self.b_discover,) = button_row((tr("Cerca i dispositivi della mia rete", "Find the devices on my network"), self.discover))
        self.b_discover.setProperty("primary", "true")
        v.addLayout(row)
        self.dev_table = _table(["IP", tr("Nome", "Name"), tr("Servizi", "Services"), "MAC"], 2)
        self.dev_table.setAccessibleName(tr("Dispositivi della mia rete", "Devices on my network"))
        self.dev_table.itemSelectionChanged.connect(self._device_selected)
        v.addWidget(self.dev_table)

        card = Card(tr("Porte comuni di un dispositivo", "Common ports of a device"))
        card.body.addWidget(
            label(
                tr(
                    "Il Polpo prova a collegarsi alle 20 porte comuni (una alla volta, 300 ms ciascuna) e guarda solo se rispondono: "
                    "nessun dato inviato, nessuna prova di password.",
                    "The Polpo tries to connect to the 20 common ports (one at a time, 300 ms each) and only checks whether they answer: "
                    "no data sent, no password tried.",
                ),
                muted=True,
                wrap=True,
            )
        )
        self.port_ip = QLineEdit()
        self.port_ip.setAccessibleName(tr("Indirizzo IP del dispositivo", "Device IP address"))
        self.port_ip.setPlaceholderText("192.168.1.20")
        row, (self.b_ports,) = button_row((tr("Controlla le porte", "Check the ports"), self.check_ports))
        row.insertWidget(0, self.port_ip)
        card.body.addLayout(row)
        self.port_table = _table([tr("Porta", "Port"), tr("Servizio", "Service"), tr("Che cos'è", "What it is")], 2)
        self.port_table.setAccessibleName(tr("Porte aperte", "Open ports"))
        card.body.addWidget(self.port_table)
        self.port_summary = label("", wrap=True, selectable=True)
        card.body.addWidget(self.port_summary)
        v.addWidget(card)
        return w

    def _ping_tab(self) -> QWidget:
        w = QWidget()
        v = QVBoxLayout(w)
        self.host_edit = QLineEdit()
        self.host_edit.setAccessibleName(tr("Indirizzo o nome da raggiungere", "Address or name to reach"))
        self.host_edit.setPlaceholderText(tr("es. 192.168.1.1 o esempio.it", "e.g. 192.168.1.1 or example.org"))
        self.count_box = QSpinBox()
        self.count_box.setRange(rete.MIN_PING, rete.MAX_PING)
        self.count_box.setValue(rete.PING_PREDEFINITO)
        self.count_box.setAccessibleName(tr("Quante volte", "How many times"))
        row, (self.b_ping,) = button_row((tr("Ping", "Ping"), self.run_ping))
        row.insertWidget(0, self.count_box)
        row.insertWidget(0, self.host_edit, 1)
        v.addLayout(row)
        self.chart = PingChart(self.ctx)
        v.addWidget(self.chart)
        self.ping_summary = label("", wrap=True, selectable=True)
        self.ping_summary.setAccessibleName(tr("Risultato del ping", "Ping result"))
        v.addWidget(self.ping_summary)
        self.sparkline = label("", selectable=True)
        self.sparkline.setAccessibleName(tr("Il ping in una riga", "The ping on one line"))
        self.sparkline.setStyleSheet("font-family: monospace; font-size: 18px;")
        v.addWidget(self.sparkline)

        card = Card(tr("Ricerca DNS", "DNS lookup"))
        self.dns_edit = QLineEdit()
        self.dns_edit.setAccessibleName(tr("Nome da cercare", "Name to look up"))
        self.dns_edit.setPlaceholderText(tr("es. esempio.it", "e.g. example.org"))
        row, (self.b_dns,) = button_row((tr("Cerca", "Look up"), self.run_dns))
        row.insertWidget(0, self.dns_edit, 1)
        card.body.addLayout(row)
        self.dns_result = label("", wrap=True, selectable=True)
        card.body.addWidget(self.dns_result)
        v.addWidget(card)
        v.addStretch(1)
        return w

    def _report_tab(self) -> QWidget:
        w = QWidget()
        v = QVBoxLayout(w)
        self.report_view = QPlainTextEdit()
        self.report_view.setReadOnly(True)
        self.report_view.setAccessibleName(tr("Anteprima del rapporto", "Report preview"))
        v.addWidget(self.report_view)
        row, _ = button_row(
            (tr("Salva nella cassaforte", "Save in the vault"), self.save_report),
            (tr("Salva come testo…", "Save as text…"), self.export_text),
        )
        v.addLayout(row)
        v.addWidget(label(tr("Il rapporto non contiene password.", "The report contains no passwords."), muted=True, wrap=True))
        return w

    def _virtual_card(self) -> Card:
        self.virtual = Card(tr("Rete simulata del Polpo virtuale", "Virtual Polpo simulated network"))
        self.virtual.body.addWidget(
            label(
                tr(
                    "Solo con il Polpo virtuale, tutto SIMULATO: «Rete simulata - casa» (password «polpo-simulato»; salvala come tua "
                    "per provare dispositivi e porte: router, stampante, TV e NAS) e «Rete simulata - bar» (aperta, non tua: la "
                    "ricerca dei dispositivi viene rifiutata). Per il ping: esempio.it o polpo.example.",
                    "Only with the virtual Polpo, all SIMULATED: “Rete simulata - casa” (password “polpo-simulato”; save it as yours to "
                    "try devices and ports: router, printer, TV and NAS) and “Rete simulata - bar” (open, not yours: the device "
                    "search is refused). For ping: esempio.it or polpo.example.",
                ),
                muted=True,
                wrap=True,
                selectable=True,
            )
        )
        return self.virtual

    # ---------------- stato ----------------

    def on_connection_changed(self) -> None:
        c = self.connected
        for b in (self.b_saved, self.b_connect, self.b_disconnect, self.b_forget, self.b_save, self.b_info, self.b_discover, self.b_ports, self.b_ping, self.b_dns):
            b.setEnabled(c)
        self.virtual.setVisible(c and self.simulated)
        if not c and self.info is not None and self.info["connected"]:
            self.conn_line.setText(tr("Polpo non collegato a Polpo Studio.", "Polpo not connected to Polpo Studio."))

    def _note_simulated(self, simulated: bool) -> None:
        self.simulated_data = self.simulated_data or simulated

    def _explain(self, cmd: str):
        """Un gestore d'errore che spiega in parole (protocols/rete.spiega_errore) che cosa ha risposto il Polpo."""

        def err(e: BaseException) -> None:
            text = rete.spiega_errore(cmd, e.code, e.msg, language()) if isinstance(e, LinkError) else str(e)
            self.say(text, True)
            self.ctx.activity.add("rete", text, "errore", self.simulated)

        return err

    def _ask(self, cmd: str, args: dict[str, Any] | None, ok, timeout: float | None = None) -> bool:
        return self.req(cmd, args, ok, timeout=timeout, err=self._explain(cmd))

    # ---------------- reti salvate ----------------

    def refresh_saved(self) -> None:
        def ok(d: dict) -> None:
            self.saved = rete.reti_salvate(d)
            self._show_saved()
            self._note_simulated(bool(d.get("simulated")))
            names = ", ".join(rete.nome_rete(n["ssid"], language()) for n in self.saved) or tr("nessuna", "none")
            self.say(tr("Reti salvate sul Polpo: {n}.", "Networks saved on the Polpo: {n}.", n=names) + sim_suffix(self.simulated))

        self._ask("net.saved", None, ok)

    def _show_saved(self) -> None:
        current = self.info["ssid"] if self.info is not None and self.info["connected"] else ""
        _fill(self.saved_table, rete.righe_reti_salvate(self.saved, current, language()))

    def _selected_ssid(self) -> str | None:
        r = _selected_row(self.saved_table)
        if r is None or r >= len(self.saved):
            self.say(tr("Seleziona una rete salvata.", "Select a saved network."), True)
            return None
        return self.saved[r]["ssid"]

    def save_network(self) -> None:
        if not self.need_polpo():
            return
        try:
            args = rete.argomenti_salva(self.ssid_edit.text(), self.pw_edit.text(), self.mine_box.isChecked(), language())
        except rete.ValoreNonValido as e:
            self.say(str(e), True)
            return
        # la password parte una volta sola: il campo si svuota subito, prima ancora della risposta (setText, non
        # clear: azzera anche la cronologia di «annulla», così Ctrl+Z non la riporta indietro)
        self.pw_show.setChecked(False)
        self.pw_edit.setText("")
        ssid, mine = args["ssid"], args["mine"]
        name = rete.nome_rete(ssid, language())

        def ok(d: dict) -> None:
            text = tr("Rete {n} salvata sul Polpo", "Network {n} saved on the Polpo", n=name) + (tr(" come tua.", " as yours.") if mine else ".")
            self.say(text + sim_suffix(self.simulated))
            self.ctx.activity.add("rete", text, "ok", self.simulated)
            self.ssid_edit.clear()
            self.mine_box.setChecked(False)
            self.refresh_saved()

        self.say(tr("Conferma sullo schermo del Polpo per salvare la rete {n}…", "Confirm on the Polpo screen to save the network {n}…", n=name))
        self._ask("net.save", args, ok, timeout=T_SAVE)
        del args

    def forget_selected(self) -> None:
        ssid = self._selected_ssid()
        if ssid is None:
            return
        name = rete.nome_rete(ssid, language())
        if not common.confirm_sensitive(self, tr("Dimenticare la rete?", "Forget the network?"), tr("Il Polpo dimentica {n} e la sua password.", "The Polpo forgets {n} and its password.", n=name), own_device=False):
            return

        def ok(_d: dict) -> None:
            text = tr("Rete {n} dimenticata dal Polpo.", "Network {n} forgotten by the Polpo.", n=name)
            self.say(text + sim_suffix(self.simulated))
            self.ctx.activity.add("rete", text, "ok", self.simulated)
            self.refresh_saved()
            self.refresh_info(quiet=True)

        self._ask("net.forget", {"ssid": ssid}, ok)

    def connect_selected(self) -> None:
        ssid = self._selected_ssid()
        if ssid is None:
            return
        name = rete.nome_rete(ssid, language())

        def ok(d: dict) -> None:
            self._apply_info(d)
            text = tr("Collegato a {n}: indirizzo {ip}.", "Connected to {n}: address {ip}.", n=name, ip=self.info["ip"] or "—") if self.info else ""
            self.say(text + sim_suffix(self.simulated))
            self.ctx.activity.add("rete", text, "ok", self.simulated)
            self._show_saved()

        def go() -> None:
            self.say(tr("Il Polpo si collega a {n}…", "The Polpo is connecting to {n}…", n=name))
            self._ask("net.connect", {"ssid": ssid}, ok, timeout=T_CONNECT)

        def checked(d: dict) -> None:
            # Sentinella e collegamento non vanno insieme: il Polpo risponderebbe «busy» (e il client riproverebbe
            # fino alla scadenza), quindi lo si dice subito
            if isinstance(d, dict) and d.get("active") is True:
                why = tr("la Sentinella Wi-Fi è accesa", "the Wi-Fi Sentinel is on")
                self.say(rete.spiega_errore("net.connect", "busy", why, language()), True)
                return
            go()

        self.req("wids.state", None, checked, err=lambda _e: go())

    def disconnect_network(self) -> None:
        def ok(_d: dict) -> None:
            self.say(tr("Il Polpo si è scollegato dalla rete.", "The Polpo disconnected from the network.") + sim_suffix(self.simulated))
            self.ctx.activity.add("rete", tr("Polpo scollegato dalla rete", "Polpo disconnected from the network"), "info", self.simulated)
            self.refresh_info(quiet=True)

        self._ask("net.disconnect", None, ok)

    # ---------------- informazioni ----------------

    def refresh_info(self, quiet: bool = False) -> None:
        def ok(d: dict) -> None:
            self._apply_info(d)
            if not quiet:
                self.say(tr("Informazioni aggiornate.", "Info refreshed.") + sim_suffix(self.simulated))

        self._ask("net.info", None, ok)

    def _apply_info(self, d: dict) -> None:
        i = rete.info(d, self.simulated)
        self.info = i
        self._note_simulated(i["simulated"])
        _fill(self.info_table, rete.righe_info(i, language()))
        if i["connected"]:
            mine = tr(" (tua)", " (yours)") if i["mine"] else tr(" (non tua)", " (not yours)")
            self.conn_line.setText(
                tr("Collegato a {n}{m} · Polpo {ip} · segnale {s}", "Connected to {n}{m} · Polpo {ip} · signal {s}", n=rete.nome_rete(i["ssid"], language()), m=mine, ip=i["ip"] or "—", s=rete.segnale(i["rssi"], language()))
                + sim_suffix(self.simulated)
            )  # fmt: skip
        else:
            self.conn_line.setText(tr("Il Polpo non è collegato a nessuna rete.", "The Polpo is not connected to any network.") + sim_suffix(self.simulated))
        why = rete.scoperta_possibile(i, language())
        if why is None:
            self.discover_hint.setText(tr("Dispositivi e porte: si può cercare in {r}.", "Devices and ports: searching is possible in {r}.", r=rete.intervallo_scoperta(i)))
        else:
            self.discover_hint.setText(tr("Dispositivi e porte: no, perché {w}.", "Devices and ports: no, because {w}.", w=why))
        self._show_saved()
        self._update_report()

    # ---------------- dispositivi e porte ----------------

    def discover(self) -> None:
        def ok(d: dict) -> None:
            self.devices = rete.dispositivi(d)
            self._note_simulated(bool(d.get("simulated")))
            _fill(self.dev_table, rete.righe_dispositivi(self.devices, self.info, language()))
            text = tr("Dispositivi trovati sulla tua rete: {n}.", "Devices found on your network: {n}.", n=len(self.devices))
            self.say(text + sim_suffix(self.simulated))
            self.ctx.activity.add("rete", text, "ok", self.simulated)
            self._update_report()

        self.say(tr("Il Polpo cerca i dispositivi della tua rete (può volerci qualche secondo)…", "The Polpo is looking for the devices on your network (it may take a few seconds)…"))
        self._ask("net.discover", None, ok, timeout=T_DISCOVER)

    def _device_selected(self) -> None:
        r = _selected_row(self.dev_table)
        if r is not None and r < len(self.devices):
            self.port_ip.setText(self.devices[r]["ip"])

    def check_ports(self) -> None:
        try:
            args = rete.argomenti_porte(self.port_ip.text(), language())
        except rete.ValoreNonValido as e:
            self.say(str(e), True)
            return
        ip = args["ip"]

        def ok(d: dict) -> None:
            aperte = rete.porte(d)
            self.open_ports[ip] = aperte
            self._note_simulated(bool(d.get("simulated")))
            _fill(self.port_table, rete.righe_porte(aperte, language()))
            text = rete.testo_porte(ip, aperte, language())
            self.port_summary.setText(text + sim_suffix(self.simulated))
            self.say(text + sim_suffix(self.simulated))
            self.ctx.activity.add("rete", text, "ok", self.simulated)
            self._update_report()

        def err(e: BaseException) -> None:
            self.port_table.setRowCount(0)
            self.port_summary.setText("")
            self._explain("net.ports")(e)

        self.say(tr("Il Polpo controlla le porte comuni di {ip}…", "The Polpo is checking the common ports of {ip}…", ip=ip))
        self.req("net.ports", args, ok, timeout=T_PORTS, err=err)

    # ---------------- ping e DNS ----------------

    def run_ping(self) -> None:
        try:
            args = rete.argomenti_ping(self.host_edit.text(), self.count_box.value(), language())
        except rete.ValoreNonValido as e:
            self.say(str(e), True)
            return

        def ok(d: dict) -> None:
            p = rete.ping(d, args["host"], self.simulated)
            self.last_ping = p
            self._note_simulated(p["simulated"])
            self.chart.set_replies(p["replies"])
            text = rete.testo_ping(p, language())
            self.ping_summary.setText(text + sim_suffix(self.simulated))
            self.sparkline.setText(rete.grafico_ping(p["replies"]))
            self.say(text + sim_suffix(self.simulated))
            self.ctx.activity.add("rete", "Ping: " + text, "info", self.simulated)
            self._update_report()

        self.say(tr("Ping verso {h}…", "Ping to {h}…", h=args["host"]))
        self._ask("net.ping", args, ok, timeout=5.0 + 2.0 * args["count"])

    def run_dns(self) -> None:
        try:
            args = rete.argomenti_dns(self.dns_edit.text(), language())
        except rete.ValoreNonValido as e:
            self.say(str(e), True)
            return

        def ok(d: dict) -> None:
            text = rete.testo_dns(args["name"], rete.indirizzi_dns(d), language())
            self.dns_result.setText(text + sim_suffix(self.simulated))
            self.say(text + sim_suffix(self.simulated))

        def err(e: BaseException) -> None:
            self.dns_result.setText("")
            self._explain("net.dns")(e)

        self.req("net.dns", args, ok, timeout=T_DNS, err=err)

    # ---------------- rapporto ----------------

    def report_text(self) -> str:
        firmware = str((self.ctx.devices.info or {}).get("firmware", "")) if self.connected else ""
        return rete.testo_rapporto(
            self.info, self.devices, creato=time.strftime("%d/%m/%Y %H:%M"), firmware=firmware, porte_aperte=self.open_ports,
            risultato_ping=self.last_ping, simulato=self.simulated_data,
        )  # fmt: skip

    def _update_report(self) -> None:
        self.report_view.setPlainText(self.report_text())

    def _origin(self) -> str:
        return "simulato" if self.simulated_data or (self.connected and self.simulated) else "reale"

    def save_report(self) -> None:
        name = rete.nome_file_rapporto(time.strftime("%Y%m%d-%H%M"))
        meta = {"tipo": "rete", "dispositivi": len(self.devices)}
        self.ctx.vault.put("diagnostica", name, self.report_text().encode("utf-8"), origin=self._origin(), meta=meta)
        self.ctx.bus.publish("vault.changed")
        self.say(tr("Rapporto salvato nella cassaforte: {n}", "Report saved in the vault: {n}", n=name))
        self.ctx.activity.add("rete", tr("Rapporto della rete salvato ({n})", "Network report saved ({n})", n=name), "ok", self._origin() == "simulato")

    def export_text(self, dest: str | None = None) -> bool:
        if dest is None:
            dest, _ = QFileDialog.getSaveFileName(self, tr("Salva il rapporto", "Save the report"), rete.nome_file_rapporto(time.strftime("%Y%m%d-%H%M")), tr("Testo (*.txt)", "Text (*.txt)"))
            if not dest:
                return False
        Path(dest).write_text(self.report_text(), encoding="utf-8", newline="")
        self.say(tr("Salvato (non cifrato): {d}", "Saved (not encrypted): {d}", d=dest))
        return True
