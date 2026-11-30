"""Modulo Sentinella Wi-Fi: il Polpo ascolta l'aria e avvisa degli attacchi Wi-Fi intorno a te.

Accensione e spegnimento (tutti i canali oppure uno fisso), allarmi dal vivo (evento ``wids.alarm``), statistiche
(``wids.stats``), reti viste e mappa dei canali (``wids.state``), «Le mie reti» (``/polpo/wifi/mie_reti.json`` sulla
microSD del Polpo) e il rapporto degli allarmi (cassaforte, testo o CSV). Solo ascolto: il Polpo non trasmette niente
e non conosce gli indirizzi dei dispositivi delle persone. La parte pura è in protocols/wids.py.
"""

from __future__ import annotations

import re
import time
from pathlib import Path
from typing import Any

from PySide6.QtCore import QRectF, Qt, QTimer
from PySide6.QtGui import QColor, QPainter
from PySide6.QtWidgets import (
    QComboBox,
    QFileDialog,
    QHeaderView,
    QPlainTextEdit,
    QTableWidget,
    QTableWidgetItem,
    QTabWidget,
    QVBoxLayout,
    QWidget,
)

from ...core.i18n import language, tr
from ...devices.link_client import LinkError
from ...protocols import wids
from ..themes import effective_accent, palette
from ..widgets import Card, label
from .common import ToolBase, button_row, sim_suffix

POLL_MS = 5000  # mentre la Sentinella è accesa si rileggono reti e canali


def _table(headers: list[str] | tuple[str, ...], stretch: int = 0) -> QTableWidget:
    t = QTableWidget(0, len(headers))
    t.setHorizontalHeaderLabels(list(headers))
    t.verticalHeader().setVisible(False)
    t.setEditTriggers(QTableWidget.EditTrigger.NoEditTriggers)
    t.setSelectionBehavior(QTableWidget.SelectionBehavior.SelectRows)
    t.setSelectionMode(QTableWidget.SelectionMode.SingleSelection)
    t.horizontalHeader().setSectionResizeMode(stretch, QHeaderView.ResizeMode.Stretch)
    return t


def _fill(t: QTableWidget, rows: list[list[str]]) -> None:
    t.setRowCount(len(rows))
    for r, row in enumerate(rows):
        for c, v in enumerate(row):
            t.setItem(r, c, QTableWidgetItem(v))


class ChannelChart(QWidget):
    """Le trame di gestione sentite su ogni canale, da 1 a 13: il canale in ascolto e quello consigliato sono segnati."""

    def __init__(self, ctx) -> None:
        super().__init__()
        self.ctx = ctx
        self.bars: list[dict[str, Any]] = wids.barre_canali(wids.canali([]))
        self.current = 0
        self.suggested: int | None = None
        self.setMinimumHeight(170)

    def set_data(self, channels: list[dict[str, int]], current: int) -> None:
        self.bars = wids.barre_canali(channels)
        self.current = current
        self.suggested = wids.canale_consigliato(channels)
        parts = [f"{b['canale']}: {b['trame']}" for b in self.bars]
        self.setAccessibleDescription(tr("Trame per canale: ", "Frames per channel: ") + ", ".join(parts))
        self.update()

    def paintEvent(self, _e) -> None:  # noqa: N802 (Qt)
        p = QPainter(self)
        theme = self.ctx.settings.get("theme")
        pal = palette(theme)
        accent = QColor(effective_accent(theme, self.ctx.settings.get("accent")))
        p.fillRect(self.rect(), QColor(pal.panel))
        n = len(self.bars)
        left, right, top, bottom = 10, 10, 12, 34
        w = (self.width() - left - right) / n
        h = self.height() - top - bottom
        for i, b in enumerate(self.bars):
            x = left + i * w
            bar_h = b["frazione"] * h
            color = QColor(accent) if b["canale"] == self.current else QColor(pal.muted)
            if b["trame"] or b["canale"] == self.current:
                p.fillRect(QRectF(x + w * 0.18, top + h - max(bar_h, 2), w * 0.64, max(bar_h, 2)), color)
            p.setPen(QColor(pal.text))
            mark = "★" if b["canale"] == self.suggested else ""
            p.drawText(QRectF(x, top + h + 2, w, 16), Qt.AlignmentFlag.AlignCenter, f"{b['canale']}{mark}")
            p.setPen(QColor(pal.muted))
            p.drawText(QRectF(x, top + h + 16, w, 16), Qt.AlignmentFlag.AlignCenter, str(b["reti"]))
        if not any(b["trame"] for b in self.bars):
            p.setPen(QColor(pal.muted))
            p.drawText(QRectF(0, 0, self.width(), top + h), Qt.AlignmentFlag.AlignCenter, tr("Nessuna trama ancora", "No frames yet"))


