#include "link/link.h"

#include <Arduino.h>
#include <ArduinoJson.h>
#include <SD.h>
#include <WiFi.h>

#include <cstring>
#include <functional>
#include <string>
#include <vector>

#include "apps/rete_runner.h"
#include "apps/script_runner.h"
#include "apps/wids_runner.h"
#include "board_pins.h"
#include "core/gfx.h"
#include "core/screen.h"
#include "core/settings.h"
#include "core/sound.h"
#include "core/storage.h"
#include "hal/ble.h"
#include "hal/grove.h"
#include "hal/ir.h"
#include "hal/net.h"
#include "hal/nfc.h"
#include "hal/rf433.h"
#include "link/porta.h"
#include "polpo/ir/ir_codec.h"
#include "polpo/ir/ir_file.h"
#include "polpo/link/canali.h"
#include "polpo/link/link_proto.h"
#include "polpo/nfc/ndef.h"
#include "polpo/nfc/type2.h"
#include "polpo/rete/indirizzi.h"
#include "polpo/rf/subghz.h"
#include "polpo/ui_model/profili.h"
#include "polpo/util/hex.h"
#include "polpo/wids/sentinella.h"

#ifndef POLPO_VERSION
#define POLPO_VERSION "dev"
#endif

using polpo::link::Channel;
using polpo::link::make_error;
using polpo::link::make_ok;

