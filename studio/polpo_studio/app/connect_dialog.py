"""Scelta del collegamento con il Polpo: porta USB oppure Bluetooth (Polpo Link via Bluetooth, firmware 0.6.0+)."""

from __future__ import annotations

import sys
from collections.abc import Callable
from concurrent.futures import Future

from PySide6.QtCore import Qt, Signal
from PySide6.QtWidgets import (
    QDialog,
    QDialogButtonBox,
    QHBoxLayout,
    QListWidget,
    QListWidgetItem,
    QPushButton,
    QTabWidget,
    QVBoxLayout,
    QWidget,
)

from ..core.i18n import tr
from ..devices.serial_ports import list_ports
from .widgets import label

SEARCH_SECONDS = 5.0
TAB_USB, TAB_BLE = 0, 1
BLE_ROLE = Qt.ItemDataRole.UserRole


def _rich(text: str):
    lb = label(text.replace("\n", "<br>"), wrap=True)
    lb.setTextFormat(Qt.TextFormat.RichText)
    return lb


class ConnectDialog(QDialog):
    """``via`` sceglie la scheda iniziale ("usb" o "ble"); ``search_ble(secondi)`` restituisce un ``Future`` con i
    Polpo vicini (vedi :meth:`DeviceManager.search_ble`). Dopo ``exec()``: :meth:`selected_via`,
    :meth:`selected_port` oppure :meth:`selected_ble`."""

    _found = Signal(object)  # Future concluso della ricerca Bluetooth, dal thread di lavoro

    def __init__(
        self,
        parent=None,
        last_port: str = "",
        *,
        via: str = "usb",
        last_ble: tuple[str, str] = ("", ""),
        search_ble: Callable[[float], Future] | None = None,
    ) -> None:
        super().__init__(parent)
        self.setWindowTitle(tr("Collega il Polpo", "Connect the Polpo"))
        self.setMinimumWidth(600)
        self.last_port = last_port
        self.last_ble = last_ble
        self._search = search_ble
        self._searching = False
        self._found.connect(self._search_done)
        lay = QVBoxLayout(self)
        lay.addWidget(label(tr("Collega il Polpo", "Connect the Polpo"), heading=2))
        self.tabs = QTabWidget()
        self.tabs.addTab(self._usb_tab(), tr("Cavo USB", "USB cable"))
        self.tabs.addTab(self._ble_tab(), tr("Bluetooth", "Bluetooth"))
        lay.addWidget(self.tabs, 1)
        self.buttons = QDialogButtonBox(QDialogButtonBox.StandardButton.Ok | QDialogButtonBox.StandardButton.Cancel)
        self.buttons.button(QDialogButtonBox.StandardButton.Ok).setText(tr("Collega", "Connect"))
        self.buttons.button(QDialogButtonBox.StandardButton.Cancel).setText(tr("Annulla", "Cancel"))
        self.buttons.accepted.connect(self.accept)
        self.buttons.rejected.connect(self.reject)
        lay.addWidget(self.buttons)
        self.refresh()
        self._fill_last_ble()
        self.tabs.currentChanged.connect(lambda _i: self._update_ok())
        self.tabs.setCurrentIndex(TAB_BLE if via == "ble" else TAB_USB)
        self._update_ok()

    # ---------------- USB ----------------

    def _usb_tab(self) -> QWidget:
        w = QWidget()
        lay = QVBoxLayout(w)
        steps = tr(
            "1. Accendi il Cardputer con il firmware Polpo.\n"
            "2. Collegalo con un cavo USB <i>dati</i> (alcuni cavi servono solo a ricaricare).\n"
            "3. Scegli la porta qui sotto e premi Collega.\n"
            "4. Sullo schermo del Polpo comparirà «Collegare al PC?»: premi Sì.",
            "1. Switch on the Cardputer running the Polpo firmware.\n"
            "2. Connect it with a USB <i>data</i> cable (some cables only charge).\n"
            "3. Pick the port below and press Connect.\n"
            "4. The Polpo screen will show “Connect to PC?”: press Yes.",
        )
        lay.addWidget(_rich(steps))
        self.list = QListWidget()
        self.list.itemDoubleClicked.connect(lambda _i: self.accept())
        self.list.currentRowChanged.connect(lambda _r: self._update_ok())
        lay.addWidget(self.list, 1)
        self.hint = label("", muted=True, wrap=True)
        lay.addWidget(self.hint)
        row = QHBoxLayout()
        refresh = QPushButton(tr("Aggiorna l'elenco", "Refresh list"))
        refresh.clicked.connect(self.refresh)
        row.addWidget(refresh)
        row.addStretch(1)
        lay.addLayout(row)
        return w

    def refresh(self) -> None:
        self.list.clear()
        ports = list_ports()
        for p in ports:
            extra = " · ".join(x for x in (p.chip, p.usb_id, p.manufacturer) if x)
            text = f"{p.device} — {p.description}" + (f"\n{extra}" if extra else "")
            if p.maybe_polpo:
                text += "\n" + tr("Scheda Espressif: potrebbe essere il Polpo", "Espressif board: may be the Polpo")
            it = QListWidgetItem(text)
            it.setData(Qt.ItemDataRole.UserRole, p.device)
            self.list.addItem(it)
            if p.device == self.last_port or (self.list.currentRow() < 0 and p.maybe_polpo):
                self.list.setCurrentItem(it)
        if ports and self.list.currentRow() < 0:
            self.list.setCurrentRow(0)
        if not ports:
            if sys.platform.startswith("linux"):
                extra = tr(" Su Linux controlla anche di essere nel gruppo «dialout».", " On Linux also check you are in the “dialout” group.")
            else:
                extra = ""
            self.hint.setText(
                tr(
                    "Nessuna porta seriale trovata. Controlla il cavo (deve essere un cavo dati) e che il Polpo sia acceso.",
                    "No serial port found. Check the cable (it must be a data cable) and that the Polpo is on.",
                )
                + extra
            )
        else:
            self.hint.setText(
                tr(
                    "Il Polpo si riconosce davvero solo quando risponde: se la porta è sbagliata, Polpo Studio te lo dirà.",
                    "The Polpo is only truly recognised when it answers: if the port is wrong, Polpo Studio will tell you.",
                )
            )
        self._update_ok()

    def selected_port(self) -> str:
        it = self.list.currentItem()
        return it.data(Qt.ItemDataRole.UserRole) if it else ""

    # ---------------- Bluetooth ----------------

    def _ble_tab(self) -> QWidget:
        w = QWidget()
        lay = QVBoxLayout(w)
        if sys.platform == "win32":
            where = tr(
                "<b>Impostazioni › Bluetooth e dispositivi › Aggiungi dispositivo › Bluetooth</b>",
                "<b>Settings › Bluetooth &amp; devices › Add device › Bluetooth</b>",
            )
        elif sys.platform == "darwin":
            where = tr("<b>Impostazioni di Sistema › Bluetooth</b>", "<b>System Settings › Bluetooth</b>")
        else:
            where = tr(
                "le <b>impostazioni Bluetooth</b> del desktop (oppure <code>bluetoothctl</code>: <code>scan on</code>, "
                "poi <code>pair</code> con l'indirizzo del Polpo)",
                "the desktop <b>Bluetooth settings</b> (or <code>bluetoothctl</code>: <code>scan on</code>, then "
                "<code>pair</code> with the Polpo's address)",
            )
        first = tr(
            "<b>La prima volta: abbina il computer al Polpo</b>\n"
            "1. Sul Polpo apri <b>Impostazioni › Polpo via Bluetooth</b> e accendi il Link via Bluetooth "
            "(serve il firmware 0.6.0 o più recente).\n"
            "2. Sempre lì scegli <b>Abbina un dispositivo</b>: per 60 secondi il Polpo accetta un nuovo abbinamento.\n"
            "3. Sul computer apri {where} e scegli <b>Polpo-XXXX</b>.\n"
            "4. Scrivi sul computer il <b>codice di 6 cifre</b> che compare sullo schermo del Polpo.",
            "<b>The first time: pair the computer with the Polpo</b>\n"
            "1. On the Polpo open <b>Settings › Polpo via Bluetooth</b> and switch the Bluetooth Link on "
            "(firmware 0.6.0 or later is needed).\n"
            "2. There, choose <b>Pair a device</b>: for 60 seconds the Polpo accepts a new pairing.\n"
            "3. On the computer open {where} and choose <b>Polpo-XXXX</b>.\n"
            "4. Type on the computer the <b>6-digit code</b> shown on the Polpo screen.",
            where=where,
        )
        lay.addWidget(_rich(first))
        every = tr(
            "<b>Poi, ogni volta</b>: premi «Cerca i Polpo vicini», scegli il tuo Polpo e premi Collega. Sullo schermo "
            "del Polpo accetta il collegamento.",
            "<b>Then, every time</b>: press “Search for nearby Polpos”, pick your Polpo and press Connect. Accept the "
            "connection on the Polpo screen.",
        )
        lay.addWidget(_rich(every))
        row = QHBoxLayout()
        self.ble_search_btn = QPushButton(tr("Cerca i Polpo vicini", "Search for nearby Polpos"))
        self.ble_search_btn.clicked.connect(self.search_ble)
        self.ble_search_btn.setEnabled(self._search is not None)
        row.addWidget(self.ble_search_btn)
        row.addStretch(1)
        lay.addLayout(row)
        self.ble_list = QListWidget()
        self.ble_list.itemDoubleClicked.connect(lambda _i: self.accept())
        self.ble_list.currentRowChanged.connect(lambda _r: self._update_ok())
        lay.addWidget(self.ble_list, 1)
        self.ble_hint = label("", muted=True, wrap=True)
        lay.addWidget(self.ble_hint)
        lay.addWidget(
            label(
                tr(
                    "Sperimentale: non ancora provato a fondo con il Polpo vero. L'aggiornamento del firmware si fa "
                    "solo con il cavo USB.",
                    "Experimental: not yet thoroughly tested with the real Polpo. Firmware updates need the USB cable.",
                ),
                muted=True,
                wrap=True,
            )
        )
        if self._search is None:
            self.ble_hint.setText(tr("Ricerca Bluetooth non disponibile.", "Bluetooth search not available."))
        return w

    def _fill_last_ble(self) -> None:
        address, name = self.last_ble
        if not address:
            return
        it = QListWidgetItem(
            tr("{n} — {a}\nUltimo Polpo usato via Bluetooth", "{n} — {a}\nLast Polpo used via Bluetooth", n=name or address, a=address)
        )
        it.setData(BLE_ROLE, (address, name))
        self.ble_list.addItem(it)
        self.ble_list.setCurrentItem(it)

    def search_ble(self) -> None:
        if self._search is None or self._searching:
            return
        self._searching = True
        self.ble_search_btn.setEnabled(False)
        self.ble_search_btn.setText(tr("Cerco…", "Searching…"))
        self.ble_hint.setText(
            tr("Cerco i Polpo vicini per {s} secondi…", "Searching for nearby Polpos for {s} seconds…", s=int(SEARCH_SECONDS))
        )
        try:
            fut = self._search(SEARCH_SECONDS)
        except Exception as e:  # noqa: BLE001 - mostrato all'utente
            fut = Future()
            fut.set_exception(e)

        def done(f: Future) -> None:
            try:
                self._found.emit(f)
            except RuntimeError:  # finestra già distrutta
                pass

        fut.add_done_callback(done)

    def _search_done(self, fut: Future) -> None:
        self._searching = False
        self.ble_search_btn.setEnabled(True)
        self.ble_search_btn.setText(tr("Cerca i Polpo vicini", "Search for nearby Polpos"))
        exc = fut.exception()
        if exc is not None:
            self.ble_hint.setText(str(exc))
            self._update_ok()
            return
        found = fut.result()
        previous = self.selected_ble()[0] or self.last_ble[0]
        self.ble_list.clear()
        for p in found:
            signal = tr("segnale {r} dBm", "signal {r} dBm", r=p.rssi) if p.rssi is not None else ""
            text = f"{p.name} — {p.address}" + (f"\n{signal}" if signal else "")
            if p.address == self.last_ble[0]:
                text += "\n" + tr("Ultimo Polpo usato via Bluetooth", "Last Polpo used via Bluetooth")
            it = QListWidgetItem(text)
            it.setData(BLE_ROLE, (p.address, p.name))
            self.ble_list.addItem(it)
            if p.address == previous:
                self.ble_list.setCurrentItem(it)
        if found and self.ble_list.currentRow() < 0:
            self.ble_list.setCurrentRow(0)
        if found:
            self.ble_hint.setText(
                tr(
                    "Scegli il tuo Polpo e premi Collega. Se il computer non è ancora abbinato, il collegamento non "
                    "riesce: segui prima i passi qui sopra.",
                    "Pick your Polpo and press Connect. If the computer is not paired yet the connection fails: "
                    "follow the steps above first.",
                )
            )
        else:
            self.ble_hint.setText(
                tr(
                    "Nessun Polpo trovato. Controlla che il Polpo sia acceso e vicino, che il Link via Bluetooth sia "
                    "acceso (Impostazioni › Polpo via Bluetooth) e che non sia collegato a un altro telefono o computer. "
                    "Se il sistema lo tiene collegato dopo l'abbinamento, scollegalo (senza dimenticarlo) dalle "
                    "impostazioni Bluetooth del computer e cerca di nuovo.",
                    "No Polpo found. Check that the Polpo is on and nearby, that the Bluetooth Link is on "
                    "(Settings › Polpo via Bluetooth) and that it is not connected to another phone or computer. "
                    "If the system keeps it connected after pairing, disconnect it (without forgetting it) in the "
                    "computer's Bluetooth settings and search again.",
                )
            )
        self._update_ok()

    def selected_ble(self) -> tuple[str, str]:
        it = self.ble_list.currentItem()
        data = it.data(BLE_ROLE) if it else None
        return tuple(data) if data else ("", "")

    # ---------------- comune ----------------

    def selected_via(self) -> str:
        return "ble" if self.tabs.currentIndex() == TAB_BLE else "usb"

    def _update_ok(self) -> None:
        ok = self.buttons.button(QDialogButtonBox.StandardButton.Ok)
        if self.selected_via() == "ble":
            ok.setEnabled(bool(self.selected_ble()[0]))
        else:
            ok.setEnabled(bool(self.selected_port()))