class WifiTools(ToolBase):
    category = "wifi"

    def __init__(self, ctx, bridge) -> None:
        super().__init__(ctx, bridge)
        self.active = False  # la Sentinella è accesa (per quanto ne sa lo Studio)
        self.chosen = 0  # il canale scelto all'accensione: 0 = tutti
        self.alarms: list[dict[str, Any]] = []
        self.networks: list[dict[str, Any]] = []  # nell'ordine della tabella (wids.ordina_reti)
        self.channels = wids.canali([])
        self.current = 0
        self.mine: list[dict[str, Any]] = []
        self.mine_loaded = False  # se no, all'accensione il Polpo usa il suo file

        self.root.addWidget(
            label(
                tr(
                    "Solo ascolto: il Polpo non trasmette niente. Dalle trame legge solo i BSSID dei router e i nomi delle reti, "
                    "mai gli indirizzi dei dispositivi delle persone.",
                    "Listen only: the Polpo never transmits. From the frames it only reads router BSSIDs and network names, "
                    "never the addresses of people's devices.",
                ),
                muted=True,
                wrap=True,
            )
        )
        self.channel = QComboBox()
        self.channel.setAccessibleName(tr("Canale da ascoltare", "Channel to listen to"))
        self.channel.addItem(tr("Tutti i canali (1–13, uno dopo l'altro)", "All channels (1–13, one after another)"), 0)
        for c in range(1, wids.CANALI + 1):
            self.channel.addItem(tr("Solo il canale {c}", "Channel {c} only", c=c), c)
        row, (self.b_start, self.b_stop, self.b_refresh) = button_row(
            (tr("Accendi la Sentinella", "Turn the Sentinel on"), self.start),
            (tr("Spegni", "Turn off"), self.stop),
            (tr("Aggiorna", "Refresh"), self.refresh),
        )
        self.b_start.setProperty("primary", "true")
        row.insertWidget(0, self.channel)
        self.root.addLayout(row)
        self.state_line = label(tr("Sentinella spenta.", "Sentinel off."), wrap=True, selectable=True)
        self.state_line.setAccessibleName(tr("Stato della Sentinella", "Sentinel status"))
        self.root.addWidget(self.state_line)

        self.tabs = QTabWidget()
        self.tabs.addTab(self._alarms_tab(), tr("Allarmi", "Alarms"))
        self.tabs.addTab(self._networks_tab(), tr("Reti viste", "Networks seen"))
        self.tabs.addTab(self._channels_tab(), tr("Canali", "Channels"))
        self.tabs.addTab(self._mine_tab(), tr("Le mie reti", "My networks"))
        self.tabs.addTab(self._report_tab(), tr("Rapporto", "Report"))
        self.root.addWidget(self.tabs)
        self.root.addWidget(self._air_card())

        self.on_polpo_event("wids.alarm", self._on_alarm)
        self.on_polpo_event("wids.stats", self._on_stats)
        self._timer = QTimer(self)
        self._timer.setInterval(POLL_MS)
        self._timer.timeout.connect(self._poll)
        self.finish()
        self.on_connection_changed()
        self._show_alarms()

    # ---------------- schede ----------------

    def _alarms_tab(self) -> QWidget:
        w = QWidget()
        v = QVBoxLayout(w)
        heads = [tr("Quando", "When"), tr("Tipo", "Type"), tr("Che cosa succede", "What is happening"), "BSSID", tr("Canale", "Channel"), tr("Segnale", "Signal"), tr("Quanti", "How many")]
        self.alarm_table = _table(heads, 2)
        self.alarm_table.setAccessibleName(tr("Allarmi della Sentinella", "Sentinel alarms"))
        self.alarm_table.itemSelectionChanged.connect(self._show_advice)
        v.addWidget(self.alarm_table)
        self.summary = label("", wrap=True)
        v.addWidget(self.summary)
        self.advice = label("", muted=True, wrap=True, selectable=True)
        v.addWidget(self.advice)
        row, _ = button_row((tr("Svuota l'elenco", "Clear the list"), self.clear_alarms))
        v.addLayout(row)
        return w

    def _networks_tab(self) -> QWidget:
        w = QWidget()
        v = QVBoxLayout(w)
        heads = [tr("Rete", "Network"), "BSSID", tr("Canale", "Channel"), tr("Protezione", "Security"), tr("Segnale", "Signal"), tr("Tua", "Yours")]
        self.net_table = _table(heads, 0)
        self.net_table.setAccessibleName(tr("Reti viste dalla Sentinella", "Networks seen by the Sentinel"))
        v.addWidget(self.net_table)
        row, _ = button_row((tr("È mia: aggiungila alle mie reti", "It's mine: add it to my networks"), self.add_selected_network))
        v.addLayout(row)
        v.addWidget(label(tr("Le reti viste non vengono salvate (privacy).", "Networks seen are not saved (privacy)."), muted=True, wrap=True))
        return w

    def _channels_tab(self) -> QWidget:
        w = QWidget()
        v = QVBoxLayout(w)
        self.chart = ChannelChart(self.ctx)
        v.addWidget(self.chart)
        self.suggest = label(wids.testo_canale_consigliato(None, language()), wrap=True)
        v.addWidget(self.suggest)
        self.chan_table = _table([tr("Canale", "Channel"), tr("Reti", "Networks"), tr("Trame", "Frames"), tr("Occupazione", "Usage")], 3)
        v.addWidget(self.chan_table)
        _fill(self.chan_table, wids.righe_canali(self.channels))
        return w

    def _mine_tab(self) -> QWidget:
        w = QWidget()
        v = QVBoxLayout(w)
        v.addWidget(
            label(
                tr(
                    "Le tue reti e i loro router (BSSID, come AA:BB:CC:DD:EE:FF): se un altro router trasmette lo stesso nome, "
                    "scatta «Qualcuno imita la tua rete». Al massimo 8 reti e 4 BSSID per rete. Stanno sul Polpo, in {p}.",
                    "Your networks and their routers (BSSID, like AA:BB:CC:DD:EE:FF): if another router broadcasts the same name, "
                    "“Someone is imitating your network” goes off. At most 8 networks and 4 BSSIDs each. Kept on the Polpo, in {p}.",
                    p=wids.PERCORSO_MIE_RETI,
                ),
                muted=True,
                wrap=True,
            )
        )
        self.mine_table = QTableWidget(0, 2)
        self.mine_table.setHorizontalHeaderLabels([tr("Nome della rete (SSID)", "Network name (SSID)"), tr("BSSID dei tuoi router, separati da virgole", "Your routers' BSSIDs, comma separated")])
        self.mine_table.verticalHeader().setVisible(False)
        self.mine_table.horizontalHeader().setSectionResizeMode(1, QHeaderView.ResizeMode.Stretch)
        self.mine_table.setAccessibleName(tr("Le mie reti", "My networks"))
        v.addWidget(self.mine_table)
        row, _ = button_row(
            (tr("Leggi dal Polpo", "Read from the Polpo"), self.load_mine),
            (tr("Aggiungi una rete", "Add a network"), self.add_mine_row),
            (tr("Togli la rete", "Remove the network"), self.remove_mine_row),
            (tr("Controlla", "Check"), self.check_mine),
            (tr("Salva sul Polpo", "Save to the Polpo"), self.save_mine),
        )
        v.addLayout(row)
        self.mine_notes = label("", wrap=True, selectable=True)
        v.addWidget(self.mine_notes)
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
            (tr("Salva come CSV…", "Save as CSV…"), self.export_csv),
        )
        v.addLayout(row)
        v.addWidget(label(tr("Il rapporto contiene solo gli allarmi e i BSSID dei router: nessun indirizzo di dispositivi.", "The report only contains the alarms and router BSSIDs: no device addresses."), muted=True, wrap=True))
        return w

    def _air_card(self) -> Card:
        self.air = Card(tr("Prova la Sentinella (aria simulata)", "Try the Sentinel (simulated air)"))
        self.air.body.addWidget(
            label(
                tr(
                    "Solo con il Polpo virtuale: fai succedere un attacco attorno a lui e guarda l'allarme che arriva. Tutto SIMULATO.",
                    "Only with the virtual Polpo: make an attack happen around it and watch the alarm arrive. All SIMULATED.",
                ),
                muted=True,
                wrap=True,
            )
        )
        row, _ = button_row(
            (tr("Disconnessioni forzate", "Forced disconnections"), lambda: self.simulate("deauth")),
            (tr("Rete gemella aperta", "Open twin network"), lambda: self.simulate("twin")),
            (tr("Imita una mia rete", "Imitate one of my networks"), lambda: self.simulate("impostor")),
            (tr("Reti finte a valanga", "Flood of fake networks"), lambda: self.simulate("beacon_flood")),
            (tr("Aria calma", "Calm air"), lambda: self.simulate("calm")),
        )
        self.air.body.addLayout(row)
        return self.air

    # ---------------- stato ----------------

    def virtual_device(self):
        """Il Polpo virtuale, se è quello collegato."""
        if not (self.connected and self.simulated):
            return None
        return getattr(self.ctx.devices, "virtual", None)

    def on_connection_changed(self) -> None:
        c = self.connected
        if not c and self.active:
            self.active = False
            self.state_line.setText(tr("Sentinella spenta: il Polpo non è collegato.", "Sentinel off: the Polpo is not connected."))
        for b in (self.b_start, self.b_stop, self.b_refresh):
            b.setEnabled(c)
        self.air.setVisible(self.virtual_device() is not None)
        self._update_timer()

    def _update_timer(self) -> None:
        if self.active and self.connected:
            if not self._timer.isActive():
                self._timer.start()
        else:
            self._timer.stop()

    def _poll(self) -> None:
        if self.active and self.connected:
            self.bridge.watch(self.ctx.devices.request("wids.state"), self._apply_state, lambda _e: None)

    # ---------------- accensione ----------------

    def start(self) -> None:
        if not self.need_polpo():
            return
        chosen = int(self.channel.currentData())
        try:
            args = wids.argomenti_avvio(chosen, self.mine if self.mine_loaded else None)
        except wids.ArgomentoNonValido as e:
            self.say(str(e), True)
            return

        def started(d: dict) -> None:
            self.active, self.chosen = True, int(d.get("channel", chosen))
            what = tr("tutti i canali", "all channels") if self.chosen == 0 else tr("il canale {c}", "channel {c}", c=self.chosen)
            text = tr("Sentinella accesa: ascolta {w}.", "Sentinel on: listening to {w}.", w=what)
            if "mine" in args:
                text += " " + tr("Le mie reti: {m}.", "My networks: {m}.", m=wids.testo_mie_reti(args["mine"]))
            self.say(text + sim_suffix(self.simulated))
            self.state_line.setText(tr("Accesa · aspetto le prime trame…", "On · waiting for the first frames…") + sim_suffix(self.simulated))
            self.ctx.activity.add("wifi", text, "info", self.simulated)
            self._update_timer()

        def checked(d: dict) -> None:
            st = wids.stato(d, self.simulated)
            if st["active"]:  # accesa dall'app sul Polpo, o da un'altra sessione: si continua con quella
                self.active = True
                self._apply_state(d)
                self.say(tr("La Sentinella era già accesa sul Polpo: mostro i suoi allarmi.", "The Sentinel was already on on the Polpo: showing its alarms.") + sim_suffix(self.simulated))
                self._update_timer()
                return
            self.say(tr("Accendo la Sentinella…", "Turning the Sentinel on…"))
            self.req("wids.start", args, started, timeout=10.0)

        self.req("wids.state", None, checked)

    def stop(self) -> None:
        def checked(d: dict) -> None:
            self._apply_state(d)
            if self.active:  # accesa dall'app sul Polpo: Polpo Link non la spegne
                self.say(tr("La Sentinella è stata accesa sullo schermo del Polpo: spegnila dal Polpo.", "The Sentinel was turned on from the Polpo screen: turn it off on the Polpo."), True)
                return
            self.say(tr("Sentinella spenta. {s}", "Sentinel off. {s}", s=wids.riassunto_allarmi(self.alarms)))
            self.ctx.activity.add("wifi", tr("Sentinella spenta", "Sentinel off"), "info", self.simulated)

        self.req("wids.stop", None, lambda _d: self.req("wids.state", None, checked))

    def refresh(self) -> None:
        self.req("wids.state", None, lambda d: (self._apply_state(d), self.say(tr("Aggiornato.", "Refreshed.") + sim_suffix(self.simulated))))

    def _apply_state(self, d: dict) -> None:
        st = wids.stato(d, self.simulated)
        self.active = st["active"]
        self._update_timer()
        self.current = st["channel"]
        self.networks = wids.ordina_reti(st["networks"])
        _fill(self.net_table, wids.righe_reti(st["networks"], language()))
        self.channels = st["channels"]
        self._show_channels()
        before = self.alarms
        self.alarms = wids.unisci_allarmi(self.alarms, st["alarms"])
        if len(self.alarms) != len(before) or (self.alarms and self.alarms[-1] is not before[-1]):
            self._show_alarms()  # solo se c'è un allarme nuovo: la riga scelta e il suo consiglio restano
        if self.active:
            s = {"frames": st["frames"], "networks": len(st["networks"]), "channel": st["channel"]}
            self.state_line.setText(tr("Accesa · ", "On · ") + wids.testo_statistiche(s, self.chosen, language()) + sim_suffix(self.simulated))
        else:
            self.state_line.setText(tr("Sentinella spenta.", "Sentinel off.") + sim_suffix(self.simulated))

    def _show_channels(self) -> None:
        _fill(self.chan_table, wids.righe_canali(self.channels, self.current))
        self.chart.set_data(self.channels, self.current)
        self.suggest.setText(wids.testo_canale_consigliato(wids.canale_consigliato(self.channels), language()))

    # ---------------- eventi ----------------

    def _on_alarm(self, data: dict, simulated: bool) -> None:
        a = wids.allarme(data, simulated)
        key = wids.chiave_allarme(a)
        if any(wids.chiave_allarme(x) == key for x in self.alarms):
            return
        self.alarms = wids.unisci_allarmi(self.alarms, [a])
        self._show_alarms()
        text = wids.testo_allarme(a, language())
        self.ctx.activity.add("wifi", text, "avviso", simulated)
        self.ctx.notifications.push(tr("Sentinella Wi-Fi", "Wi-Fi Sentinel"), wids.descrizione(a, language()) + sim_suffix(simulated), "avviso")
        self.say(text)

    def _on_stats(self, data: dict, simulated: bool) -> None:
        s = wids.statistiche(data)
        self.active = True
        self.current = s["channel"]
        self._update_timer()
        self.state_line.setText(tr("Accesa · ", "On · ") + wids.testo_statistiche(s, self.chosen, language()) + sim_suffix(simulated))

    def _show_alarms(self) -> None:
        rows = [wids.riga_allarme(a, language()) for a in reversed(self.alarms)]  # le più recenti in alto
        for row, a in zip(rows, reversed(self.alarms), strict=True):
            if a["simulated"]:
                row[2] += sim_suffix(True)
        _fill(self.alarm_table, rows)
        self.summary.setText(wids.riassunto_allarmi(self.alarms))
        self.advice.setText("")
        self._update_report()

    def _selected_alarm(self) -> dict[str, Any] | None:
        rows = self.alarm_table.selectionModel().selectedRows()
        if not rows:
            return None
        return list(reversed(self.alarms))[rows[0].row()]

    def _show_advice(self) -> None:
        a = self._selected_alarm()
        self.advice.setText(tr("Che cosa fare: ", "What to do: ") + wids.consiglio(a["type"], language()) if a else "")

    def clear_alarms(self) -> None:
        self.alarms = []
        self._show_alarms()

    # ---------------- le mie reti ----------------

    def _mine_from_table(self) -> list[dict[str, Any]]:
        out = []
        for r in range(self.mine_table.rowCount()):
            ssid = self.mine_table.item(r, 0).text() if self.mine_table.item(r, 0) else ""
            raw = self.mine_table.item(r, 1).text() if self.mine_table.item(r, 1) else ""
            if not ssid and not raw.strip():
                continue  # riga vuota
            out.append({"ssid": ssid, "bssids": [b for b in re.split(r"[,;\s]+", raw) if b]})
        return out

    def _show_mine(self, reti: list[dict[str, Any]], notes: list[str]) -> None:
        self.mine_table.setRowCount(len(reti))
        for r, net in enumerate(reti):
            self.mine_table.setItem(r, 0, QTableWidgetItem(net["ssid"]))
            self.mine_table.setItem(r, 1, QTableWidgetItem(", ".join(net["bssids"])))
        self.mine_notes.setText("\n".join(notes))
        self._update_report()

    def check_mine(self) -> bool:
        """Mette in ordine la tabella delle mie reti; False se c'era qualcosa da togliere (gli avvisi lo dicono)."""
        res = wids.normalizza_mie_reti(self._mine_from_table())
        self.mine, self.mine_loaded = res["reti"], True
        notes = res["avvisi"] or [tr("Tutto a posto: {m}.", "All good: {m}.", m=wids.testo_mie_reti(self.mine))]
        self._show_mine(self.mine, notes)
        return not res["avvisi"]

    def add_mine_row(self) -> None:
        self.mine_table.insertRow(self.mine_table.rowCount())
        self.mine_table.setCurrentCell(self.mine_table.rowCount() - 1, 0)

    def remove_mine_row(self) -> None:
        r = self.mine_table.currentRow()
        if r < 0:
            self.say(tr("Seleziona una rete da togliere.", "Select a network to remove."), True)
            return
        self.mine_table.removeRow(r)

    def add_selected_network(self) -> None:
        rows = self.net_table.selectionModel().selectedRows()
        if not rows:
            self.say(tr("Seleziona una rete tua nella tabella.", "Select one of your networks in the table."), True)
            return
        n = self.networks[rows[0].row()]
        try:
            self.mine = wids.aggiungi_rete(wids.normalizza_mie_reti(self._mine_from_table())["reti"], n["ssid"], n["bssid"])
        except wids.MieRetiNonValide as e:
            self.say(str(e), True)
            return
        self.mine_loaded = True
        self._show_mine(self.mine, [tr("Aggiunta {n}: ricordati di salvarla sul Polpo.", "Added {n}: remember to save it to the Polpo.", n=wids.nome_rete(n["ssid"], n["bssid"]))])
        self.tabs.setCurrentIndex(3)

    def load_mine(self) -> None:
        def ok(data: bytes) -> None:
            try:
                res = wids.leggi_mie_reti(data)
            except wids.MieRetiNonValide as e:
                self.say(str(e), True)
                return
            self.mine, self.mine_loaded = res["reti"], True
            self._show_mine(self.mine, res["avvisi"])
            self.say(tr("Le mie reti: {m}.", "My networks: {m}.", m=wids.testo_mie_reti(self.mine)) + sim_suffix(self.simulated))

        def err(e: BaseException) -> None:
            if isinstance(e, LinkError) and e.code == "io_error":
                self.mine, self.mine_loaded = [], True
                self._show_mine([], [])
                self.say(tr("Sul Polpo non c'è ancora il file delle tue reti: aggiungile qui e salvale.", "There is no file of your networks on the Polpo yet: add them here and save them."))
            else:
                self.fail(e)

        self.job(lambda c: c.read_file(wids.PERCORSO_MIE_RETI), ok, err)

    def save_mine(self) -> None:
        self.check_mine()
        data = wids.scrivi_mie_reti(self.mine).encode("utf-8")

        def ok(_r) -> None:
            text = tr("Le mie reti salvate sul Polpo: {m}.", "My networks saved to the Polpo: {m}.", m=wids.testo_mie_reti(self.mine))
            if self.active:
                text += " " + tr("Valgono dalla prossima accensione della Sentinella.", "They apply from the next time the Sentinel is turned on.")
            self.say(text + sim_suffix(self.simulated))
            self.ctx.activity.add("wifi", text, "ok", self.simulated)

        def err(e: BaseException) -> None:
            if isinstance(e, LinkError) and e.code == "io_error":
                self.say(
                    tr(
                        "Non riesco a scrivere {p}: manca la cartella /polpo/wifi? La crea il firmware 0.7.0 o più recente.",
                        "Cannot write {p}: is the /polpo/wifi folder missing? Firmware 0.7.0 or later creates it.",
                        p=wids.PERCORSO_MIE_RETI,
                    ),
                    True,
                )
            else:
                self.fail(e)

        self.job(lambda c: c.write_file(wids.PERCORSO_MIE_RETI, data), ok, err)

    # ---------------- rapporto ----------------

    def report_text(self) -> str:
        firmware = str((self.ctx.devices.info or {}).get("firmware", "")) if self.connected else ""
        return wids.testo_rapporto(self.alarms, creato=time.strftime("%d/%m/%Y %H:%M"), firmware=firmware, mie_reti=self.mine if self.mine_loaded else None)

    def _update_report(self) -> None:
        self.report_view.setPlainText(self.report_text())

    def _origin(self) -> str:
        return "simulato" if any(a["simulated"] for a in self.alarms) or (self.connected and self.simulated) else "reale"

    def save_report(self) -> None:
        name = wids.nome_file_rapporto(time.strftime("%Y%m%d-%H%M"))
        meta = {"tipo": "sentinella-wifi", "allarmi": len(self.alarms)}
        self.ctx.vault.put("diagnostica", name, self.report_text().encode("utf-8"), origin=self._origin(), meta=meta)
        self.ctx.bus.publish("vault.changed")
        self.say(tr("Rapporto salvato nella cassaforte: {n}", "Report saved in the vault: {n}", n=name))
        self.ctx.activity.add("wifi", tr("Rapporto della Sentinella salvato ({n})", "Sentinel report saved ({n})", n=name), "ok", self._origin() == "simulato")

    def _export(self, text: str, ext: str, filt: str, dest: str | None) -> bool:
        if dest is None:
            dest, _ = QFileDialog.getSaveFileName(self, tr("Salva il rapporto", "Save the report"), wids.nome_file_rapporto(time.strftime("%Y%m%d-%H%M"), ext), filt)
            if not dest:
                return False
        Path(dest).write_text(text, encoding="utf-8", newline="")
        self.say(tr("Salvato (non cifrato): {d}", "Saved (not encrypted): {d}", d=dest))
        return True

    def export_text(self, dest: str | None = None) -> bool:
        return self._export(self.report_text(), "txt", tr("Testo (*.txt)", "Text (*.txt)"), dest)

    def export_csv(self, dest: str | None = None) -> bool:
        return self._export(wids.csv_allarmi(self.alarms), "csv", "CSV (*.csv)", dest)

    # ---------------- aria simulata ----------------

    def simulate(self, kind: str) -> None:
        dev = self.virtual_device()
        if dev is None:
            self.say(tr("Gli attacchi di prova si fanno solo con il Polpo virtuale.", "Test attacks only work with the virtual Polpo."), True)
            return
        if dev.wids_attack(kind) == "no_mine":
            self.say(
                tr(
                    "Per imitare una tua rete il Polpo virtuale deve conoscerne una: aggiungila in «Le mie reti», salvala e riaccendi la Sentinella.",
                    "To imitate one of your networks the virtual Polpo must know one: add it in “My networks”, save it and turn the Sentinel on again.",
                ),
                True,
            )
            return
        what = {
            "deauth": tr("qualcuno manda disconnessioni forzate a «Rete simulata - casa»", "someone sends forced disconnections to “Rete simulata - casa”"),
            "twin": tr("compare una copia aperta di «Rete simulata - casa»", "an open copy of “Rete simulata - casa” appears"),
            "impostor": tr("un router sconosciuto trasmette il nome di una tua rete", "an unknown router broadcasts the name of one of your networks"),
            "beacon_flood": tr("compaiono 40 reti finte tutte insieme", "40 fake networks appear at once"),
            "calm": tr("l'aria torna calma", "the air is calm again"),
        }[kind]
        hint = "" if self.active or kind == "calm" else " " + tr("Accendi la Sentinella per sentirlo.", "Turn the Sentinel on to hear it.")
        self.say(tr("Aria simulata: {w}.", "Simulated air: {w}.", w=what) + hint + sim_suffix(True))