namespace pclink {
namespace {

// ---------------- stato ----------------

// Ogni canale ha le sue righe; la sessione è una sola e appartiene al canale che l'ha aperta.
struct Input {
    Port* port;
    polpo::link::LineFramer framer;
    uint32_t connection = 0;
};
Input inputs[] = {{&usb_port(), {}, 0}, {&ble_port(), {}, 0}};
polpo::link::Session session;
uint32_t session_connection = 0;  // il collegamento del canale della sessione (il Bluetooth può cadere e tornare)
Port* reply_to = &usb_port();     // dove va la risposta della richiesta in corso
std::string client_name;
uint32_t last_rx_ms = 0;
uint32_t commands_done = 0;
std::string last_cmd = "-";
std::string activity;  // cosa sta facendo adesso (mostrato sullo schermo)
bool rf_rx_on = false, rf_raw_on = false, ir_learn_on = false;
polpo::RcCode last_code{};
uint32_t last_code_ms = 0;
uint32_t wids_stats_ms = 0;  // ultimo evento wids.stats

struct Pending {
    enum Kind { None, Confirm, Wifi, Ble, NfcWrite, NetConnect, NetJob } kind = None;
    uint32_t id = 0;
    Port* port = nullptr;  // chi aspetta la risposta
    uint32_t deadline = 0;
    std::vector<uint8_t> tlv;
    std::string what;
    rete_runner::Job net_job = rete_runner::Job::None;  // NetJob: quale lavoro di rete aspetta la risposta
};
Pending pending;

bool busy() { return pending.kind != Pending::None; }

Port& port_of(Channel c) { return c == Channel::Ble ? ble_port() : usb_port(); }
bool alive(Port* p, uint32_t connection) { return p && p->connected() && p->connection() == connection; }

// Le risposte tornano sul canale che ha fatto la richiesta; gli eventi vanno su quello della sessione.
void send_line(const std::string& line) {
    if (reply_to) reply_to->write_line(line);
}

void reply_ok(uint32_t id, JsonDocument& data) { send_line(make_ok(id, data)); }
void reply_ok(uint32_t id) { send_line(make_ok(id)); }
void reply_err(uint32_t id, const char* code, const char* msg) { send_line(make_error(id, code, msg)); }
void emit(const char* ev, JsonDocument& data) {
    if (session.active()) port_of(session.owner()).write_line(polpo::link::make_event(ev, data));
}

// ---------------- schermate ----------------

// Conferma con scadenza: dopo 20 s senza risposta vale "No". Vale "No" anche se il canale che chiede cade
// (Bluetooth scollegato) o se la schermata viene chiusa da fuori (fine della sessione).
class LinkConfirmScreen : public Screen {
public:
    LinkConfirmScreen(std::string title, std::string body, std::function<bool()> still_there,
                      std::function<void(bool)> done)
        : title_(std::move(title)), body_(std::move(body)), still_there_(std::move(still_there)), done_(std::move(done)),
          deadline_(millis() + 20000) {}
    uint32_t redraw_interval_ms() const override { return 500; }
    // Una richiesta del PC si risponde qui e basta: Fn + Tab e Fn + ` non la scavalcano (Fn + ` vale «No», come `).
    bool global_keys() const override { return false; }
    void tick(uint32_t now) override {
        if (!answered_ && (static_cast<int32_t>(now - deadline_) >= 0 || !still_there_())) finish(false);
    }
    void on_exit() override {
        if (answered_) return;
        answered_ = true;
        if (done_) done_(false);
    }
    void on_event(const InputEvent& ev) override {
        if (ev.key == Key::Left || ev.key == Key::Right || ev.key == Key::Tab) choice_ = !choice_;
        else if (ev.key == Key::Ok) finish(choice_);
        else if (ev.key == Key::Back || ev.key == Key::Backspace) finish(false);
    }
    void draw() override {
        ui::header(title_, ui::kWarn);
        ui::wrap(6, ui::kContentY + 3, ui::kW - 12, body_, ui::kFg, 14, 5);
        const int y = ui::kH - ui::kFooterH - 22, w = 90;
        auto button = [&](int x, const char* label, bool sel) {
            ui::c().fillRoundRect(x, y, w, 18, 4, sel ? ui::kWarn : ui::kPanel);
            ui::text(x + (w - ui::text_width(label)) / 2, y + 3, label, sel ? ui::kBg : ui::kFg);
        };
        button(22, "No", !choice_);
        button(ui::kW - 22 - w, "Sì", choice_);
        const int left = static_cast<int>((static_cast<int32_t>(deadline_ - millis()) + 999) / 1000);
        ui::footer(", / scegli   OK conferma   no tra " + std::to_string(left < 0 ? 0 : left) + " s");
    }

private:
    void finish(bool yes) {
        if (answered_) return;
        answered_ = true;
        auto cb = done_;
        nav.pop();
        if (cb) cb(yes);
    }
    std::string title_, body_;
    std::function<bool()> still_there_;
    std::function<void(bool)> done_;
    uint32_t deadline_;
    bool choice_ = false, answered_ = false;
};

void stop_all_hardware();

class LinkScreen : public Screen {
public:
    uint32_t redraw_interval_ms() const override { return 300; }
    void on_exit() override { on_link_screen_closed(); }
    void on_event(const InputEvent& ev) override {
        if (ev.key == Key::Back || ev.key == Key::Backspace) nav.pop();
    }
    void draw() override {
        const bool ble = session.owner() == Channel::Ble;
        ui::header(ble ? "Collegato via Bluetooth" : "Collegato al PC", ui::kAccent2);
        ui::text(6, ui::kContentY + 4, client_name.empty() ? "Polpo Studio" : client_name, ui::kAccent2);
        ui::text(6, ui::kContentY + 22, "Comandi eseguiti: " + std::to_string(commands_done), ui::kFg);
        ui::text(6, ui::kContentY + 38, "Ultimo: " + last_cmd, ui::kDim);
        ui::text(6, ui::kContentY + 56, activity.empty() ? "In attesa di comandi" : activity,
                 activity.empty() ? ui::kDim : ui::kAccent);
        ui::wrap(6, ui::kContentY + 76, ui::kW - 12, "Le operazioni che trasmettono o scrivono chiedono sempre conferma qui.",
                 ui::kDim, 13, 2);
        ui::footer(ble ? "` scollega" : "` scollega il PC");
    }
};

void end_session_from_pc() {
    if (!session.active()) return;
    nav.pop_to_root();  // la schermata del collegamento chiama on_link_screen_closed()
}

// Il canale della sessione è caduto (Bluetooth scollegato): finisce come con bye, ma l'evento link.closed non ha
// più dove andare. Le conferme aperte valgono "No".
void end_session_lost() {
    Port* lost = &port_of(session.owner());
    session.close();
    stop_all_hardware();
    if (pending.kind != Pending::None && pending.kind != Pending::Confirm && pending.port == lost) {
        pending.kind = Pending::None;  // la scansione o la scrittura NFC in corso non ha più a chi rispondere
        activity.clear();
    }
    nav.pop_to_root();  // chiude la schermata del collegamento e ciò che il PC aveva aperto (script compresi)
}

void ask(const std::string& title, const std::string& body, uint32_t id, std::function<void(bool)> then) {
    Port* port = reply_to;
    const uint32_t connection = port->connection();
    pending.kind = Pending::Confirm;
    pending.id = id;
    pending.port = port;
    sound::ok();
    nav.push(std::unique_ptr<Screen>(new LinkConfirmScreen(
        title, body, [port, connection] { return alive(port, connection); },
        [then, port](bool yes) {
            pending.kind = Pending::None;
            reply_to = port;
            then(yes);
        })));
}

// ---------------- informazioni ----------------

const char* board_name() {
    switch (M5.getBoard()) {
        case m5::board_t::board_M5Cardputer: return "Cardputer v1.x";
        case m5::board_t::board_M5CardputerADV: return "Cardputer Adv";
        default: return "sconosciuta";
    }
}

void fill_info(JsonDocument& d) {
    d["proto"] = polpo::link::kProtocolVersion;
    d["firmware"] = POLPO_VERSION;
    d["board"] = board_name();
    d["battery"] = ui::battery_level();
    d["charging"] = ui::battery_charging();
    d["heap_free"] = ESP.getFreeHeap();
    d["uptime_s"] = millis() / 1000;
    JsonObject sd = d["sd"].to<JsonObject>();
    sd["ok"] = storage::ok();
    sd["total"] = static_cast<double>(storage::total_bytes());
    sd["used"] = static_cast<double>(storage::used_bytes());
    JsonObject m = d["modules"].to<JsonObject>();
    m["ir_tx"] = "available";
    m["wifi"] = "available";
    m["ble"] = "available";
    m["usb_hid"] = "available";
    const bool rfid = grove::i2c_probe(pins::kRfid2Addr);
    grove::release();
    m["rfid2"] = rfid ? "available" : "missing";
    m["rf433"] = "unverifiable";  // moduli a GPIO: il Polpo non può sapere se sono collegati
    m["ir_unit"] = "unverifiable";
    JsonObject b = d["rf_budget"].to<JsonObject>();
    b["used_ms"] = rf433::budget_used_ms();
    b["limit_ms"] = rf433::budget_limit_ms();
    d["level"] = settings::level();
    d["layout"] = polpo::layout_name(settings::get().layout);
    d["via"] = reply_to ? reply_to->name() : "usb";  // il canale di chi chiede: "usb" o "ble"
}

// ---------------- file ----------------

bool check_path(uint32_t id, JsonObjectConst a, std::string& path) {
    path = a["path"] | "";
    if (!polpo::link::valid_sd_path(path)) {
        reply_err(id, "bad_args", "percorso non valido (solo dentro /polpo)");
        return false;
    }
    if (!storage::ok()) {
        reply_err(id, "no_hardware", "microSD assente");
        return false;
    }
    return true;
}

void cmd_fs_list(uint32_t id, JsonObjectConst a) {
    std::string path;
    if (!check_path(id, a, path)) return;
    std::vector<storage::Entry> entries;
    if (!storage::list(path, entries)) return reply_err(id, "io_error", "cartella non leggibile");
    JsonDocument d;
    d["path"] = path;
    JsonArray arr = d["entries"].to<JsonArray>();
    for (const auto& e : entries) {
        JsonObject o = arr.add<JsonObject>();
        o["name"] = e.name;
        o["dir"] = e.dir;
        o["size"] = e.size;
    }
    reply_ok(id, d);
}

void cmd_fs_read(uint32_t id, JsonObjectConst a) {
    std::string path;
    if (!check_path(id, a, path)) return;
    const uint32_t offset = a["offset"] | 0u;
    uint32_t len = a["len"] | static_cast<uint32_t>(polpo::link::kMaxChunk);
    if (len > polpo::link::kMaxChunk) len = polpo::link::kMaxChunk;
    File f = SD.open(path.c_str(), FILE_READ);
    if (!f || f.isDirectory()) return reply_err(id, "io_error", "file non trovato");
    const uint32_t size = f.size();
    std::vector<uint8_t> buf;
    if (offset < size) {
        buf.resize(std::min<uint32_t>(len, size - offset));
        f.seek(offset);
        buf.resize(f.read(buf.data(), buf.size()));
    }
    f.close();
    JsonDocument d;
    d["size"] = size;
    d["offset"] = offset;
    d["data"] = polpo::link::base64_encode(buf.data(), buf.size());
    d["crc32"] = polpo::link::crc32(buf.data(), buf.size());
    d["eof"] = offset + buf.size() >= size;
    reply_ok(id, d);
}

void do_fs_write(uint32_t id, const std::string& path, uint32_t offset, const std::vector<uint8_t>& data, bool final) {
    const std::string tmp = path + ".part";
    File f = SD.open(tmp.c_str(), offset == 0 ? FILE_WRITE : FILE_APPEND);
    if (!f) return reply_err(id, "io_error", "scrittura non riuscita");
    if (f.size() != offset) {
        f.close();
        return reply_err(id, "bad_args", "offset non coerente: riparti da 0");
    }
    if (offset + data.size() > polpo::link::kMaxFileSize) {
        f.close();
        SD.remove(tmp.c_str());
        return reply_err(id, "too_large", "file oltre 256 KB");
    }
    const size_t w = f.write(data.data(), data.size());
    f.close();
    if (w != data.size()) return reply_err(id, "io_error", "scrittura incompleta (microSD piena?)");
    if (final) {
        if (SD.exists(path.c_str())) SD.remove(path.c_str());
        if (!SD.rename(tmp.c_str(), path.c_str())) return reply_err(id, "io_error", "rinomina non riuscita");
    }
    JsonDocument d;
    d["written"] = offset + data.size();
    d["final"] = final;
    reply_ok(id, d);
}

void cmd_fs_write(uint32_t id, JsonObjectConst a) {
    std::string path;
    if (!check_path(id, a, path)) return;
    std::vector<uint8_t> data;
    if (!polpo::link::base64_decode(a["data"] | "", data) || data.size() > polpo::link::kMaxChunk)
        return reply_err(id, "bad_args", "dati base64 non validi o blocco troppo grande");
    if (polpo::link::crc32(data.data(), data.size()) != (a["crc32"] | 0u))
        return reply_err(id, "bad_args", "CRC32 diverso: blocco danneggiato");
    const uint32_t offset = a["offset"] | 0u;
    const bool final = a["final"] | false;
    if (offset == 0 && polpo::link::is_sensitive_path(path)) {
        ask("Script dal PC", "Il PC vuole salvare uno script BadUSB:\n" + path + "\nAccetti?", id,
            [id, path, data, final](bool yes) {
                if (!yes) return reply_err(id, "denied", "rifiutato sul Polpo");
                do_fs_write(id, path, 0, data, final);
            });
        return;
    }
    do_fs_write(id, path, offset, data, final);
}

void cmd_fs_delete(uint32_t id, JsonObjectConst a) {
    std::string path;
    if (!check_path(id, a, path)) return;
    if (!storage::remove(path)) return reply_err(id, "io_error", "file non trovato");
    reply_ok(id);
}

// ---------------- infrarossi ----------------

void cmd_ir_send(uint32_t id, JsonObjectConst a) {
    polpo::IrSignal sig;
    if (a["file"].is<const char*>()) {
        const std::string path = a["file"].as<const char*>();
        const std::string name = a["name"] | "";
        if (!polpo::link::valid_sd_path(path)) return reply_err(id, "bad_args", "percorso non valido");
        std::string text, err;
        if (!storage::read_text(path, text, 48 * 1024)) return reply_err(id, "io_error", "file .ir non leggibile");
        polpo::IrFile f;
        if (!polpo::ir_file_parse(text, f, err)) return reply_err(id, "bad_args", err.c_str());
        bool found = false;
        for (const auto& s : f.signals)
            if (s.name == name) {
                sig = s;
                found = true;
                break;
            }
        if (!found) return reply_err(id, "bad_args", "tasto non trovato nel file");
    } else if (a["raw"] | false) {
        sig.raw = true;
        sig.name = "pc";
        sig.frequency = a["frequency"] | 38000u;
        sig.duty = a["duty"] | 0.33f;
        for (JsonVariantConst v : a["timings"].as<JsonArrayConst>()) sig.timings.push_back(v.as<uint32_t>());
    } else {
        sig.name = "pc";
        sig.protocol = polpo::ir_protocol_from_name(a["protocol"] | "");
        sig.address = a["address"] | 0u;
        sig.command = a["command"] | 0u;
    }
    std::string why;
    if (!polpo::ir_signal_validate(sig, why)) return reply_err(id, "bad_args", why.c_str());
    activity = "Invio IR: " + sig.name;
    bool ok = true;
    const uint8_t ripetizioni = settings::get().ir_repeats;
    for (uint8_t i = 0; i < ripetizioni; ++i) {
        ok = ir::send(sig, i + 1 == ripetizioni) && ok;
        delay(40);
    }
    ir::tx_end();
    if (!ok) return reply_err(id, "io_error", "invio non riuscito");
    sound::send();
    reply_ok(id);
}

// ---------------- radio 433 MHz ----------------

void cmd_rf_tx(uint32_t id, JsonObjectConst a) {
    const std::string path = a["file"] | "";
    if (!polpo::link::valid_sd_path(path)) return reply_err(id, "bad_args", "percorso non valido");
    std::string text, err;
    if (!storage::read_text(path, text, 96 * 1024)) return reply_err(id, "io_error", "file .sub non leggibile");
    polpo::SubFile f;
    if (!polpo::sub_parse(text, f, err)) return reply_err(id, "unsupported", err.c_str());
    if (f.frequency < 433050000 || f.frequency > 434790000)
        return reply_err(id, "unsupported", "il modulo RF433T trasmette solo a 433,92 MHz");
    const uint8_t rep = settings::get().rf_repeats;
    const std::string name = storage::basename(path);
    ask("Trasmettere?", "Il PC chiede di trasmettere a 433,92 MHz:\n" + name + "\nSolo dispositivi tuoi.", id,
        [id, f, rep](bool yes) {
            if (!yes) return reply_err(id, "denied", "rifiutato sul Polpo");
            rf_rx_on = false;
            const auto r = f.raw ? rf433::send_raw(f.raw_timings, rep < 3 ? 3 : (rep > 5 ? 5 : rep))
                                 : rf433::send_code(f.code, rep);
            if (!r.ok) return reply_err(id, "budget", r.error);
            sound::send();
            JsonDocument d;
            d["budget_used_ms"] = rf433::budget_used_ms();
            reply_ok(id, d);
        });
}

void cmd_rf_raw_snapshot(uint32_t id) {
    if (!rf_raw_on) return reply_err(id, "bad_args", "avvia prima rf.raw.start");
    std::vector<int32_t> t;
    rf433::raw_snapshot(t, 1024);
    const auto st = polpo::pulse_analyze(t);
    JsonDocument d;
    d["count"] = t.size();
    JsonArray arr = d["timings"].to<JsonArray>();
    for (size_t i = 0; i < t.size() && i < 300; ++i) arr.add(t[i]);  // riga ~2 KB al massimo
    JsonObject s = d["stats"].to<JsonObject>();
    s["short_us"] = st.short_us;
    s["long_us"] = st.long_us;
    s["ratio"] = st.ratio;
    s["min_us"] = st.min_us;
    s["max_us"] = st.max_us;
    reply_ok(id, d);
}

// ---------------- NFC ----------------

void fill_card(JsonDocument& d, nfc::Card& c, bool read_memory) {
    d["present"] = true;
    d["uid"] = polpo::to_hex(c.uid, c.uid_len, 0);
    d["atqa"] = c.atqa;
    d["sak"] = c.sak;
    d["family"] = polpo::card_family(c.sak, c.atqa);
    if (c.sak != 0x00) return;
    const auto model = c.has_version ? polpo::type2_model_from_version(c.version) : polpo::Type2Model::Ultralight;
    const auto& info = polpo::type2_info(model);
    d["model"] = info.name;
    if (c.has_version) d["version"] = polpo::to_hex(c.version, 8, 0);
    if (!read_memory) return;
    std::vector<uint8_t> pages;
    if (!nfc::read_pages(0, info.user_last + 1, pages)) {
        d["read_error"] = "memoria non leggibile (pagine protette?)";
        return;
    }
    d["pages"] = polpo::to_hex(pages, 0);
}

void cmd_nfc_read(uint32_t id) {
    if (!nfc::begin()) return reply_err(id, "no_hardware", "modulo RFID2 non trovato sulla porta Grove");
    nfc::Card c;
    JsonDocument d;
    if (!nfc::poll(c)) {
        d["present"] = false;
    } else {
        fill_card(d, c, true);
        nfc::halt();
    }
    nfc::end();
    reply_ok(id, d);
}

void finish_nfc_write() {
    const uint32_t id = pending.id;
    const std::vector<uint8_t> tlv = pending.tlv;
    nfc::Card c;
    if (!nfc::poll(c)) {
        if (static_cast<int32_t>(millis() - pending.deadline) >= 0) {
            pending.kind = Pending::None;
            nfc::end();
            activity.clear();
            reply_err(id, "timeout", "nessun tag appoggiato entro 15 s");
        }
        return;
    }
    pending.kind = Pending::None;
    activity.clear();
    auto fail = [&](const char* code, const std::string& msg) {
        nfc::halt();
        nfc::end();
        sound::error();
        reply_err(id, code, msg.c_str());
    };
    if (c.sak != 0x00) return fail("unsupported", "la carta non è un tag NFC Type 2");
    const auto model = c.has_version ? polpo::type2_model_from_version(c.version) : polpo::Type2Model::Ultralight;
    const auto& info = polpo::type2_info(model);
    std::vector<uint8_t> head, dyn;
    if (!nfc::read_pages(0, 16, head) || head.size() < 16) return fail("io_error", "tag non leggibile");
    const uint8_t* dyn_ptr = nullptr;
    if (info.dyn_lock_page) {
        if (!nfc::read_pages(info.dyn_lock_page, 1, dyn) || dyn.size() < 4)
            return fail("io_error", "impossibile verificare i blocchi del tag");
        dyn_ptr = dyn.data();
    }
    std::vector<polpo::PageWrite> plan;
    const auto e = polpo::type2_plan_ndef_write(info, &head[8], &head[12], dyn_ptr, tlv, plan);
    if (e != polpo::WritePlanError::None) return fail("denied", std::string("scrittura rifiutata: ") + polpo::write_plan_error_text(e));
    for (const auto& w : plan)
        if (!nfc::write_page(w.page, w.data)) return fail("io_error", "errore di scrittura: tieni fermo il tag");
    std::vector<uint8_t> back;
    if (!nfc::read_pages(4, static_cast<uint16_t>(plan.size()), back)) return fail("io_error", "verifica non riuscita");
    for (size_t i = 0; i < plan.size(); ++i)
        for (int k = 0; k < 4; ++k)
            if (back[i * 4 + k] != plan[i].data[k]) return fail("io_error", "verifica fallita");
    nfc::halt();
    nfc::end();
    sound::ok();
    JsonDocument d;
    d["model"] = info.name;
    d["bytes"] = tlv.size();
    d["uid"] = polpo::to_hex(c.uid, c.uid_len, 0);
    reply_ok(id, d);
}

void cmd_nfc_write_ndef(uint32_t id, JsonObjectConst a) {
    const std::string kind = a["kind"] | "";
    const std::string value = a["value"] | "";
    if (value.empty() || value.size() > 400) return reply_err(id, "bad_args", "contenuto vuoto o troppo lungo");
    std::vector<uint8_t> msg;
    if (kind == "uri") msg = polpo::ndef_uri_message(value);
    else if (kind == "text") msg = polpo::ndef_text_message(value, a["lang"] | "it");
    else return reply_err(id, "bad_args", "kind deve essere uri o text");
    std::vector<uint8_t> tlv = polpo::ndef_wrap_tlv(msg);
    ask("Scrivere un tag?", "Il PC vuole scrivere su un tag NFC TUO:\n" + value, id, [id, tlv](bool yes) {
        if (!yes) return reply_err(id, "denied", "rifiutato sul Polpo");
        if (!nfc::begin()) return reply_err(id, "no_hardware", "modulo RFID2 non trovato sulla porta Grove");
        pending.kind = Pending::NfcWrite;
        pending.id = id;
        pending.port = reply_to;
        pending.tlv = tlv;
        pending.deadline = millis() + 15000;
        activity = "Appoggia il tag sul modulo RFID2";
    });
}

// ---------------- radio Wi-Fi / Bluetooth ----------------

void finish_wifi() {
    const int16_t n = WiFi.scanComplete();
    if (n == WIFI_SCAN_RUNNING) return;
    const uint32_t id = pending.id;
    pending.kind = Pending::None;
    activity.clear();
    JsonDocument d;
    JsonArray arr = d["networks"].to<JsonArray>();
    for (int i = 0; i < n && i < 30; ++i) {
        JsonObject o = arr.add<JsonObject>();
        o["ssid"] = WiFi.SSID(i).c_str();
        o["bssid"] = WiFi.BSSIDstr(i).c_str();
        o["rssi"] = WiFi.RSSI(i);
        o["channel"] = WiFi.channel(i);
        o["auth"] = static_cast<int>(WiFi.encryptionType(i));
    }
    WiFi.scanDelete();
    net::scan_radio_off();  // la radio si spegne solo se il Polpo non è collegato a una rete
    if (n < 0) return reply_err(id, "io_error", "scansione Wi-Fi non riuscita");
    reply_ok(id, d);
}

void finish_ble() {
    if (ble::scanning()) return;
    const uint32_t id = pending.id;
    pending.kind = Pending::None;
    activity.clear();
    JsonDocument d;
    JsonArray arr = d["devices"].to<JsonArray>();
    int n = 0;
    for (const auto& dev : ble::scan_results()) {
        if (++n > 40) break;
        JsonObject o = arr.add<JsonObject>();
        o["name"] = dev.name;
        o["addr"] = dev.addr;
        o["rssi"] = dev.rssi;
        o["mfr_id"] = dev.mfr_id;
        o["connectable"] = dev.connectable;
    }
    ble::end();
    reply_ok(id, d);
}

// ---------------- Sentinella Wi-Fi (solo ascolto) ----------------
// Come rf.rx.start: resta accesa finché il PC la ferma o finisce la sessione; nel frattempo il Polpo risponde agli
// altri comandi. Gli allarmi e le statistiche arrivano come eventi (wids.alarm, wids.stats ogni 2 s).

void on_wids_alarm(const polpo::wids::Alarm& a) {
    JsonDocument d;
    polpo::wids::alarm_to_json(a, d.to<JsonObject>());
    emit("wids.alarm", d);
    activity = std::string("Sentinella Wi-Fi: allarme ") + polpo::wids::alarm_type_name(a.type);
}

void cmd_wids_start(uint32_t id, JsonObjectConst a) {
    if (wids_runner::active()) return reply_err(id, "busy", "la Sentinella Wi-Fi è già accesa");
    if (net::active()) return reply_err(id, "busy", "il Polpo è collegato a una rete Wi-Fi: scollegalo con net.disconnect");
    JsonVariantConst ch = a["channel"];
    if (!ch.isNull() && (!ch.is<int>() || ch.as<int>() < 0 || ch.as<int>() > 13))
        return reply_err(id, "bad_args", "channel: 0 (tutti, a salti) oppure un canale da 1 a 13");
    const uint8_t channel = ch.isNull() ? 0 : ch.as<uint8_t>();
    std::vector<polpo::wids::MyNetwork> mine;
    if (!a["mine"].isNull()) {
        std::string err;
        if (!polpo::wids::mine_from_json(a["mine"], true, mine, err)) return reply_err(id, "bad_args", err.c_str());
    } else {
        mine = wids_runner::saved_mine();  // senza "mine": le reti salvate sul Polpo (Wi-Fi › Sentinella › Le mie reti)
    }
    if (!wids_runner::start(wids_runner::Owner::Link, channel, mine, on_wids_alarm))
        return reply_err(id, "io_error", "Wi-Fi non disponibile");
    wids_stats_ms = millis();
    activity = channel ? "Sentinella Wi-Fi: canale " + std::to_string(channel) : std::string("Sentinella Wi-Fi: tutti i canali");
    JsonDocument d;
    d["channel"] = channel;
    reply_ok(id, d);
}

// ---------------- rete (net.*) ----------------
// Le password entrano solo con net.save (conferma sullo schermo) e non escono mai: net.saved dà solo nomi e «tua».
// Dispositivi e porte solo sulla rete salvata come tua (polpo/rete/indirizzi.h), altrimenti `denied` con il motivo.
// Collegamento, scoperta, porte, ping e DNS rispondono alla fine (nel frattempo `busy`).

std::string ip_text(uint32_t ip) { return polpo::rete::format_ipv4(ip); }

void fill_net_info(JsonDocument& d) {
    const net::Info i = net::info();
    d["connected"] = i.connected;
    d["ssid"] = i.ssid;
    d["bssid"] = i.bssid;
    d["channel"] = i.channel;
    d["rssi"] = i.rssi;
    d["ip"] = i.connected ? ip_text(i.ip) : std::string();
    d["mask"] = i.connected ? ip_text(i.mask) : std::string();
    d["gateway"] = i.connected ? ip_text(i.gateway) : std::string();
    JsonArray dns = d["dns"].to<JsonArray>();
    for (uint32_t x : i.dns) dns.add(ip_text(x));
    d["mac"] = i.mac;
    const polpo::rete::SavedNetwork* n = rete_runner::find(rete_runner::ssid());
    d["mine"] = i.connected && n && n->mine;
}

bool connected_or_reply(uint32_t id) {
    if (net::state() == net::State::Connected) return true;
    reply_err(id, "io_error", "il Polpo non è collegato a una rete Wi-Fi (net.connect)");
    return false;
}

void wait_net_job(uint32_t id, rete_runner::Job job, const std::string& what) {
    pending.kind = Pending::NetJob;
    pending.id = id;
    pending.port = reply_to;
    pending.net_job = job;
    activity = what;
}

void cmd_net_save(uint32_t id, JsonObjectConst a) {
    if (!a["ssid"].is<const char*>()) return reply_err(id, "bad_args", "manca ssid");
    if (!a["password"].isNull() && !a["password"].is<const char*>()) return reply_err(id, "bad_args", "password dev'essere un testo");
    if (!a["mine"].isNull() && !a["mine"].is<bool>()) return reply_err(id, "bad_args", "mine dev'essere vero o falso");
    polpo::rete::SavedNetwork n;
    n.ssid = a["ssid"].as<const char*>();
    n.password = a["password"] | "";
    n.mine = a["mine"] | false;
    if (const char* bad = polpo::rete::check_ssid(n.ssid)) return reply_err(id, "bad_args", bad);
    if (const char* bad = polpo::rete::check_password(n.password)) return reply_err(id, "bad_args", bad);
    if (!rete_runner::find(n.ssid) && rete_runner::saved().size() >= polpo::rete::kMaxSaved)
        return reply_err(id, "too_large", "ci sono già 8 reti salvate: dimenticane una con net.forget");
    // La password non compare sullo schermo: solo il nome e «tua» / «non tua».
    ask("Salvare la rete?",
        "Salvare la rete \"" + n.ssid + "\"?\n" +
            (n.mine ? "Come rete tua: si potranno cercare dispositivi e porte." : "Come rete non tua: solo collegamento, ping e DNS."),
        id, [id, n](bool yes) {
            if (!yes) return reply_err(id, "denied", "rifiutato sul Polpo");
            std::string why;
            const auto r = rete_runner::save(n, why);
            if (r == polpo::rete::SavedList::Put::Full) return reply_err(id, "too_large", why.c_str());
            if (r == polpo::rete::SavedList::Put::Invalid) return reply_err(id, "bad_args", why.c_str());
            sound::ok();
            reply_ok(id);
        });
}

void cmd_net_connect(uint32_t id, JsonObjectConst a) {
    const std::string ssid = a["ssid"] | "";
    if (ssid.empty()) return reply_err(id, "bad_args", "manca ssid");
    if (net::state() == net::State::Connected && rete_runner::ssid() == ssid) {
        JsonDocument d;
        fill_net_info(d);
        return reply_ok(id, d);
    }
    switch (rete_runner::connect(ssid)) {
        case rete_runner::Refusal::None: break;
        case rete_runner::Refusal::NotSaved: return reply_err(id, "bad_args", rete_runner::refusal_text(rete_runner::Refusal::NotSaved));
        case rete_runner::Refusal::Sentinella: return reply_err(id, "busy", rete_runner::refusal_text(rete_runner::Refusal::Sentinella));
        default: return reply_err(id, "io_error", rete_runner::refusal_text(rete_runner::Refusal::Radio));
    }
    pending.kind = Pending::NetConnect;
    pending.id = id;
    pending.port = reply_to;
    activity = "Collegamento a " + ssid;
}

void finish_net_connect() {
    const net::State st = net::state();
    if (st == net::State::Connecting) return;
    const uint32_t id = pending.id;
    pending.kind = Pending::None;
    activity.clear();
    if (st != net::State::Connected) {
        const std::string why = net::failure().empty() ? std::string("collegamento non riuscito") : net::failure();
        return reply_err(id, "io_error", why.c_str());
    }
    settings::add_xp(1);
    JsonDocument d;
    fill_net_info(d);
    reply_ok(id, d);
}

void cmd_net_discover(uint32_t id) {
    if (rete_runner::job() != rete_runner::Job::None) return reply_err(id, "busy", "c'è già un'altra ricerca in corso");
    const polpo::rete::Verdict v = rete_runner::discover_start();
    if (!v.ok) return reply_err(id, "denied", v.reason.c_str());
    wait_net_job(id, rete_runner::Job::Discover, "Dispositivi della rete");
}

void cmd_net_ports(uint32_t id, JsonObjectConst a) {
    uint32_t ip = 0;
    if (!polpo::rete::parse_ipv4(a["ip"] | "", ip)) return reply_err(id, "bad_args", "ip: un indirizzo come 192.168.1.40");
    if (rete_runner::job() != rete_runner::Job::None) return reply_err(id, "busy", "c'è già un'altra ricerca in corso");
    const polpo::rete::Verdict v = rete_runner::ports_start(ip);
    if (!v.ok) return reply_err(id, "denied", v.reason.c_str());
    wait_net_job(id, rete_runner::Job::Ports, "Porte di " + ip_text(ip));
}

void cmd_net_ping(uint32_t id, JsonObjectConst a) {
    const std::string host = a["host"] | "";
    uint32_t ip = 0;
    if (!polpo::rete::parse_ipv4(host, ip) && !polpo::rete::valid_hostname(host))
        return reply_err(id, "bad_args", "host: un indirizzo (192.168.1.1) o un nome (esempio.it)");
    JsonVariantConst c = a["count"];
    if (!c.isNull() && (!c.is<int>() || c.as<int>() < 1 || c.as<int>() > polpo::rete::kMaxPings))
        return reply_err(id, "bad_args", "count: da 1 a 10");
    const uint8_t count = c.isNull() ? 4 : c.as<uint8_t>();
    if (!connected_or_reply(id)) return;
    if (rete_runner::job() != rete_runner::Job::None) return reply_err(id, "busy", "c'è già un'altra ricerca in corso");
    std::string why;
    if (!rete_runner::ping_start(host, count, why)) return reply_err(id, "io_error", why.c_str());
    wait_net_job(id, rete_runner::Job::Ping, "Ping " + host);
}

void cmd_net_dns(uint32_t id, JsonObjectConst a) {
    const std::string name = a["name"] | "";
    if (!polpo::rete::valid_hostname(name)) return reply_err(id, "bad_args", "name: un nome come www.esempio.it");
    if (!connected_or_reply(id)) return;
    if (rete_runner::job() != rete_runner::Job::None) return reply_err(id, "busy", "c'è già un'altra ricerca in corso");
    std::string why;
    if (!rete_runner::dns_start(name, why)) return reply_err(id, "io_error", why.c_str());
    wait_net_job(id, rete_runner::Job::Dns, "DNS " + name);
}

// La fine di un lavoro di rete: la risposta dipende da quale era.
void finish_net_job() {
    const rete_runner::Job job = rete_runner::job();
    if (job != rete_runner::Job::None) return;
    const uint32_t id = pending.id;
    const rete_runner::Job done = pending.net_job;
    pending.kind = Pending::None;
    activity.clear();
    JsonDocument d;
    if (done == rete_runner::Job::Discover) {
        JsonArray arr = d["devices"].to<JsonArray>();
        for (const polpo::rete::Device& dev : rete_runner::devices().devices()) {
            JsonObject o = arr.add<JsonObject>();
            o["ip"] = ip_text(dev.ip);
            o["mac"] = dev.mac;
            o["name"] = dev.name;
            JsonArray sv = o["services"].to<JsonArray>();
            for (const auto& x : dev.services) sv.add(x);
        }
    } else if (done == rete_runner::Job::Ports) {
        if (rete_runner::ports_tested() < polpo::rete::kCommonPortCount)
            return reply_err(id, "io_error", "la rete è caduta durante la prova delle porte");
        JsonArray arr = d["open"].to<JsonArray>();
        for (uint16_t port : rete_runner::open_ports()) {
            JsonObject o = arr.add<JsonObject>();
            o["port"] = port;
            const polpo::rete::CommonPort* p = polpo::rete::find_port(port);
            o["service"] = p ? p->service : "";
        }
    } else if (done == rete_runner::Job::Ping) {
        if (!rete_runner::ping_error().empty()) return reply_err(id, "io_error", rete_runner::ping_error().c_str());
        const auto& ms = rete_runner::ping_ms();
        const polpo::rete::PingStats s = polpo::rete::ping_stats(ms);
        d["ip"] = ip_text(rete_runner::ping_ip());
        JsonArray arr = d["replies"].to<JsonArray>();
        for (size_t i = 0; i < ms.size(); ++i) {
            JsonObject o = arr.add<JsonObject>();
            o["seq"] = i + 1;
            if (ms[i] < 0) o["ms"] = nullptr;
            else o["ms"] = ms[i];
        }
        d["lost"] = s.lost;
        if (s.received) {
            d["min"] = s.min;
            d["avg"] = s.avg;
            d["max"] = s.max;
        } else {
            d["min"] = nullptr;
            d["avg"] = nullptr;
            d["max"] = nullptr;
        }
    } else {
        if (rete_runner::dns_addresses().empty()) return reply_err(id, "io_error", "nome non trovato");
        JsonArray arr = d["addresses"].to<JsonArray>();
        for (uint32_t ip : rete_runner::dns_addresses()) arr.add(ip_text(ip));
    }
    reply_ok(id, d);
}

void cmd_ui_profile(uint32_t id, JsonObjectConst a) {
    JsonVariantConst p = a["profile"];
    if (!p.isNull()) {
        polpo::Profile chosen = polpo::Profile::Tutto;
        if (!p.is<const char*>() || !polpo::profile_from_name(p.as<const char*>(), chosen))
            return reply_err(id, "bad_args", "profile: tutto, radio, rete o casa");
        settings::get().profile = static_cast<uint8_t>(chosen);
        settings::save();
    }
    JsonDocument d;
    d["profile"] = polpo::profile_name(polpo::profile_from_index(settings::get().profile));
    JsonArray all = d["profiles"].to<JsonArray>();
    for (uint8_t i = 0; i < polpo::kProfileCount; ++i) all.add(polpo::profile_name(static_cast<polpo::Profile>(i)));
    reply_ok(id, d);
}

// ---------------- script (PolpoScript) ----------------
// Il PC può copiare un programma sulla microSD (fs.write), farlo controllare e chiedere di eseguirlo: l'avvio
// richiede la conferma sul Polpo. Un programma può solo disegnare, suonare, leggere i tasti e i file dei suoi dati.

bool check_script_path(uint32_t id, JsonObjectConst a, std::string& path) {
    path = a["file"] | "";
    const std::string dir = std::string(storage::kScriptDir) + "/";
    const bool ok = polpo::link::valid_sd_path(path) && path.compare(0, dir.size(), dir) == 0 && path.size() > dir.size() + 6 &&
                    path.compare(path.size() - 6, 6, ".polpo") == 0;
    if (!ok) {
        reply_err(id, "bad_args", "serve un file .polpo dentro /polpo/script");
        return false;
    }
    if (!storage::ok()) {
        reply_err(id, "no_hardware", "microSD assente");
        return false;
    }
    if (!storage::exists(path)) {
        reply_err(id, "io_error", "file non trovato");
        return false;
    }
    return true;
}

// Ciò che fa il programma arriva al PC come eventi; le righe scritte sono limitate a 40 al secondo.
void on_script_event(const char* event, const std::string& text, uint16_t line) {
    static uint32_t window_start = 0;
    static uint16_t in_window = 0, dropped = 0;
    if (!session.active()) return;
    JsonDocument d;
    if (std::strcmp(event, "print") == 0) {
        const uint32_t now = millis();
        if (now - window_start >= 1000) {
            window_start = now;
            in_window = 0;
        }
        if (++in_window > 40) {
            if (dropped < 65535) ++dropped;
            return;
        }
        d["text"] = text.size() > 512 ? text.substr(0, 512) : text;
        if (dropped) d["dropped"] = dropped;
        dropped = 0;
        emit("script.print", d);
    } else if (std::strcmp(event, "paused") == 0) {
        d["line"] = line;
        emit("script.paused", d);
    } else {
        d["line"] = line;
        d["error"] = text;
        if (std::strcmp(event, "stopped") == 0) d["stopped"] = true;  // fermato (G0, PC, collegamento chiuso), non finito da solo
        emit("script.end", d);
        activity.clear();
    }
}

void cmd_script(uint32_t id, const std::string& c, JsonObjectConst a) {
    if (c == "script.check") {
        std::string path;
        if (!check_script_path(id, a, path)) return;
        polpo::script::Error error;
        JsonDocument d;
        d["valid"] = script_runner::check(path, error);
        d["line"] = error.line;
        d["message"] = error.message;
        return reply_ok(id, d);
    }
    if (c == "script.run") {
        std::string path;
        if (!check_script_path(id, a, path)) return;
        if (script_runner::active()) {
            // un programma già finito, rimasto sullo schermo, lascia il posto; uno che gira no
            const std::string state = script_runner::snapshot(false).state;
            if (state != "done" && state != "failed") return reply_err(id, "busy", "c'è già un programma in esecuzione sul Polpo");
            script_runner::stop();
        }
        const bool paused = a["paused"] | false;
        ask("Eseguire lo script?",
            "Il PC chiede di avviare " + storage::basename(path) + ". Uno script disegna, suona e legge i tasti: non trasmette niente.",
            id, [id, path, paused](bool yes) {
                if (!yes) return reply_err(id, "denied", "rifiutato sul Polpo");
                script_runner::open(path, paused);
                activity = "Script: " + storage::basename(path);
                reply_ok(id);
            });
        return;
    }
    if (c == "script.state") {
        const script_runner::Snapshot s = script_runner::snapshot(a["vars"] | false);
        JsonDocument d;
        d["state"] = s.state;
        d["line"] = s.line;
        d["file"] = s.file;
        d["error"] = s.error;
        JsonArray vars = d["vars"].to<JsonArray>();
        for (size_t i = 0; i < s.variables.size() && i < 48; ++i) {
            JsonObject o = vars.add<JsonObject>();
            o["name"] = s.variables[i].name;
            o["value"] = s.variables[i].value;
            o["local"] = s.variables[i].local;
        }
        JsonArray stack = d["stack"].to<JsonArray>();
        for (const auto& entry : s.stack) {
            JsonObject o = stack.add<JsonObject>();
            o["function"] = entry.function;
            o["line"] = entry.line;
        }
        return reply_ok(id, d);
    }
    if (!script_runner::active()) return reply_err(id, "bad_args", "nessun programma aperto sul Polpo");
    if (c == "script.stop") {
        script_runner::stop();
    } else if (c == "script.pause") {
        script_runner::pause();
    } else if (c == "script.resume") {
        script_runner::resume();
    } else if (c == "script.step") {
        const std::string mode = a["mode"] | "into";
        if (mode != "into" && mode != "over" && mode != "out") return reply_err(id, "bad_args", "mode deve essere into, over o out");
        script_runner::step(mode == "over" ? polpo::script::StepMode::Over
                            : mode == "out" ? polpo::script::StepMode::Out
                                            : polpo::script::StepMode::Into);
    } else if (c == "script.breakpoints") {
        JsonArrayConst lines = a["lines"];
        if (lines.isNull() || lines.size() > 32) return reply_err(id, "bad_args", "lines dev'essere un elenco di al massimo 32 righe");
        std::vector<uint16_t> list;
        for (JsonVariantConst v : lines) list.push_back(v.as<uint16_t>());
        script_runner::set_breakpoints(list);
    } else {
        return reply_err(id, "unknown_cmd", "comando non gestito");
    }
    reply_ok(id);
}

// ---------------- smistamento ----------------

void handle(polpo::link::Request& r) {
    const uint32_t id = r.id;
    const std::string& c = r.cmd;
    JsonObjectConst a = r.args();
    last_cmd = c;
    ++commands_done;
    if (c == "hello") {
        client_name = a["client"] | "Polpo Studio";
        if (session.active()) {  // già collegato da questo canale (dall'altro: busy, vedi canali.h)
            JsonDocument d;
            fill_info(d);
            return reply_ok(id, d);
        }
        Port* port = reply_to;
        const bool ble = port->channel() == Channel::Ble;
        ask(ble ? "Collegare via Bluetooth?" : "Collegare al PC?",
            "\"" + client_name + "\" chiede di controllare il Polpo " + (ble ? "via Bluetooth" : "via USB") + ". Accetti?", id,
            [id, port](bool yes) {
                if (!yes) return reply_err(id, "denied", "collegamento rifiutato sul Polpo");
                if (!port->connected()) return;  // il Bluetooth è caduto mentre si decideva
                session.open(port->channel());
                session_connection = port->connection();
                last_rx_ms = millis();
                settings::add_xp(1);
                nav.pop_to_root();  // chiude le app aperte: liberano la porta Grove
                nav.push(std::unique_ptr<Screen>(new LinkScreen()));
                JsonDocument d;
                fill_info(d);
                reply_ok(id, d);
            });
        return;
    }
    if (c == "info") {
        JsonDocument d;
        fill_info(d);
        return reply_ok(id, d);
    }
    if (c == "bye") {
        reply_ok(id);
        return end_session_from_pc();
    }
    if (c == "diag") {
        JsonDocument d;
        fill_info(d);
        bool sd_ok = false;
        if (storage::ok()) {
            const std::string p = "/polpo/logs/link_test.txt", v = "polpo " + std::to_string(millis());
            std::string back;
            sd_ok = storage::write_text(p, v) && storage::read_text(p, back) && back == v;
            storage::remove(p);
        }
        d["sd_test"] = sd_ok;
        JsonArray i2c = d["i2c"].to<JsonArray>();
        for (uint8_t addr : grove::i2c_scan()) i2c.add(addr);
        grove::release();
        return reply_ok(id, d);
    }
    if (c == "fs.list") return cmd_fs_list(id, a);
    if (c == "fs.read") return cmd_fs_read(id, a);
    if (c == "fs.write") return cmd_fs_write(id, a);
    if (c == "fs.delete") return cmd_fs_delete(id, a);
    if (c == "ir.send") return cmd_ir_send(id, a);
    if (c == "ir.learn.start") {
        if (!ir::rx_start()) return reply_err(id, "no_hardware", "ricevitore IR non pronto");
        ir_learn_on = true;
        activity = "In ascolto IR (IR Unit)";
        return reply_ok(id);
    }
    if (c == "ir.learn.stop") {
        ir_learn_on = false;
        ir::rx_end();
        activity.clear();
        return reply_ok(id);
    }
    if (c == "rf.rx.start") {
        rf_raw_on = false;
        rf433::raw_end();
        rf433::rx_begin();
        rf_rx_on = true;
        activity = "In ascolto a 433,92 MHz";
        return reply_ok(id);
    }
    if (c == "rf.rx.stop") {
        rf_rx_on = false;
        rf433::rx_end();
        activity.clear();
        return reply_ok(id);
    }
    if (c == "rf.raw.start") {
        rf_rx_on = false;
        rf433::rx_end();
        rf433::raw_begin();
        rf_raw_on = true;
        activity = "Registrazione RAW a 433,92 MHz";
        return reply_ok(id);
    }
    if (c == "rf.raw.snapshot") return cmd_rf_raw_snapshot(id);
    if (c == "rf.raw.stop") {
        rf_raw_on = false;
        rf433::raw_end();
        activity.clear();
        return reply_ok(id);
    }
    if (c == "rf.tx") return cmd_rf_tx(id, a);
    if (c.compare(0, 7, "script.") == 0) return cmd_script(id, c, a);
    if (c == "nfc.read") return cmd_nfc_read(id);
    if (c == "nfc.write_ndef") return cmd_nfc_write_ndef(id, a);
    if (c == "wids.start") return cmd_wids_start(id, a);
    if (c == "wids.stop") {
        if (wids_runner::owner() == wids_runner::Owner::Link) {
            wids_runner::stop();
            activity.clear();
        }
        return reply_ok(id);
    }
    if (c == "wids.state") {
        JsonDocument d;
        polpo::wids::state_to_json(wids_runner::sentinella(), wids_runner::active(), wids_runner::channel(), d);
        return reply_ok(id, d);
    }
    if (c == "net.saved") {
        JsonDocument d;
        JsonArray arr = d["networks"].to<JsonArray>();
        for (const auto& n : rete_runner::saved()) {  // nomi e «tua»: le password non escono mai dal Polpo
            JsonObject o = arr.add<JsonObject>();
            o["ssid"] = n.ssid;
            o["mine"] = n.mine;
        }
        return reply_ok(id, d);
    }
    if (c == "net.save") return cmd_net_save(id, a);
    if (c == "net.forget") {
        if (!rete_runner::forget(a["ssid"] | "")) return reply_err(id, "bad_args", "rete non salvata");
        return reply_ok(id);
    }
    if (c == "net.connect") return cmd_net_connect(id, a);
    if (c == "net.disconnect") {
        rete_runner::disconnect();
        return reply_ok(id);
    }
    if (c == "net.info") {
        JsonDocument d;
        fill_net_info(d);
        return reply_ok(id, d);
    }
    if (c == "net.discover") return cmd_net_discover(id);
    if (c == "net.ports") return cmd_net_ports(id, a);
    if (c == "net.ping") return cmd_net_ping(id, a);
    if (c == "net.dns") return cmd_net_dns(id, a);
    if (c == "ui.profile") return cmd_ui_profile(id, a);
    if (c == "wifi.scan") {
        // La radio sta ascoltando per la Sentinella: una scansione la farebbe saltare da un canale all'altro.
        if (wids_runner::active()) return reply_err(id, "busy", "la Sentinella Wi-Fi sta ascoltando: fermala con wids.stop");
        net::scan_radio_on();  // collegato a una rete: la scansione non la stacca
        if (WiFi.scanNetworks(true, true) != WIFI_SCAN_RUNNING) return reply_err(id, "io_error", "scansione non avviata");
        pending.kind = Pending::Wifi;
        pending.id = id;
        pending.port = reply_to;
        activity = "Scansione Wi-Fi";
        return;
    }
    if (c == "ble.scan") {
        uint32_t ms = a["ms"] | 4000u;
        if (ms > 10000) ms = 10000;
        if (!ble::scan_start(ms)) return reply_err(id, "io_error", "Bluetooth non disponibile");
        pending.kind = Pending::Ble;
        pending.id = id;
        pending.port = reply_to;
        activity = "Scansione Bluetooth";
        return;
    }
    if (c == "gpio.i2c_scan") {
        JsonDocument d;
        JsonArray arr = d["devices"].to<JsonArray>();
        for (uint8_t addr : grove::i2c_scan()) {
            JsonObject o = arr.add<JsonObject>();
            o["addr"] = addr;
            o["name"] = grove::i2c_device_name(addr);
        }
        grove::release();
        return reply_ok(id, d);
    }
    if (c == "gpio.pins") {
        grove::use_gpio();
        JsonDocument d;
        d["g1"] = digitalRead(pins::kGroveWhite);
        d["g2"] = digitalRead(pins::kGroveYellow);
        grove::release();
        return reply_ok(id, d);
    }
    reply_err(id, "unknown_cmd", "comando non gestito");
}

void stop_all_hardware() {
    rf_rx_on = rf_raw_on = ir_learn_on = false;
    rf433::rx_end();
    rf433::raw_end();
    ir::rx_end();
    ir::tx_end();
    nfc::end();
    ble::end();
    wids_runner::stop();  // la Sentinella accesa dal PC (spegne anche la modalità promiscua)
    rete_runner::disconnect();  // il Wi-Fi in stazione e i lavori di rete
    WiFi.mode(WIFI_OFF);
    grove::release();
    activity.clear();
}

void poll_events(uint32_t now) {
    if (rf_rx_on) {
        polpo::RcCode code;
        if (rf433::rx_poll(code)) {
            // Un telecomando ripete il codice: un evento ogni 400 ms al massimo per lo stesso valore.
            if (code.value != last_code.value || code.bits != last_code.bits || now - last_code_ms > 400) {
                JsonDocument d;
                d["protocol"] = code.protocol;
                d["bits"] = code.bits;
                d["value"] = polpo::to_hex(polpo::be_to_bytes(code.value, 8), 0);
                d["pulse_us"] = code.pulse_us;
                emit("rf.code", d);
            }
            last_code = code;
            last_code_ms = now;
        }
    }
    if (ir_learn_on) {
        std::vector<uint32_t> dur;
        if (ir::rx_poll(dur)) {
            polpo::IrSignal sig;
            JsonDocument d;
            if (polpo::ir_decode(dur, sig)) {
                d["protocol"] = polpo::ir_protocol_info(sig.protocol).name;
                d["address"] = sig.address;
                d["command"] = sig.command;
            } else {
                d["raw"] = true;
                JsonArray arr = d["timings"].to<JsonArray>();
                for (size_t i = 0; i < dur.size() && i < 300; ++i) arr.add(dur[i]);
            }
            emit("ir.learned", d);
            ir::rx_start();
        }
    }
    if (wids_runner::owner() == wids_runner::Owner::Link && now - wids_stats_ms >= 2000) {
        wids_stats_ms += 2000;
        if (now - wids_stats_ms >= 2000) wids_stats_ms = now;  // il ciclo era fermo: niente raffica di eventi
        JsonDocument d;
        polpo::wids::stats_to_json(*wids_runner::sentinella(), wids_runner::channel(), d);
        emit("wids.stats", d);
    }
}

}  // namespace

void begin() {
    script_runner::set_listener(script_runner::kLinkListener, on_script_event);
    Serial.setRxBufferSize(4096);
    Serial.setTxTimeoutMs(20);  // senza PC in ascolto non si blocca l'interfaccia
    if (settings::get().ble_link) ble_start();  // se non parte resta spento: le Impostazioni lo diranno
}

bool set_ble(bool on) {
    if (!on) {
        ble_stop();  // una sessione via Bluetooth finisce al giro dopo, come se il collegamento fosse caduto
        return true;
    }
    return ble_start();
}

bool forget_ble_devices() {
    const bool ok = ble::forget_bonds();
    ble::link_disconnect();  // chi è collegato adesso ha appena perso il legame
    return ok;
}

bool session_active() { return session.active(); }

void on_link_screen_closed() {
    if (!session.active()) return;
    Port& p = port_of(session.owner());
    session.close();
    stop_all_hardware();
    JsonDocument d;
    d["reason"] = "closed_on_device";
    p.write_line(polpo::link::make_event("link.closed", d));
}

void poll(uint32_t now) {
    for (Input& in : inputs) {
        in.port->poll(now);
        if (in.port->connection() != in.connection) {  // un nuovo collegamento comincia da una riga vuota
            in.connection = in.port->connection();
            in.framer = polpo::link::LineFramer();
        }
        uint8_t buf[512];  // byte letti per giro e per canale: l'interfaccia resta reattiva
        const size_t n = in.port->read(buf, sizeof buf);
        for (size_t i = 0; i < n; ++i) {
            const auto res = in.framer.feed(static_cast<char>(buf[i]));
            if (res == polpo::link::LineFramer::Result::None) continue;
            reply_to = in.port;
            if (res == polpo::link::LineFramer::Result::Overflow) {
                send_line(make_error(0, "line_too_long", "riga oltre 2048 byte"));
                continue;
            }
            const Channel from = in.port->channel();
            if (session.owned_by(from)) last_rx_ms = now;  // conta solo il canale della sessione
            polpo::link::Request r;
            const std::string pre = session.preprocess(in.framer.take(), from, busy(), r);
            if (!pre.empty()) {
                send_line(pre);
            } else {
                handle(r);
            }
        }
    }
    // Il Bluetooth della sessione è caduto (o è un altro collegamento): la sessione finisce.
    if (session.active() && !alive(&port_of(session.owner()), session_connection)) end_session_lost();
    if (pending.kind != Pending::None) reply_to = pending.port;
    switch (pending.kind) {
        case Pending::Wifi: finish_wifi(); break;
        case Pending::Ble: finish_ble(); break;
        case Pending::NfcWrite: finish_nfc_write(); break;
        case Pending::NetConnect: finish_net_connect(); break;
        case Pending::NetJob: finish_net_job(); break;
        default: break;
    }
    if (session.active()) {
        poll_events(now);
        // Polpo Studio invia un ping ogni 10 s: dopo 2 minuti di silenzio il collegamento si chiude.
        if (now - last_rx_ms > 120000 && !busy()) end_session_from_pc();
    }
}

}  // namespace pclink
