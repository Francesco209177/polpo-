"""Polpo virtuale: un dispositivo SIMULATO che parla Polpo Link come il firmware vero.

Serve per provare Polpo Studio senza hardware e per i test. Tutto ciò che produce è segnato come
simulato: le reti Wi-Fi, i dispositivi Bluetooth, i codici radio, il tag NFC e la piccola rete di casa
(strumenti di rete della 0.8.0) sono inventati e si chiamano "simulato". La validazione delle richieste
è la stessa del firmware (file golden).
"""

from __future__ import annotations

import logging
import re
import time
from collections.abc import Callable
from pathlib import Path
from typing import Any

from ..protocols import link, ndef, rete, wids
from ..protocols.link import make_error, make_event, make_ok
from .firmware_sim import FirmwareSim, FirmwareSimUnavailable
from .scheduler import Handle, Scheduler

log = logging.getLogger(__name__)

BOARD = "Polpo virtuale (SIMULATO)"
FIRMWARE = "0.8.0-virtuale"
RF_BUDGET_LIMIT_MS = 288_000  # 8% di un'ora, come il firmware
IR_PROTOCOLS = (
    "NEC", "NECext", "NEC42", "NEC42ext", "Samsung32", "RC5", "RC5X", "RC6",
    "SIRC", "SIRC15", "SIRC20", "Kaseikyo", "RCA", "Pioneer",
)  # fmt: skip
I2C_NAMES = {0x28: "M5 RFID2 (WS1850S)"}

# Tag simulato: NTAG215 con un link di esempio.
_TAG_UID = bytes.fromhex("04A1B2C3D4E580")
_TAG_VERSION = bytes.fromhex("0004040201001103")
_TAG_PAGES = 135
_TAG_USER_FIRST, _TAG_USER_LAST = 4, 129

ConfirmHandler = Callable[[str, str, Callable[[bool], None]], None]


def _default_seed_dir() -> Path:
    return Path(__file__).resolve().parent.parent / "resources" / "virtual_sd"


def _uint(a: dict[str, Any], key: str, default: int) -> int:
    """Come ``a["key"] | default`` in ArduinoJson: un intero non negativo oppure il valore predefinito."""
    v = a.get(key)
    return v if isinstance(v, int) and not isinstance(v, bool) and v >= 0 else default


def _rc_airtime_ms(bits: int, pulse_us: int, repeats: int) -> int:
    # Protocollo 1 di rc-switch: sincronismo 1+31, bit da 4 impulsi (stima del firmware).
    return max(1, ((4 * bits + 32) * pulse_us * repeats) // 1000)


class VirtualPolpo:
    def __init__(
        self,
        *,
        time_scale: float = 1.0,
        latency: float = 0.01,
        session_timeout: float = 120.0,
        confirm_timeout: float = 20.0,
        auto_confirm: bool = True,
        auto_confirm_delay: float = 0.8,
        confirm_handler: ConfirmHandler | None = None,
        seed_dir: Path | None = None,
        sd_present: bool = True,
        rfid2: bool = True,
        tag_present: bool = True,
        firmware_wasm: Path | None = None,
    ) -> None:
        self.time_scale = time_scale
        self.latency = latency
        self.session_timeout = session_timeout
        self.confirm_timeout = confirm_timeout
        self.auto_confirm = auto_confirm
        self.auto_confirm_delay = auto_confirm_delay
        self.confirm_handler = confirm_handler
        self.sd_present = sd_present
        self.rfid2 = rfid2
        self.tag_present = tag_present
        self.ir_repeats = 1
        self.rf_repeats = 4

        self._sched = Scheduler("polpo-virtuale")
        self._send: Callable[[bytes], None] | None = None
        self._framer = link.LineFramer()
        self._started = time.monotonic()
        self.session = False
        self.client_name = ""
        self.commands_done = 0
        self.last_cmd = ""
        self._last_rx = time.monotonic()
        self._pending: str | None = None  # "confirm", "wifi", "ble", "nfc_write"
        self._pending_token = 0
        self._streams: dict[str, Handle] = {}
        self._rf_raw_on = False
        self._budget: list[tuple[float, int]] = []
        self.files: dict[str, bytes] = {}
        self.dirs: set[str] = {"/polpo"}
        # Programmi PolpoScript: li esegue il firmware vero (firmware_sim), creato solo quando serve.
        self.firmware_wasm = firmware_wasm
        self.sim: FirmwareSim | None = None
        self._sim_error: str | None = None
        self._script_tick: Handle | None = None
        self.tag_pages = self._blank_tag()
        self._wids_reset()
        self._wids_active = False
        self._wids_extra: list[dict[str, Any]] = []  # reti comparse con gli attacchi simulati
        self._wids_bursts: list[dict[str, Any]] = []  # raffiche di disconnessioni in corso
        self._wids_tick: Handle | None = None
        # Rete (0.8.0): come nella memoria del Polpo vero, le password restano qui dentro e non escono mai.
        self._net_saved: list[dict[str, Any]] = []
        self._net_ssid = ""  # la rete a cui è collegato ("" = nessuna); resta collegato anche dopo «bye», come il Polpo
        self.profile = "tutto"  # il profilo della Home
        self._write_tag(ndef.wrap_tlv(ndef.uri_message("https://example.org/polpo-simulato")))
        if sd_present:
            self._seed(seed_dir or _default_seed_dir())
        self._tick = self._sched.call_later(1.0, self._housekeeping)

    # ---------------- collegamento ----------------

    def attach(self, send: Callable[[bytes], None]) -> None:
        """``send`` riceve ogni riga in uscita (senza ``\\n``)."""
        self._send = send

    def detach(self) -> None:
        self._send = None
        self._sched.call_soon(self._end_session_silent)

    def shutdown(self) -> None:
        self._send = None
        self._sched.stop()

    def feed(self, data: bytes) -> None:
        """Byte in arrivo dal PC (qualsiasi thread)."""
        self._sched.call_later(self.latency, lambda: self._on_bytes(data))

    def close_on_device(self) -> None:
        """Come premere Indietro sulla schermata "Collegato al PC"."""
        self._sched.call_soon(self._end_session)

    @property
    def busy(self) -> bool:
        return self._pending is not None

    # ---------------- interno ----------------

    def _t(self, seconds: float) -> float:
        return seconds * self.time_scale

    def _out(self, obj: dict[str, Any]) -> None:
        if self._send is not None:
            self._send(link.encode(obj))

    def _ok(self, rid: int, data: dict[str, Any] | None = None) -> None:
        self._out(make_ok(rid, data))

    def _err(self, rid: int, code: str, msg: str) -> None:
        self._out(make_error(rid, code, msg))

    def _emit(self, ev: str, data: dict[str, Any]) -> None:
        self._out(make_event(ev, data))

    def _on_bytes(self, data: bytes) -> None:
        for line in self._framer.feed(data):
            if line is None:
                self._err(0, "line_too_long", "riga oltre 2048 byte")
                continue
            self._last_rx = time.monotonic()
            resp, req = link.preprocess(line, self.session, self.busy)
            if resp is not None:
                self._out(resp)
            else:
                self._handle(req)

    def _housekeeping(self) -> None:
        if self.session and not self.busy and time.monotonic() - self._last_rx > self.session_timeout:
            self._end_session()
        self._tick = self._sched.call_later(min(1.0, self.session_timeout / 4), self._housekeeping)

    def _stop_streams(self) -> None:
        for h in self._streams.values():
            h.cancel()
        self._streams.clear()
        self._rf_raw_on = False
        self._wids_stop()  # senza collegamento non c'è nessuno a cui dare gli allarmi

    def _end_session(self) -> None:
        if not self.session:
            return
        self._script_close()  # chiudere il collegamento chiude anche il programma in corso (l'evento parte prima)
        self.session = False
        self._stop_streams()
        self._emit("link.closed", {"reason": "closed_on_device"})

    def _end_session_silent(self) -> None:
        self._script_close()
        self.session = False
        self._stop_streams()

    # ---------------- conferme sullo "schermo" ----------------

    def _ask(self, title: str, body: str, then: Callable[[bool], None]) -> None:
        self._pending = "confirm"
        self._pending_token += 1
        token = self._pending_token

        def resolve(yes: bool) -> None:
            if self._pending != "confirm" or self._pending_token != token:
                return  # già deciso (o scaduto)
            self._pending = None
            then(yes)

        def respond(yes: bool) -> None:
            self._sched.call_soon(lambda: resolve(bool(yes)))

        self._sched.call_later(self._t(self.confirm_timeout), lambda: resolve(False))
        if self.confirm_handler is not None:
            self.confirm_handler(title, body, respond)
        elif self.auto_confirm:
            self._sched.call_later(self._t(self.auto_confirm_delay), lambda: resolve(True))

    # ---------------- microSD simulata ----------------

    def _seed(self, root: Path) -> None:
        self.dirs.update(f"/polpo/{d}" for d in ("ir", "rf433", "nfc", "badusb", "logs", "script", "script/dati", "wifi"))  # come il firmware
        if not root.is_dir():
            return
        for p in sorted(root.rglob("*")):
            rel = "/" + p.relative_to(root).as_posix()
            if p.is_dir():
                self.dirs.add(rel)
            elif p.name != ".gitkeep":
                self.files[rel] = p.read_bytes()
                self.dirs.add(rel.rsplit("/", 1)[0])
        self.files["/polpo/rf433/presa_simulata.sub"] = (
            "Filetype: Flipper SubGhz Key File\nVersion: 1\nFrequency: 433920000\n"
            "Preset: FuriHalSubGhzPresetOok650Async\nProtocol: Princeton\nBit: 24\n"
            "Key: 00 00 00 00 00 51 5A 01\nTE: 350\n"
        ).encode()
        self.files["/polpo/rf433/fuori_banda_simulato.sub"] = (
            "Filetype: Flipper SubGhz Key File\nVersion: 1\nFrequency: 868350000\n"
            "Preset: FuriHalSubGhzPresetOok650Async\nProtocol: Princeton\nBit: 24\n"
            "Key: 00 00 00 00 00 12 34 56\nTE: 350\n"
        ).encode()
        self.dirs.add("/polpo/rf433")

    def _used_bytes(self) -> int:
        return sum(len(v) for v in self.files.values()) + 4096 * len(self.dirs)

    def _check_path(self, rid: int, args: dict[str, Any]) -> str | None:
        path = args.get("path", "")
        if not isinstance(path, str) or not link.valid_sd_path(path):
            self._err(rid, "bad_args", "percorso non valido (solo dentro /polpo)")
            return None
        if not self.sd_present:
            self._err(rid, "no_hardware", "microSD assente")
            return None
        return path

    def _fs_list(self, rid: int, args: dict[str, Any]) -> None:
        path = self._check_path(rid, args)
        if path is None:
            return
        if path not in self.dirs:
            return self._err(rid, "io_error", "cartella non leggibile")
        prefix = path.rstrip("/") + "/"
        entries = []
        for d in sorted(self.dirs):
            if d.startswith(prefix) and "/" not in d[len(prefix) :]:
                entries.append({"name": d[len(prefix) :], "dir": True, "size": 0})
        for f in sorted(self.files):
            if f.startswith(prefix) and "/" not in f[len(prefix) :]:
                entries.append({"name": f[len(prefix) :], "dir": False, "size": len(self.files[f])})
        self._ok(rid, {"path": path, "entries": entries})

    def _fs_read(self, rid: int, args: dict[str, Any]) -> None:
        path = self._check_path(rid, args)
        if path is None:
            return
        data = self.files.get(path)
        if data is None:
            return self._err(rid, "io_error", "file non trovato")
        offset = _uint(args, "offset", 0)
        length = min(_uint(args, "len", link.MAX_CHUNK), link.MAX_CHUNK)
        chunk = data[offset : offset + length] if offset < len(data) else b""
        self._ok(
            rid,
            {
                "size": len(data),
                "offset": offset,
                "data": link.b64encode(chunk),
                "crc32": link.crc32(chunk),
                "eof": offset + len(chunk) >= len(data),
            },
        )

    def _do_fs_write(self, rid: int, path: str, offset: int, data: bytes, final: bool) -> None:
        tmp = path + ".part"
        current = self.files.get(tmp, b"") if offset else b""
        if len(current) != offset:
            return self._err(rid, "bad_args", "offset non coerente: riparti da 0")
        if offset + len(data) > link.MAX_FILE_SIZE:
            self.files.pop(tmp, None)
            return self._err(rid, "too_large", "file oltre 256 KB")
        parent = path.rsplit("/", 1)[0]
        if parent not in self.dirs:
            return self._err(rid, "io_error", "scrittura non riuscita")
        self.files[tmp] = current + data
        if final:
            self.files[path] = self.files.pop(tmp)
        self._ok(rid, {"written": offset + len(data), "final": final})

    def _fs_write(self, rid: int, args: dict[str, Any]) -> None:
        path = self._check_path(rid, args)
        if path is None:
            return
        raw = args.get("data", "")
        data = link.b64decode(raw) if isinstance(raw, str) else None
        if data is None or len(data) > link.MAX_CHUNK:
            return self._err(rid, "bad_args", "dati base64 non validi o blocco troppo grande")
        if link.crc32(data) != _uint(args, "crc32", 0):
            return self._err(rid, "bad_args", "CRC32 diverso: blocco danneggiato")
        offset = _uint(args, "offset", 0)
        final = args.get("final") is True
        if offset == 0 and link.is_sensitive_path(path):
            body = f"Il PC vuole salvare uno script BadUSB:\n{path}\nAccetti?"

            def then(yes: bool) -> None:
                if not yes:
                    return self._err(rid, "denied", "rifiutato sul Polpo")
                self._do_fs_write(rid, path, 0, data, final)

            return self._ask("Script dal PC", body, then)
        self._do_fs_write(rid, path, offset, data, final)

    def _fs_delete(self, rid: int, args: dict[str, Any]) -> None:
        path = self._check_path(rid, args)
        if path is None:
            return
        if path in self.files:
            del self.files[path]
        elif path in self.dirs and path != "/polpo" and not any(
            x.startswith(path + "/") for x in list(self.files) + list(self.dirs)
        ):
            self.dirs.discard(path)
        else:
            return self._err(rid, "io_error", "file non trovato")
        self._ok(rid)

    # ---------------- informazioni ----------------

    def info(self) -> dict[str, Any]:
        return {
            "proto": link.PROTOCOL_VERSION,
            "firmware": FIRMWARE,
            "board": BOARD,
            "virtual": True,
            "battery": 80,
            "charging": False,
            "heap_free": 182_000,
            "uptime_s": int(time.monotonic() - self._started),
            "sd": {
                "ok": self.sd_present,
                "total": 8 * 1024**3 if self.sd_present else 0,
                "used": self._used_bytes() if self.sd_present else 0,
            },
            "modules": {
                "ir_tx": "simulated",
                "wifi": "simulated",
                "ble": "simulated",
                "usb_hid": "simulated",
                "rfid2": "simulated" if self.rfid2 else "missing",
                "rf433": "simulated",
                "ir_unit": "simulated",
            },
            "rf_budget": {"used_ms": self._budget_used(), "limit_ms": RF_BUDGET_LIMIT_MS},
            "level": 1,
            "layout": "IT",
        }

    def _budget_used(self) -> int:
        now = time.monotonic()
        self._budget = [(t, ms) for t, ms in self._budget if now - t < 3600]
        return sum(ms for _, ms in self._budget)

    # ---------------- NFC simulato ----------------

    def _blank_tag(self) -> bytearray:
        u = _TAG_UID
        mem = bytearray(_TAG_PAGES * 4)
        bcc0 = 0x88 ^ u[0] ^ u[1] ^ u[2]
        bcc1 = u[3] ^ u[4] ^ u[5] ^ u[6]
        mem[0:4] = bytes([u[0], u[1], u[2], bcc0])
        mem[4:8] = u[3:7]
        mem[8:12] = bytes([bcc1, 0x48, 0x00, 0x00])
        mem[12:16] = bytes([0xE1, 0x10, 0x3E, 0x00])
        return mem

    def _write_tag(self, tlv: bytes) -> bool:
        first, last = _TAG_USER_FIRST * 4, (_TAG_USER_LAST + 1) * 4
        if len(tlv) > last - first:
            return False
        self.tag_pages[first:last] = tlv + bytes(last - first - len(tlv))
        return True

    def _card(self) -> dict[str, Any]:
        return {
            "present": True,
            "uid": link.to_hex(_TAG_UID),
            "atqa": 0x0044,
            "sak": 0x00,
            "family": "NFC Type 2 (NTAG / MIFARE Ultralight)",
            "model": "NTAG215",
            "version": link.to_hex(_TAG_VERSION),
            "simulated": True,
        }

    # ---------------- smistamento ----------------

    def _handle(self, r: link.Request) -> None:
        rid, c, a = r.id, r.cmd, r.args
        self.last_cmd = c
        self.commands_done += 1
        if c == "hello":
            self.client_name = a.get("client") if isinstance(a.get("client"), str) else "Polpo Studio"
            if self.session:
                return self._ok(rid, self.info())

            def then(yes: bool) -> None:
                if not yes:
                    return self._err(rid, "denied", "collegamento rifiutato sul Polpo")
                self.session = True
                self._last_rx = time.monotonic()
                self._ok(rid, self.info())

            body = f'"{self.client_name}" chiede di controllare il Polpo via USB. Accetti?'
            return self._ask("Collegare al PC?", body, then)
        if c == "info":
            return self._ok(rid, self.info())
        if c == "bye":
            self._ok(rid)
            return self._end_session()
        if c == "diag":
            d = self.info()
            d["sd_test"] = self.sd_present
            d["i2c"] = [0x28] if self.rfid2 else []
            return self._ok(rid, d)
        if c == "fs.list":
            return self._fs_list(rid, a)
        if c == "fs.read":
            return self._fs_read(rid, a)
        if c == "fs.write":
            return self._fs_write(rid, a)
        if c == "fs.delete":
            return self._fs_delete(rid, a)
        if c == "ir.send":
            return self._ir_send(rid, a)
        if c == "ir.learn.start":
            self._start_stream("ir", 2.0, 4.0, self._ir_learned_samples())
            return self._ok(rid)
        if c == "ir.learn.stop":
            self._stop_stream("ir")
            return self._ok(rid)
        if c == "rf.rx.start":
            self._rf_raw_on = False
            self._start_stream("rf", 1.5, 3.0, self._rf_samples())
            return self._ok(rid)
        if c == "rf.rx.stop":
            self._stop_stream("rf")
            return self._ok(rid)
        if c == "rf.raw.start":
            self._stop_stream("rf")
            self._rf_raw_on = True
            return self._ok(rid)
        if c == "rf.raw.snapshot":
            if not self._rf_raw_on:
                return self._err(rid, "bad_args", "avvia prima rf.raw.start")
            return self._ok(rid, self._raw_snapshot())
        if c == "rf.raw.stop":
            self._rf_raw_on = False
            return self._ok(rid)
        if c == "rf.tx":
            return self._rf_tx(rid, a)
        if c == "nfc.read":
            if not self.rfid2:
                return self._err(rid, "no_hardware", "modulo RFID2 non trovato sulla porta Grove")
            if not self.tag_present:
                return self._ok(rid, {"present": False})
            d = self._card()
            d["pages"] = link.to_hex(bytes(self.tag_pages[: (_TAG_USER_LAST + 1) * 4]))
            return self._ok(rid, d)
        if c == "nfc.write_ndef":
            return self._nfc_write(rid, a)
        if c == "wifi.scan":
            if self._wids_active:  # come il firmware: una scansione farebbe saltare la radio da un canale all'altro
                return self._err(rid, "busy", "la Sentinella Wi-Fi sta ascoltando: fermala con wids.stop")
            self._pending = "wifi"
            self._sched.call_later(self._t(2.0), lambda: self._finish("wifi", rid, self._wifi_results()))
            return
        if c == "ble.scan":
            ms = min(_uint(a, "ms", 4000), 10000)
            self._pending = "ble"
            self._sched.call_later(self._t(ms / 1000), lambda: self._finish("ble", rid, self._ble_results()))
            return
        if c.startswith("wids."):
            return self._wids(rid, c, a)
        if c.startswith("net."):
            return self._net(rid, c, a)
        if c == "ui.profile":
            return self._ui_profile(rid, a)
        if c == "gpio.i2c_scan":
            devs = [{"addr": 0x28, "name": I2C_NAMES[0x28]}] if self.rfid2 else []
            return self._ok(rid, {"devices": devs})
        if c == "gpio.pins":
            return self._ok(rid, {"g1": 1, "g2": 1})
        if c.startswith("script."):
            return self._script(rid, c, a)
        self._err(rid, "unknown_cmd", "comando non gestito")

    def _finish(self, kind: str, rid: int, data: dict[str, Any]) -> None:
        if self._pending == kind:
            self._pending = None
            self._ok(rid, data)

    # ---------------- rete simulata (0.8.0) ----------------
    # Le reti che il Polpo virtuale «sente» (NET_AIR) e ciò che c'è dentro (NET_LAN): una casa con router, stampante,
    # TV e NAS; un bar con la rete aperta (non tua); un ufficio con un indirizzo non privato. Regole del contratto
    # (PROTOCOLLO_POLPO_LINK.md, «Rete e strumenti di rete»): dispositivi e porte solo sulla rete salvata come tua,
    # privata, nel /24 del Polpo; ping e DNS ovunque; Sentinella e collegamento non vanno insieme.

    def _net_saved_entry(self, ssid: str) -> dict[str, Any] | None:
        return next((n for n in self._net_saved if n["ssid"] == ssid), None)

    def _net_info(self) -> dict[str, Any]:
        air = NET_AIR.get(self._net_ssid) if self._net_ssid else None
        saved = self._net_saved_entry(self._net_ssid) if self._net_ssid else None
        if air is None or saved is None:
            return {
                "connected": False, "ssid": "", "bssid": "", "channel": 0, "rssi": 0, "ip": "", "mask": "", "gateway": "",
                "dns": [], "mac": NET_MAC, "mine": False, "simulated": True,
            }  # fmt: skip
        return {
            "connected": True, "ssid": self._net_ssid, "bssid": air["bssid"], "channel": air["channel"], "rssi": air["rssi"],
            "ip": air["ip"], "mask": air["mask"], "gateway": air["gateway"], "dns": list(air["dns"]), "mac": NET_MAC,
            "mine": saved["mine"], "simulated": True,
        }  # fmt: skip

    def _net_lan(self) -> list[dict[str, Any]]:
        air = NET_AIR.get(self._net_ssid)
        return NET_LAN.get(air["ip"].rsplit(".", 1)[0], []) if air else []

    def _net_denied(self, rid: int, ip: str | None = None) -> bool:
        """Le regole di net.discover e net.ports: True (e l'errore già inviato) se il Polpo deve rifiutare."""
        info = self._net_info()
        # gli stessi motivi del firmware (polpo_core, rete/indirizzi.cpp)
        if not info["connected"]:
            self._err(rid, "denied", "il Polpo non è collegato a una rete Wi-Fi")
        elif not info["mine"]:
            self._err(rid, "denied", f'la rete "{info["ssid"]}" non è salvata come tua: dispositivi e porte si guardano solo sulla tua rete')
        elif not rete.ip_privato(info["ip"]):
            self._err(rid, "denied", f"l'indirizzo del Polpo ({info['ip']}) non è privato: dispositivi e porte si guardano solo in una rete privata")
        elif ip is not None and not rete.ip_privato(ip):
            self._err(rid, "denied", f"{ip} è un indirizzo pubblico: le porte si guardano solo nella tua rete privata")
        elif ip is not None and ip == info["ip"]:
            self._err(rid, "denied", f"{ip} è il Polpo stesso")
        elif ip is not None and not rete.stesso_24(ip, info["ip"]):
            base = info["ip"].rsplit(".", 1)[0]
            self._err(rid, "denied", f"{ip} è fuori dalla parte di rete permessa ({base}.1 – {base}.254)")
        else:
            return False
        return True

    def _net_later(self, rid: int, seconds: float, data: dict[str, Any]) -> None:
        self._pending = "net"
        self._sched.call_later(self._t(seconds), lambda: self._finish("net", rid, data))

    def _net_fail_later(self, rid: int, seconds: float, code: str, msg: str) -> None:
        def done() -> None:
            if self._pending == "net":
                self._pending = None
                self._err(rid, code, msg)

        self._pending = "net"
        self._sched.call_later(self._t(seconds), done)

    def _net_resolve(self, name: str) -> list[str]:
        if name in NET_DNS:
            return list(NET_DNS[name])
        if name.endswith(".local"):  # i nomi mDNS dei dispositivi della rete a cui è collegato
            return [d["ip"] for d in self._net_lan() if d["name"] and d["name"].lower() + ".local" == name]
        return []

    def _net_ping_replies(self, ip: str, count: int) -> list[dict[str, Any]]:
        lan = {d["ip"]: d for d in self._net_lan()}
        info = self._net_info()
        if ip in lan:
            base: int | None = lan[ip]["ms"]
        elif rete.ip_privato(ip) or ip == info["ip"]:
            base = 1 if ip == info["ip"] else None  # un indirizzo privato dove non c'è nessuno non risponde
        else:
            base = 21  # «internet»
        replies = []
        for k in range(count):
            extra = NET_PING_JITTER[k % len(NET_PING_JITTER)]
            ms = None if base is None or extra is None else base + extra
            replies.append({"seq": k + 1, "ms": ms})
        return replies

    def _net(self, rid: int, c: str, a: dict[str, Any]) -> None:
        if c == "net.saved":
            return self._ok(rid, {"networks": [{"ssid": n["ssid"], "mine": n["mine"]} for n in self._net_saved], "simulated": True})
        if c == "net.save":
            ssid, password, mine = a.get("ssid"), a.get("password", ""), a.get("mine", False)
            if rete.errore_ssid(ssid) is not None:
                return self._err(rid, "bad_args", "ssid: un nome da 1 a 32 byte, senza caratteri di controllo")
            if rete.errore_password(password) is not None:  # il messaggio non ripete mai la password
                return self._err(rid, "bad_args", "password: da 8 a 63 caratteri, oppure vuota per una rete aperta")
            if not isinstance(mine, bool):
                return self._err(rid, "bad_args", "mine: vero o falso")
            if self._net_saved_entry(ssid) is None and len(self._net_saved) >= rete.MAX_RETI:
                return self._err(rid, "too_large", "al massimo 8 reti salvate: dimenticane una")

            def then(yes: bool) -> None:
                if not yes:
                    return self._err(rid, "denied", "rifiutato sul Polpo")
                entry = {"ssid": ssid, "password": password, "mine": mine}
                old = self._net_saved_entry(ssid)
                if old is None:
                    self._net_saved.append(entry)
                else:
                    old.update(entry)
                self._ok(rid, {"ssid": ssid, "mine": mine, "simulated": True})

            body = f"Il PC chiede di salvare la rete «{ssid}»{' come TUA' if mine else ''}.\nLa password resta nel Polpo."
            return self._ask("Salvare la rete?", body, then)
        if c == "net.forget":
            ssid = a.get("ssid")
            if not isinstance(ssid, str) or self._net_saved_entry(ssid) is None:
                return self._err(rid, "io_error", "rete non salvata sul Polpo")
            if self._net_ssid == ssid:
                self._net_ssid = ""
            self._net_saved = [n for n in self._net_saved if n["ssid"] != ssid]
            return self._ok(rid)
        if c == "net.connect":
            ssid = a.get("ssid")
            saved = self._net_saved_entry(ssid) if isinstance(ssid, str) else None
            if saved is None:
                return self._err(rid, "io_error", "rete non salvata sul Polpo")
            if self._wids_active:
                return self._err(rid, "busy", "la Sentinella Wi-Fi sta ascoltando: spegnila prima di collegarti a una rete")
            air = NET_AIR.get(ssid)
            if air is None:
                self._net_ssid = ""
                return self._net_fail_later(rid, 1.5, "io_error", "rete assente: non si sente")
            if air["password"] != saved["password"]:
                self._net_ssid = ""
                return self._net_fail_later(rid, 1.5, "io_error", "password sbagliata")
            self._net_ssid = ssid
            return self._net_later(rid, 1.5, self._net_info())
        if c == "net.disconnect":
            self._net_ssid = ""
            return self._ok(rid)
        if c == "net.info":
            return self._ok(rid, self._net_info())
        if c == "net.discover":
            if self._net_denied(rid):
                return
            devs = [{"ip": d["ip"], "mac": d["mac"], "name": d["name"], "services": list(d["services"])} for d in self._net_lan()]
            return self._net_later(rid, 3.0, {"devices": devs, "simulated": True})
        if c == "net.ports":
            raw = a.get("ip")
            ip = rete.normalizza_ipv4(raw) if isinstance(raw, str) and raw == raw.strip() else None
            if ip is None:
                return self._err(rid, "bad_args", "ip: un indirizzo IPv4 come 192.168.1.20")
            if self._net_denied(rid, ip):
                return
            dev = next((d for d in self._net_lan() if d["ip"] == ip), None)
            ports = [{"port": p, "service": NET_PORT_NAMES[p]} for p in (dev["ports"] if dev else [])]
            return self._net_later(rid, 2.0, {"ip": ip, "open": ports, "simulated": True})
        if c == "net.ping":
            host, count = a.get("host"), a.get("count", 4)
            if not isinstance(host, str) or rete.normalizza_host(host) is None:
                return self._err(rid, "bad_args", "host: un indirizzo IP o un nome")
            if isinstance(count, bool) or not isinstance(count, int) or not rete.MIN_PING <= count <= rete.MAX_PING:
                return self._err(rid, "bad_args", "count: da 1 a 10")
            if not self._net_info()["connected"]:
                return self._err(rid, "io_error", "il Polpo non è collegato a una rete Wi-Fi")
            name = rete.normalizza_host(host) or ""
            ip = rete.normalizza_ipv4(name) or next(iter(self._net_resolve(name)), None)
            if ip is None:
                return self._net_fail_later(rid, 0.3, "io_error", "nome non trovato (DNS)")
            replies = self._net_ping_replies(ip, count)
            times = [r["ms"] for r in replies if r["ms"] is not None]
            data = {
                "ip": ip, "replies": replies, "lost": count - len(times), "min": min(times) if times else None,
                "avg": round(sum(times) / len(times)) if times else None, "max": max(times) if times else None, "simulated": True,
            }  # fmt: skip
            return self._net_later(rid, 0.25 * count, data)
        if c == "net.dns":
            name = rete.normalizza_host(a.get("name")) if isinstance(a.get("name"), str) else None
            if name is None or rete.normalizza_ipv4(name) is not None:
                return self._err(rid, "bad_args", "name: un nome come esempio.it")
            if not self._net_info()["connected"]:
                return self._err(rid, "io_error", "il Polpo non è collegato a una rete Wi-Fi")
            found = self._net_resolve(name)
            if not found:
                return self._net_fail_later(rid, 0.3, "io_error", "nome non trovato (DNS)")
            return self._net_later(rid, 0.3, {"addresses": found, "simulated": True})
        self._err(rid, "unknown_cmd", "comando non gestito")

    def _ui_profile(self, rid: int, a: dict[str, Any]) -> None:
        if "profile" in a:
            p = a["profile"]
            if not isinstance(p, str) or p not in rete.PROFILI:
                return self._err(rid, "bad_args", "profile: tutto, radio, rete o casa")
            self.profile = p
        self._ok(rid, {"profile": self.profile, "profiles": list(rete.PROFILI)})

    @property
    def net_connected_ssid(self) -> str:
        """La rete a cui è collegato il Polpo virtuale ("" se nessuna): per Polpo Studio e per i test."""
        return self._net_ssid


    # ---------------- script (PolpoScript) ----------------
    # A eseguirli è il firmware vero (firmware_sim): qui si fa da tramite, con le stesse risposte del dispositivo.

    def _script_sim(self, rid: int) -> FirmwareSim | None:
        if self.sim is None and self._sim_error is None:
            try:
                sim = FirmwareSim(self.firmware_wasm)
                sim.start()
                sim.advance(300)
                sim.events()
                self.sim = sim
            except FirmwareSimUnavailable as e:
                self._sim_error = str(e)
            except Exception as e:  # la parte nativa di wasmtime può non caricarsi
                log.exception("firmware simulato non avviato")
                self._sim_error = f"il firmware simulato non parte ({e})"
        if self.sim is None:
            self._err(rid, "unsupported", f"il Polpo virtuale non può eseguire gli script: {self._sim_error}")
        return self.sim

    def _script_path(self, rid: int, a: dict[str, Any]) -> str | None:
        path = a.get("file") if isinstance(a.get("file"), str) else ""
        folder = "/polpo/script/"
        if not (link.valid_sd_path(path) and path.startswith(folder) and path.endswith(".polpo") and len(path) > len(folder) + 6):
            self._err(rid, "bad_args", "serve un file .polpo dentro /polpo/script")
            return None
        if not self.sd_present:
            self._err(rid, "no_hardware", "microSD assente")
            return None
        if path not in self.files:
            self._err(rid, "io_error", "file non trovato")
            return None
        return path

    def _script_copy(self, sim: FirmwareSim, path: str) -> bool:
        """Copia il programma dalla microSD del Polpo virtuale a quella del firmware simulato."""
        try:
            text = self.files[path].decode("utf-8")
        except UnicodeDecodeError:
            return False
        return bool(sim.script({"cmd": "scrivi", "file": path, "testo": text}).get("ok"))

    def _script_state(self, with_vars: bool = False) -> dict[str, Any]:
        s = self.sim.script({"cmd": "stato"}) if self.sim else {}
        paused = s.get("stato") == "paused"
        return {
            "state": s.get("stato", "none"),
            "line": s.get("riga", 0),
            "file": s.get("file", ""),
            "error": s.get("errore", ""),
            "vars": [{"name": v["nome"], "value": v["valore"], "local": bool(v["locale"])} for v in (s.get("variabili") or [])[:48]]
            if with_vars and paused else [],
            "stack": [{"function": p["funzione"], "line": p["riga"]} for p in s.get("pila") or []] if with_vars and paused else [],
        }  # fmt: skip

    def _script_pump(self) -> None:
        """Fa passare il tempo del firmware simulato e inoltra al PC ciò che il programma ha fatto."""
        self._script_tick = None
        sim = self.sim
        if sim is None:
            return
        sim.advance(20)
        for e in sim.events():
            kind = e.get("tipo", "")
            if kind == "script.print":
                if self.session:
                    self._emit("script.print", {"text": str(e.get("testo", ""))[:512]})
            elif kind == "script.paused":
                if self.session:
                    self._emit("script.paused", {"line": e.get("riga", 0)})
            elif kind == "script.end":
                data: dict[str, Any] = {"line": e.get("riga", 0), "error": e.get("testo", "")}
                if e.get("fermato"):
                    data["stopped"] = True
                if self.session:
                    self._emit("script.end", data)
        # finché il programma può ancora fare qualcosa, il tempo continua a passare
        if sim.script({"cmd": "stato"}).get("stato") in ("running", "waiting", "paused"):
            self._script_tick = self._sched.call_later(self._t(0.02), self._script_pump)

    def _script_wake(self) -> None:
        if self._script_tick is None:
            self._script_tick = self._sched.call_soon(self._script_pump)

    # Per Polpo Studio: lo schermo e i tasti del firmware simulato, come se si avesse il Polpo in mano.

    def script_screen(self) -> bytes | None:
        """Lo schermo del Polpo virtuale (RGB565, byte più significativo per primo), se il firmware simulato è attivo."""
        sim = self.sim
        return sim.screen_rgb565() if sim is not None else None

    def script_screen_hash(self) -> int | None:
        sim = self.sim
        return sim.screen_hash() if sim is not None else None

    def script_key(self, name: str, down: bool) -> None:
        sim = self.sim
        if sim is not None and sim.key(name, down):
            self._sched.call_soon(self._script_wake)  # il tempo deve passare perché il firmware legga il tasto

    def script_g0(self) -> None:
        sim = self.sim
        if sim is not None:
            sim.g0()
            self._sched.call_soon(self._script_wake)

    def _script_close(self) -> None:
        if self.sim is not None and self.sim.script({"cmd": "stato"}).get("stato", "none") != "none":
            self.sim.script({"cmd": "ferma"})
            self._script_pump()

    def _script(self, rid: int, c: str, a: dict[str, Any]) -> None:
        if c == "script.check":
            path = self._script_path(rid, a)
            sim = self._script_sim(rid) if path else None
            if not path or sim is None:
                return
            if not self._script_copy(sim, path):
                return self._ok(rid, {"valid": False, "line": 0, "message": "c'è un carattere rovinato: il file dev'essere un testo semplice (UTF-8)"})
            r = sim.script({"cmd": "controlla", "file": path})
            return self._ok(rid, {"valid": bool(r.get("valido")), "line": r.get("riga", 0), "message": r.get("errore", "")})
        if c == "script.run":
            path = self._script_path(rid, a)
            sim = self._script_sim(rid) if path else None
            if not path or sim is None:
                return
            state = self._script_state()["state"]
            if state not in ("none", "done", "failed"):
                return self._err(rid, "busy", "c'è già un programma in esecuzione sul Polpo")
            paused = a.get("paused") is True
            name = path.rsplit("/", 1)[-1]

            def then(yes: bool) -> None:
                if not yes:
                    return self._err(rid, "denied", "rifiutato sul Polpo")
                sim.script({"cmd": "ferma"})  # uno già finito, rimasto sullo schermo, lascia il posto
                sim.advance(20)
                sim.events()
                if not self._script_copy(sim, path) or not sim.script({"cmd": "apri", "file": path, "passo": paused}).get("ok"):
                    return self._err(rid, "io_error", "il programma non parte")
                self._ok(rid)
                self._script_wake()

            return self._ask(
                "Eseguire lo script?",
                f"Il PC chiede di avviare {name}. Uno script disegna, suona e legge i tasti: non trasmette niente.",
                then,
            )
        if c == "script.state":
            return self._ok(rid, self._script_state(a.get("vars") is True))
        if self._script_state()["state"] == "none":
            return self._err(rid, "bad_args", "nessun programma aperto sul Polpo")
        sim = self.sim
        assert sim is not None
        if c == "script.stop":
            sim.script({"cmd": "ferma"})
        elif c == "script.pause":
            sim.script({"cmd": "pausa"})
        elif c == "script.resume":
            sim.script({"cmd": "riprendi"})
        elif c == "script.step":
            mode = a.get("mode", "into")
            if mode not in ("into", "over", "out"):
                return self._err(rid, "bad_args", "mode deve essere into, over o out")
            sim.script({"cmd": "passo", "modo": {"into": "entra", "over": "scavalca", "out": "esci"}[mode]})
        elif c == "script.breakpoints":
            lines = a.get("lines")
            if not isinstance(lines, list) or len(lines) > 32 or not all(isinstance(n, int) and not isinstance(n, bool) and 0 <= n <= 65535 for n in lines):
                return self._err(rid, "bad_args", "lines dev'essere un elenco di al massimo 32 righe")
            sim.script({"cmd": "soste", "righe": lines})
        else:
            return self._err(rid, "unknown_cmd", "comando non gestito")
        self._ok(rid)
        self._script_wake()

    # ---------------- infrarossi ----------------

    def _ir_send(self, rid: int, a: dict[str, Any]) -> None:
        if isinstance(a.get("file"), str):
            path, name = a["file"], a.get("name", "")
            if not link.valid_sd_path(path):
                return self._err(rid, "bad_args", "percorso non valido")
            data = self.files.get(path)
            if data is None:
                return self._err(rid, "io_error", "file .ir non leggibile")
            names = re.findall(r"^name:\s*(.+?)\s*$", data.decode("utf-8", "replace"), re.M)
            if name not in names:
                return self._err(rid, "bad_args", "tasto non trovato nel file")
        elif a.get("raw"):
            t = a.get("timings")
            if not isinstance(t, list) or not t or not all(isinstance(x, int) and 0 < x < 100_000 for x in t):
                return self._err(rid, "bad_args", "tempi RAW non validi")
        else:
            proto = a.get("protocol")
            if not isinstance(proto, str) or proto.lower() not in {p.lower() for p in IR_PROTOCOLS}:
                return self._err(rid, "bad_args", "protocollo IR sconosciuto")
        self._ok(rid)

    def _ir_learned_samples(self) -> list[tuple[str, dict[str, Any]]]:
        return [
            ("ir.learned", {"protocol": "NEC", "address": 4, "command": 8, "simulated": True}),
            ("ir.learned", {"protocol": "Samsung32", "address": 7, "command": 2, "simulated": True}),
            ("ir.learned", {"raw": True, "timings": [9000, 4500, 560, 560, 560, 1690, 560], "simulated": True}),
        ]

    # ---------------- radio ----------------

    def _rf_samples(self) -> list[tuple[str, dict[str, Any]]]:
        return [
            ("rf.code", {"protocol": 1, "bits": 24, "value": "0000000000515A01", "pulse_us": 350, "simulated": True}),
            ("rf.code", {"protocol": 1, "bits": 24, "value": "0000000000515A02", "pulse_us": 352, "simulated": True}),
        ]

    def _start_stream(self, key: str, first: float, every: float, samples: list[tuple[str, dict[str, Any]]]) -> None:
        self._stop_stream(key)
        state = {"i": 0}

        def step() -> None:
            if key not in self._streams or not self.session:
                return
            ev, data = samples[state["i"] % len(samples)]
            state["i"] += 1
            self._emit(ev, dict(data))
            self._streams[key] = self._sched.call_later(self._t(every), step)

        self._streams[key] = self._sched.call_later(self._t(first), step)

    def _stop_stream(self, key: str) -> None:
        h = self._streams.pop(key, None)
        if h:
            h.cancel()

    def _raw_snapshot(self) -> dict[str, Any]:
        bits = 0x515A01
        t: list[int] = []
        for _ in range(3):
            for i in range(23, -1, -1):
                t += [1050, -350] if (bits >> i) & 1 else [350, -1050]
            t += [350, -10850]
        return {
            "count": len(t),
            "timings": t[:300],
            "stats": {"short_us": 350, "long_us": 1050, "ratio": 3.0, "min_us": 350, "max_us": 10850},
            "simulated": True,
        }

    def _rf_tx(self, rid: int, a: dict[str, Any]) -> None:
        path = a.get("file", "")
        if not isinstance(path, str) or not link.valid_sd_path(path):
            return self._err(rid, "bad_args", "percorso non valido")
        data = self.files.get(path)
        if data is None:
            return self._err(rid, "io_error", "file .sub non leggibile")
        text = data.decode("utf-8", "replace")
        m = re.search(r"^Frequency:\s*(\d+)", text, re.M)
        if not m:
            return self._err(rid, "unsupported", "manca la riga Frequency")
        freq = int(m.group(1))
        if not 433_050_000 <= freq <= 434_790_000:
            return self._err(rid, "unsupported", "il modulo RF433T trasmette solo a 433,92 MHz")
        proto = re.search(r"^Protocol:\s*(\S+)", text, re.M)
        if not proto or proto.group(1) not in ("Princeton", "Polpo_RCSwitch", "RAW"):
            return self._err(rid, "unsupported", "protocollo non supportato (solo codici fissi Princeton o RAW)")
        bits_m = re.search(r"^Bit:\s*(\d+)", text, re.M)
        te_m = re.search(r"^TE:\s*(\d+)", text, re.M)
        cost = _rc_airtime_ms(int(bits_m.group(1)) if bits_m else 24, int(te_m.group(1)) if te_m else 350, self.rf_repeats)
        name = path.rsplit("/", 1)[-1]

        def then(yes: bool) -> None:
            if not yes:
                return self._err(rid, "denied", "rifiutato sul Polpo")
            self._stop_stream("rf")
            if self._budget_used() + cost > RF_BUDGET_LIMIT_MS:
                return self._err(rid, "budget", "limite orario di trasmissione raggiunto: riprova più tardi")
            self._budget.append((time.monotonic(), cost))
            self._ok(rid, {"budget_used_ms": self._budget_used(), "simulated": True})

        self._ask("Trasmettere?", f"Il PC chiede di trasmettere a 433,92 MHz:\n{name}\nSolo dispositivi tuoi.", then)

    # ---------------- NFC ----------------

    def _nfc_write(self, rid: int, a: dict[str, Any]) -> None:
        kind, value = a.get("kind", ""), a.get("value", "")
        if not isinstance(value, str) or not value or len(value.encode()) > 400:
            return self._err(rid, "bad_args", "contenuto vuoto o troppo lungo")
        if kind == "uri":
            msg = ndef.uri_message(value)
        elif kind == "text":
            lang = a.get("lang", "it")
            msg = ndef.text_message(value, lang if isinstance(lang, str) else "it")
        else:
            return self._err(rid, "bad_args", "kind deve essere uri o text")
        tlv = ndef.wrap_tlv(msg)

        def write() -> None:
            if self._pending != "nfc_write":
                return
            self._pending = None
            if not self.tag_present:
                return self._err(rid, "timeout", "nessun tag appoggiato entro 15 s")
            if not self._write_tag(tlv):
                return self._err(rid, "denied", "scrittura rifiutata: messaggio troppo grande per il tag")
            self._ok(rid, {"model": "NTAG215", "bytes": len(tlv), "uid": link.to_hex(_TAG_UID), "simulated": True})

        def then(yes: bool) -> None:
            if not yes:
                return self._err(rid, "denied", "rifiutato sul Polpo")
            if not self.rfid2:
                return self._err(rid, "no_hardware", "modulo RFID2 non trovato sulla porta Grove")
            self._pending = "nfc_write"
            self._sched.call_later(self._t(1.0 if self.tag_present else 15.0), write)

        self._ask("Scrivere un tag?", f"Il PC vuole scrivere su un tag NFC TUO:\n{value}", then)

    # ---------------- Wi-Fi e Bluetooth simulati ----------------

    def _wifi_results(self) -> dict[str, Any]:
        nets = [
            ("Rete simulata - casa", "02:00:00:00:10:01", -48, 6, 3),
            ("Rete simulata - ospiti", "02:00:00:00:10:02", -63, 11, 0),
            ("Rete simulata - ufficio", "02:00:00:00:10:03", -77, 1, 7),
        ]
        return {
            "networks": [
                {"ssid": s, "bssid": b, "rssi": r, "channel": ch, "auth": au} for s, b, r, ch, au in nets
            ],
            "simulated": True,
        }

    def _ble_results(self) -> dict[str, Any]:
        devs = [
            ("Sensore simulato", "02:00:00:00:20:01", -55, 0xFFFF, True),
            ("Cuffie simulate", "02:00:00:00:20:02", -71, 0x0000, True),
            ("", "02:00:00:00:20:03", -88, 0x0000, False),
        ]
        return {
            "devices": [
                {"name": n, "addr": ad, "rssi": r, "mfr_id": m, "connectable": c} for n, ad, r, m, c in devs
            ],
            "simulated": True,
        }

    # ---------------- Sentinella Wi-Fi simulata ----------------
    # L'«aria» attorno al Polpo virtuale: poche reti inventate e, a richiesta di Polpo Studio, gli attacchi da
    # riconoscere. Le regole sono quelle del contratto (PROTOCOLLO_POLPO_LINK.md, «Sentinella Wi-Fi»), in piccolo:
    # il tempo della Sentinella scorre a fette di 250 ms, una per canale quando li ascolta tutti.

    def _wids_reset(self) -> None:
        self._wids_channel = 0  # scelto: 0 = tutti i canali
        self._wids_current = 1  # quello che sta ascoltando
        self._wids_mine: list[dict[str, Any]] = []
        self._wids_started = time.monotonic()
        self._wids_slot = -1
        self._wids_stats_n = 0
        self._wids_frames = 0
        self._wids_seen: dict[str, dict[str, Any]] = {}
        self._wids_per_channel = {c: {"frames": 0, "bssids": set()} for c in range(1, wids.CANALI + 1)}
        self._wids_alarms: list[dict[str, Any]] = []
        self._wids_last: dict[tuple[str, str], float] = {}
        self._wids_new: list[float] = []  # quando sono comparsi i BSSID nuovi (per la valanga di reti finte)
        self._wids_deauth: dict[str, list[tuple[float, int]]] = {}

    def _wids_sim_s(self) -> float:
        """Secondi della Sentinella (simulati) dall'accensione."""
        return (time.monotonic() - self._wids_started) / self.time_scale

    def _wids_air(self) -> list[dict[str, Any]]:
        now = time.monotonic()
        self._wids_extra = [x for x in self._wids_extra if x["until"] > now]
        return WIDS_AIR + self._wids_extra

    def _wids_check_args(self, rid: int, a: dict[str, Any]) -> tuple[int, list[dict[str, Any]] | None] | None:
        ch = a.get("channel", 0)
        if isinstance(ch, bool) or not isinstance(ch, int) or not 0 <= ch <= wids.CANALI:
            self._err(rid, "bad_args", "channel: 0 (tutti i canali) oppure da 1 a 13")
            return None
        if "mine" not in a:
            return ch, None
        mine = a["mine"]
        ok = isinstance(mine, list) and len(mine) <= wids.MAX_RETI
        for r in mine if ok else []:
            bs = r.get("bssids") if isinstance(r, dict) else None
            if (
                not isinstance(r, dict)
                or wids.errore_ssid(r.get("ssid")) is not None
                or not isinstance(bs, list)
                or len(bs) > wids.MAX_BSSID
                or any(wids.normalizza_bssid(b) is None for b in bs)
            ):
                ok = False
                break
        if not ok:
            self._err(rid, "bad_args", "mine: al massimo 8 reti, ognuna con il nome e al massimo 4 BSSID")
            return None
        return ch, [{"ssid": r["ssid"], "bssids": [wids.normalizza_bssid(b) for b in r["bssids"]]} for r in mine]

    def _wids(self, rid: int, c: str, a: dict[str, Any]) -> None:
        if c == "wids.start":
            if self._wids_active:
                return self._err(rid, "busy", "la Sentinella Wi-Fi è già accesa")
            if self._net_ssid:  # come il firmware: la radio è usata per il collegamento alla rete
                return self._err(rid, "busy", "il Polpo è collegato a una rete Wi-Fi: scollegalo prima di accendere la Sentinella")
            checked = self._wids_check_args(rid, a)
            if checked is None:
                return
            ch, mine = checked
            if mine is None:  # come il firmware: senza «mine» valgono le reti salvate sulla microSD
                mine = self._wids_file_mine()
            self._wids_reset()
            self._wids_channel, self._wids_current, self._wids_mine = ch, ch or 1, mine
            self._wids_active = True
            self._wids_tick = self._sched.call_later(self._wids_period(), self._wids_step)
            return self._ok(rid, {"channel": ch, "simulated": True})
        if c == "wids.stop":
            self._wids_stop()
            return self._ok(rid)
        if c == "wids.state":
            return self._ok(rid, self._wids_state())
        self._err(rid, "unknown_cmd", "comando non gestito")

    def _wids_file_mine(self) -> list[dict[str, Any]]:
        try:
            return wids.leggi_mie_reti(self.files.get(wids.PERCORSO_MIE_RETI, b""))["reti"]
        except wids.MieRetiNonValide:
            return []

    def _wids_stop(self) -> None:
        self._wids_active = False
        if self._wids_tick is not None:
            self._wids_tick.cancel()
            self._wids_tick = None

    def _wids_period(self) -> float:
        return max(self._t(0.25), 0.02)

    def _wids_state(self) -> dict[str, Any]:
        return {
            "active": self._wids_active,
            "channel": self._wids_current if self._wids_active else 0,
            "frames": self._wids_frames,
            "networks": [dict(n) for n in list(self._wids_seen.values())[:40]],
            "channels": [
                {"channel": ch, "networks": len(v["bssids"]), "frames": v["frames"]} for ch, v in self._wids_per_channel.items()
            ],
            "alarms": [dict(x) for x in self._wids_alarms[-20:]],
            "simulated": True,
        }

    def _wids_step(self) -> None:
        self._wids_tick = None
        if not self._wids_active:
            return
        sim = self._wids_sim_s()
        target = int(sim / 0.25)
        first = max(self._wids_slot + 1, target - 52)  # dopo una pausa lunga si recuperano al più 13 s
        for slot in range(first, target + 1):
            self._wids_listen(slot)
        self._wids_slot = max(self._wids_slot, target)
        if int(sim / 2) > self._wids_stats_n:
            self._wids_stats_n = int(sim / 2)
            if self.session:
                self._emit(
                    "wids.stats",
                    {"frames": self._wids_frames, "networks": len(self._wids_seen), "channel": self._wids_current, "simulated": True},
                )
        self._wids_tick = self._sched.call_later(self._wids_period(), self._wids_step)

    def _wids_listen(self, slot: int) -> None:
        """Una fetta di 250 ms su un canale: i beacon delle reti di quel canale e le eventuali disconnessioni."""
        t = slot * 0.25
        ch = self._wids_channel or slot % wids.CANALI + 1
        self._wids_current = ch
        here = self._wids_per_channel[ch]
        now = time.monotonic()
        for ap in self._wids_air():
            if ap["channel"] != ch:
                continue
            n = 2 + slot % 2  # circa 10 beacon al secondo
            self._wids_frames += n
            here["frames"] += n
            here["bssids"].add(ap["bssid"])
            if ap["bssid"] not in self._wids_seen:
                self._wids_new_network(ap, t)
        for b in self._wids_bursts:
            if b["until"] <= now or b["channel"] != ch:
                continue
            n = 15  # 60 trame di disconnessione al secondo
            self._wids_frames += n
            here["frames"] += n
            seen = [(x, k) for x, k in self._wids_deauth.get(b["bssid"], []) if x > t - 2] + [(t, n)]
            self._wids_deauth[b["bssid"]] = seen
            count = sum(k for _x, k in seen)
            if count >= 10:
                self._wids_alarm("deauth", b["ssid"], b["bssid"], ch, count, b["rssi"], t)
        self._wids_bursts = [b for b in self._wids_bursts if b["until"] > now]

    def _wids_new_network(self, ap: dict[str, Any], t: float) -> None:
        mine = next((m for m in self._wids_mine if m["ssid"] == ap["ssid"]), None)
        net = {
            "ssid": ap["ssid"], "bssid": ap["bssid"], "channel": ap["channel"], "auth": ap["auth"], "rssi": ap["rssi"],
            "mine": mine is not None and ap["bssid"] in mine["bssids"],
        }  # fmt: skip
        self._wids_seen[ap["bssid"]] = net
        # una rete gemella: lo stesso nome con un altro BSSID e una protezione più debole
        for other in self._wids_seen.values():
            if other["bssid"] == net["bssid"] or not net["ssid"] or other["ssid"] != net["ssid"]:
                continue
            a, b = WIDS_STRENGTH.get(net["auth"]), WIDS_STRENGTH.get(other["auth"])
            if a is None or b is None or a == b:
                continue
            weak = net if a < b else other
            self._wids_alarm("twin", weak["ssid"], weak["bssid"], weak["channel"], 1, weak["rssi"], t)
        if mine is not None and not net["mine"]:
            self._wids_alarm("impostor", net["ssid"], net["bssid"], net["channel"], 1, net["rssi"], t)
        self._wids_new = [x for x in self._wids_new if x > t - 60] + [t]
        if len(self._wids_new) >= 30:
            self._wids_alarm("beacon_flood", net["ssid"], net["bssid"], net["channel"], len(self._wids_new), net["rssi"], t)

    def _wids_alarm(self, kind: str, ssid: str, bssid: str, channel: int, count: int, rssi: int, t: float) -> None:
        key = ("" if kind == "beacon_flood" else bssid, kind)
        last = self._wids_last.get(key)
        if last is not None and t - last < 30:  # al massimo uno ogni 30 s per rete e tipo
            return
        self._wids_last[key] = t
        data = {"type": kind, "ssid": ssid, "bssid": bssid, "channel": channel, "count": count, "rssi": rssi, "t_s": int(t), "simulated": True}
        self._wids_alarms = (self._wids_alarms + [data])[-20:]
        if self.session:
            self._emit("wids.alarm", dict(data))

    # Per Polpo Studio: gli attacchi da far succedere nell'aria simulata (i pulsanti «Prova un attacco»).

    def wids_attack(self, kind: str) -> str:
        """Fa comparire un attacco attorno al Polpo virtuale. Restituisce "ok", oppure "no_mine" se per imitare una
        rete tua la Sentinella deve conoscerne almeno una (Le mie reti)."""
        now = time.monotonic()
        if kind == "deauth":
            home = WIDS_AIR[0]
            burst = {"ssid": home["ssid"], "bssid": home["bssid"], "channel": home["channel"], "rssi": -52, "until": now + self._t(8)}
            self._sched.call_soon(lambda: self._wids_bursts.append(burst))
        elif kind == "twin":
            home = WIDS_AIR[0]
            ap = {"ssid": home["ssid"], "bssid": "02:00:00:00:66:01", "channel": home["channel"], "auth": "open", "rssi": -41, "until": now + self._t(60)}
            self._sched.call_soon(lambda: self._wids_extra.append(ap))
        elif kind == "impostor":
            mine = list(self._wids_mine) if self._wids_active else self._wids_file_mine()
            if not mine:
                return "no_mine"
            target = mine[0]
            auth = next((x["auth"] for x in WIDS_AIR if x["ssid"] == target["ssid"]), "wpa2")
            ch = next((x["channel"] for x in WIDS_AIR if x["ssid"] == target["ssid"]), 6)
            ap = {"ssid": target["ssid"], "bssid": "02:00:00:00:66:02", "channel": ch, "auth": auth, "rssi": -44, "until": now + self._t(60)}
            self._sched.call_soon(lambda: self._wids_extra.append(ap))
        elif kind == "beacon_flood":
            ch = self._wids_channel or 6
            fake = [
                {"ssid": f"Rete finta {i:02d}", "bssid": f"02:00:00:00:F0:{i:02X}", "channel": ch, "auth": "open", "rssi": -60 - i % 20, "until": now + self._t(60)}
                for i in range(1, 41)
            ]
            self._sched.call_soon(lambda: self._wids_extra.extend(fake))
        elif kind == "calm":
            self._sched.call_soon(lambda: (self._wids_extra.clear(), self._wids_bursts.clear()))
        else:
            raise ValueError(f"attacco sconosciuto: {kind}")
        return "ok"

    @property
    def wids_active(self) -> bool:
        return self._wids_active


# L'aria del Polpo virtuale: due router della rete di casa (stessa protezione: nessun allarme), gli ospiti e
# l'ufficio. Indirizzi «amministrati localmente» (02:…), che nessun router vero usa.
WIDS_AIR: list[dict[str, Any]] = [
    {"ssid": "Rete simulata - casa", "bssid": "02:00:00:00:10:01", "channel": 6, "auth": "wpa2", "rssi": -48},
    {"ssid": "Rete simulata - casa", "bssid": "02:00:00:00:10:04", "channel": 1, "auth": "wpa2", "rssi": -71},
    {"ssid": "Rete simulata - ospiti", "bssid": "02:00:00:00:10:02", "channel": 11, "auth": "open", "rssi": -63},
    {"ssid": "Rete simulata - ufficio", "bssid": "02:00:00:00:10:03", "channel": 1, "auth": "wpa3", "rssi": -77},
]
WIDS_STRENGTH = {"open": 0, "wep": 1, "wpa": 2, "wpa2": 3, "wpa3": 4}
WIDS_ATTACKS = ("deauth", "twin", "impostor", "beacon_flood")


# La rete simulata (0.8.0), con i servizi scritti come li dà il firmware («stampante», «web»…). Indirizzi privati inventati, MAC «amministrati localmente» (02:…), che nessun dispositivo
# vero usa; per «internet» nomi riservati agli esempi (.example) e indirizzi di documentazione (RFC 5737).
# La password di «Rete simulata - casa» è «polpo-simulato» (anche questa SIMULATA); «Rete simulata - bar» è aperta.
NET_MAC = "02:00:00:00:42:42"
NET_AIR: dict[str, dict[str, Any]] = {
    "Rete simulata - casa": {"password": "polpo-simulato", "bssid": "02:00:00:00:10:01", "channel": 6, "rssi": -48,
                             "ip": "192.168.1.42", "mask": "255.255.255.0", "gateway": "192.168.1.1", "dns": ["192.168.1.1"]},
    "Rete simulata - bar": {"password": "", "bssid": "02:00:00:00:10:05", "channel": 1, "rssi": -66,
                            "ip": "172.20.4.57", "mask": "255.255.255.0", "gateway": "172.20.4.1", "dns": ["172.20.4.1"]},
    "Rete simulata - ufficio": {"password": "ufficio-simulato", "bssid": "02:00:00:00:10:03", "channel": 1, "rssi": -77,
                                "ip": "100.72.9.15", "mask": "255.255.255.0", "gateway": "100.72.9.1", "dns": ["100.72.9.1"]},
}  # fmt: skip
NET_LAN: dict[str, list[dict[str, Any]]] = {
    "192.168.1": [
        {"ip": "192.168.1.1", "mac": "02:00:00:00:A0:01", "name": "Router simulato", "ms": 3, "ports": [53, 80, 443],
         "services": ["web", "upnp", "router"]},
        {"ip": "192.168.1.20", "mac": "02:00:00:00:A0:20", "name": "Stampante-HP", "ms": 6, "ports": [80, 631, 9100],
         "services": ["stampante", "web"]},
        {"ip": "192.168.1.30", "mac": "02:00:00:00:A0:30", "name": "TV-Salotto", "ms": 9, "ports": [8443], "services": ["chromecast"]},
        {"ip": "192.168.1.40", "mac": "02:00:00:00:A0:40", "name": "NAS-Casa", "ms": 4, "ports": [80, 139, 445],
         "services": ["condivisione", "web"]},
        {"ip": "192.168.1.55", "mac": "06:00:00:00:A0:55", "name": "", "ms": 12, "ports": [], "services": []},
    ],
    "172.20.4": [
        {"ip": "172.20.4.1", "mac": "02:00:00:00:B0:01", "name": "", "ms": 5, "ports": [53, 80], "services": []},
        {"ip": "172.20.4.23", "mac": "02:00:00:00:B0:23", "name": "Cassa-Bar", "ms": 8, "ports": [443], "services": ["web"]},
    ],
    "100.72.9": [
        {"ip": "100.72.9.1", "mac": "02:00:00:00:C0:01", "name": "", "ms": 4, "ports": [53], "services": []},
    ],
}  # fmt: skip
NET_DNS: dict[str, list[str]] = {
    "esempio.it": ["203.0.113.10"],
    "www.esempio.it": ["203.0.113.10"],
    "polpo.example": ["198.51.100.7", "198.51.100.8"],
}
NET_PORT_NAMES = {21: "ftp", 22: "ssh", 23: "telnet", 25: "smtp", 53: "dns", 80: "http", 110: "pop3", 139: "netbios", 143: "imap",
                  443: "https", 445: "smb", 515: "lpd", 548: "afp", 554: "rtsp", 631: "ipp", 1883: "mqtt", 3389: "rdp",
                  8080: "http-alt", 8443: "https-alt", 9100: "jetdirect"}  # fmt: skip
NET_PING_JITTER: tuple[int | None, ...] = (0, 2, None, 1, 5, 0, 3, 1, 2, 4)  # la terza risposta si perde
