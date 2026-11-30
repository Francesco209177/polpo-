// Polpo — app «Wi-Fi › Sentinella»: un sensore che ascolta le trame di gestione Wi-Fi e suona se vede un attacco
// (disconnessioni forzate, reti gemelle, impostori delle tue reti, piogge di reti finte). Solo ascolto: non trasmette
// nulla, non legge il traffico delle reti e non conserva gli indirizzi dei dispositivi delle persone.
// Qui c'è anche la Sentinella in funzione (apps/wids_runner.h), usata pure da Polpo Link.
#include <Arduino.h>

#include <cstdio>
#include <memory>

#include "apps/apps.h"
#include "apps/rete_runner.h"
#include "apps/wids_runner.h"
#include "core/settings.h"
#include "core/sound.h"
#include "core/storage.h"
#include "core/widgets.h"
#include "hal/net.h"
#include "hal/wifi_sniffer.h"
#include "polpo/wifi/channels.h"

using polpo::wids::Alarm;
using polpo::wids::AlarmType;
using polpo::wids::Auth;
using polpo::wids::Bssid;
using polpo::wids::MyNetwork;
using polpo::wids::Network;

// =====================================================================================================
// la Sentinella in funzione
// =====================================================================================================
namespace wids_runner {
namespace {

Owner g_owner = Owner::None;
uint8_t g_setting = 0;
std::unique_ptr<polpo::wids::Sentinella> g_sentinella;
AlarmListener g_listener;
uint32_t g_fps_start = 0, g_fps_count = 0, g_fps = 0;
std::vector<MyNetwork> g_memory_mine;  // senza microSD

}  // namespace

bool start(Owner who, uint8_t channel, const std::vector<MyNetwork>& mine, AlarmListener on_alarm) {
    if (g_owner != Owner::None || who == Owner::None || channel > 13) return false;
    if (net::active()) return false;  // collegato a una rete: la radio è in stazione (vedi Rete)
    // prima la Sentinella, poi la radio: nessuna trama può avere un tempo precedente all'accensione
    g_sentinella.reset(new polpo::wids::Sentinella());
    g_sentinella->reset(millis());
    g_sentinella->set_mine(mine);
    if (!wifi_sniffer::begin(channel)) {
        g_sentinella.reset();
        return false;
    }
    g_owner = who;
    g_setting = channel;
    g_listener = std::move(on_alarm);
    g_fps_start = millis();
    g_fps_count = g_fps = 0;
    return true;
}

void stop() {
    wifi_sniffer::end();
    g_sentinella.reset();  // reti e allarmi non restano in memoria
    g_owner = Owner::None;
    g_listener = nullptr;
    g_fps = g_fps_count = 0;
}

bool active() { return g_owner != Owner::None; }
Owner owner() { return g_owner; }
uint8_t setting() { return g_setting; }
uint8_t channel() { return wifi_sniffer::channel(); }
const polpo::wids::Sentinella* sentinella() { return g_sentinella.get(); }
uint32_t frames_per_second() { return g_fps; }
uint32_t now_ms() { return millis(); }

bool set_channel(uint8_t channel) {
    if (!active() || !wifi_sniffer::set_channel(channel)) return false;
    g_setting = channel;
    g_sentinella->relearn(millis());
    return true;
}

void set_mine(const std::vector<MyNetwork>& mine) {
    if (g_sentinella) g_sentinella->set_mine(mine);
}

void poll(uint32_t now) {
    if (g_owner == Owner::None) return;
    wifi_sniffer::poll(now);
    wifi_sniffer::Frame f;
    for (int n = 0; n < 64 && g_sentinella && wifi_sniffer::next(f); ++n) {
        ++g_fps_count;
        for (const Alarm& a : g_sentinella->feed(f.frame, f.rssi, f.channel, f.ms)) {
            const AlarmListener listener = g_listener;  // l'ascoltatore potrebbe spegnere la Sentinella
            if (listener) listener(a);
        }
    }
    if (now - g_fps_start >= 1000) {
        g_fps = g_fps_count * 1000 / (now - g_fps_start);
        g_fps_count = 0;
        g_fps_start = now;
    }
}

std::vector<MyNetwork> saved_mine() {
    std::string text;
    std::vector<MyNetwork> mine;
    if (storage::ok() && storage::read_text(kMineFile, text, 8 * 1024) && polpo::wids::mine_from_text(text, mine)) {
        g_memory_mine = mine;
        return mine;
    }
    return g_memory_mine;
}

bool save_mine(const std::vector<MyNetwork>& mine) {
    g_memory_mine = mine;
    if (!storage::ok()) return false;
    storage::mkdirs("/polpo/wifi");
    return storage::write_text(kMineFile, polpo::wids::mine_to_text(mine));
}

}  // namespace wids_runner

// =====================================================================================================
// l'app
// =====================================================================================================
namespace {

constexpr const char* kLogFile = "/polpo/logs/sentinella.csv";

std::vector<MyNetwork> g_mine;   // «le mie reti» (copia di lavoro)
uint8_t g_last_setting = 0;      // l'ultimo canale scelto (0 = salto), finché il Polpo è acceso
bool g_save = false;             // «Salva gli allarmi»
uint32_t g_saved_seq = 0;        // gli allarmi di questa accensione già scritti nel registro
Alarm g_banner;
uint32_t g_banner_until = 0;
bool g_banner_on = false;

const char* alarm_title(AlarmType t) {
    switch (t) {
        case AlarmType::Deauth: return "Disconnessioni forzate";
        case AlarmType::Twin: return "Rete gemella";
        case AlarmType::Impostor: return "Impostore";
        default: return "Pioggia di reti finte";
    }
}

const char* alarm_explain(AlarmType t) {
    switch (t) {
        case AlarmType::Deauth:
            return "Arrivano molte trame di disconnessione a nome di questa rete: è il modo per staccare i "
                   "dispositivi dal Wi-Fi, a volte per spingerli verso una rete falsa. Se è la tua rete, attiva sul "
                   "router la protezione delle trame di gestione (PMF, 802.11w; c'è sempre con WPA3).";
        case AlarmType::Twin:
            return "Una rete ha lo stesso nome di un'altra ma è meno protetta (per esempio aperta invece che con "
                   "password). Può essere una rete falsa per spiare chi si collega: non usarla.";
        case AlarmType::Impostor:
            return "Una delle tue reti è trasmessa da un router che non è nel tuo elenco. Se non hai aggiunto un "
                   "router o un ripetitore, non collegarti.";
        default:
            return "Sono comparse molte reti nuove in poco tempo: di solito sono reti finte, create apposta per "
                   "confondere telefoni e computer.";
    }
}

const char* auth_label(Auth a) {
    switch (a) {
        case Auth::Open: return "aperta";
        case Auth::Wep: return "WEP (insicura)";
        case Auth::Wpa: return "WPA";
        case Auth::Wpa2: return "WPA2";
        case Auth::Wpa3: return "WPA3";
        default: return "non chiara";
    }
}

std::string ago(uint32_t ms) {
    const uint32_t s = ms / 1000;
    return s < 120 ? std::to_string(s) + " s fa" : std::to_string(s / 60) + " min fa";
}

std::string network_name(const std::string& ssid, const Bssid& b) {
    return ssid.empty() ? polpo::wids::bssid_text(b) : "\"" + ssid + "\"";
}

uint32_t since_start() {
    const auto* s = wids_runner::sentinella();
    return s ? s->elapsed_ms(millis()) : 0;
}

// ---------------- registro degli allarmi ----------------

bool append_alarm(const Alarm& a) {
    if (a.seq <= g_saved_seq) return true;
    if (!storage::append_text(kLogFile, polpo::wids::alarm_csv(a))) return false;
    g_saved_seq = a.seq;
    return true;
}

bool start_saving() {
    if (!storage::ok()) return false;
    storage::mkdirs(storage::kLogDir);
    if (!storage::exists(kLogFile) && !storage::write_text(kLogFile, polpo::wids::kAlarmCsvHeader)) return false;
    if (const auto* s = wids_runner::sentinella())
        for (const Alarm& a : s->alarms())
            if (!append_alarm(a)) return false;
    return true;
}

void on_alarm(const Alarm& a) {
    sound::error();
    g_banner = a;
    g_banner_until = millis() + 6000;
    g_banner_on = true;
    if (g_save && !append_alarm(a)) g_save = false;  // microSD tolta o piena: si smette di scrivere
}

// L'ultimo allarme per 6 secondi: un riquadro rosso sul quadro principale, una striscia rossa al posto dei tasti
// sulle altre schermate della Sentinella (così non copre gli elenchi).
bool banner_visible() { return g_banner_on && static_cast<int32_t>(g_banner_until - millis()) > 0; }

void draw_banner(bool big = false) {
    if (!banner_visible()) return;
    if (!big) {
        const int y = ui::kH - ui::kFooterH - 3;
        ui::c().fillRect(0, y, ui::kW, ui::kH - y, ui::kErr);
        ui::text(4, y + 1, ui::ellipsize(std::string("ALLARME: ") + alarm_title(g_banner.type), ui::kW - 8), ui::kFg);
        return;
    }
    const int y = ui::kContentY + 28;
    ui::panel(4, y, ui::kW - 8, 44, ui::kErr);
    ui::text(10, y + 4, std::string("ALLARME: ") + alarm_title(g_banner.type), ui::kFg);
    ui::text(10, y + 22, ui::ellipsize(network_name(g_banner.ssid, g_banner.bssid), ui::kW - 70), ui::kFg);
    ui::text_right(ui::kW - 10, y + 22, "c" + std::to_string(g_banner.channel), ui::kFg);
}

// ---------------- le mie reti ----------------

void apply_mine(const std::string& done_text) {
    const bool on_sd = wids_runner::save_mine(g_mine);
    wids_runner::set_mine(g_mine);
    show_message("Le mie reti",
                 done_text + (on_sd ? "\nSalvate in /polpo/wifi/mie_reti.json."
                                    : "\nSenza microSD restano solo finché il Polpo è acceso."),
                 on_sd ? ui::kOk : ui::kWarn);
}

void add_to_mine(const std::string& ssid, const Bssid& b) {
    const std::string name = "\"" + ssid + "\"";
    for (auto& m : g_mine) {
        if (m.ssid != ssid) continue;
        for (const auto& x : m.bssids)
            if (x == b) return show_message("Le mie reti", name + " con questo BSSID c'è già.");
        if (m.bssids.size() >= polpo::wids::kMaxMineBssids) return show_error("Al massimo 4 BSSID (router) per rete.");
        m.bssids.push_back(b);
        sound::ok();
        return apply_mine(name + ": aggiunto il router " + polpo::wids::bssid_text(b) + ".");
    }
    if (g_mine.size() >= polpo::wids::kMaxMine) return show_error("Al massimo 8 reti: togline una prima.");
    g_mine.push_back({ssid, {b}});
    sound::ok();
    apply_mine(name + " aggiunta (router " + polpo::wids::bssid_text(b) + ").");
}

// ---------------- schermate ----------------

class AlarmListScreen : public MenuScreen {
public:
    AlarmListScreen() : MenuScreen("Allarmi", {}, "OK dettagli   ` indietro") { empty_text_ = "Nessun allarme"; }
    void on_enter() override { rebuild(); }
    void tick(uint32_t now) override {
        if (now - last_ < 1000) return;
        last_ = now;
        rebuild();
    }
    uint32_t redraw_interval_ms() const override { return banner_visible() ? 300 : 0; }
    void draw() override {
        MenuScreen::draw();
        draw_banner();
    }

private:
    void rebuild() {
        const auto* s = wids_runner::sentinella();
        std::vector<MenuItem> items;
        if (s) {
            const uint32_t now = s->elapsed_ms(millis());
            const auto& list = s->alarms();
            for (auto it = list.rbegin(); it != list.rend(); ++it) {  // dal più recente
                const Alarm a = *it;
                items.push_back({std::string(alarm_title(a.type)) + " " + network_name(a.ssid, a.bssid), ago(now - a.t_ms),
                                 [a] {
                                     char b[200];
                                     std::snprintf(b, sizeof b,
                                                   "Rete: %s\nBSSID: %s\nCanale: %u   Segnale: %d dBm\nTrame: %u\n"
                                                   "Dopo %u s dall'accensione\n\n",
                                                   a.ssid.empty() ? "(senza nome)" : a.ssid.c_str(),
                                                   polpo::wids::bssid_text(a.bssid).c_str(), a.channel, a.rssi,
                                                   static_cast<unsigned>(a.count), static_cast<unsigned>(a.t_ms / 1000));
                                     show_message(alarm_title(a.type), std::string(b) + alarm_explain(a.type), ui::kErr);
                                 },
                                 ui::kErr});
            }
        }
        const int sel = model_.selected;
        set_items(items);
        model_.select(sel);
    }
    uint32_t last_ = 0;
};

class ChannelsScreen : public Screen {
public:
    explicit ChannelsScreen(uint8_t sel) : sel_(sel >= 1 && sel <= 13 ? sel : 6) {}
    uint32_t redraw_interval_ms() const override { return 500; }
    void on_event(const InputEvent& ev) override {
        if (ev.key == Key::Back || ev.key == Key::Backspace || ev.key == Key::Ok) nav.pop();
        else if (ev.key == Key::Left) sel_ = sel_ == 1 ? 13 : sel_ - 1;
        else if (ev.key == Key::Right) sel_ = sel_ == 13 ? 1 : sel_ + 1;
    }
    void draw() override {
        ui::header("Canali (Sentinella)", ui::kAccent2);
        const auto* s = wids_runner::sentinella();
        std::vector<polpo::WifiSeen> seen;
        if (s)
            for (const Network& n : s->networks()) seen.push_back({n.channel, n.rssi});
        const polpo::ChannelLoad load = polpo::wifi_channel_load(seen);
        auto& g = ui::c();
        const int base = ui::kContentY + 80, top = ui::kContentY + 16, w = 16, gap = 1, x0 = 10;
        const float maxv = load.max_load > 0.5f ? load.max_load : 0.5f;
        const uint8_t now_ch = wids_runner::channel();
        for (int ch = 1; ch <= 13; ++ch) {
            const int x = x0 + (ch - 1) * (w + gap);
            const int h = static_cast<int>((base - top) * load.load[ch] / maxv);
            const uint16_t col = load.load[ch] > maxv * 0.66f ? ui::kErr : ui::kAccent2;
            if (h > 0) g.fillRect(x, base - h, w, h, col);
            if (ch == sel_) g.drawRect(x - 1, top - 2, w + 2, base - top + 3, ui::kFg);
            if (ch == now_ch) g.fillRect(x, base + 13, w, 2, ui::kAccent);  // in ascolto adesso
            g.setFont(&fonts::Font0);
            g.setTextColor(ch == sel_ ? ui::kFg : ui::kDim);
            g.drawString(std::to_string(ch).c_str(), x + 3, base + 3);
            g.setFont(&fonts::efontCN_12);
        }
        const polpo::wids::ChannelStats st = s ? s->channel_stats(sel_) : polpo::wids::ChannelStats{};
        char b[64];
        std::snprintf(b, sizeof b, "Canale %u: %u reti, %u trame", sel_, static_cast<unsigned>(st.networks),
                      static_cast<unsigned>(st.frames));
        ui::text(6, ui::kContentY + 1, b, ui::kOk);
        ui::footer(", / canale   ` indietro");
        draw_banner();
    }

private:
    uint8_t sel_;
};

class NetworksScreen : public MenuScreen {
public:
    NetworksScreen() : MenuScreen("Reti viste", {}, "OK azioni   ` indietro") { empty_text_ = "Nessuna rete sentita"; }
    void on_enter() override { rebuild(); }
    void on_resume() override { rebuild(); }
    void tick(uint32_t now) override {
        if (now - last_ < 2000) return;
        last_ = now;
        rebuild();
    }
    uint32_t redraw_interval_ms() const override { return banner_visible() ? 300 : 0; }
    void draw() override {
        MenuScreen::draw();
        draw_banner();
    }

private:
    void rebuild() {
        const auto* s = wids_runner::sentinella();
        std::vector<MenuItem> items;
        if (s) {
            for (const Network* p : s->networks_by_signal()) {
                const Network n = *p;
                const bool mine = s->is_mine(n);
                char r[16];
                std::snprintf(r, sizeof r, "c%u %d", n.channel, n.rssi);
                items.push_back({n.ssid.empty() ? "(rete nascosta)" : n.ssid, r, [n, mine] { actions(n, mine); },
                                 mine ? ui::kOk : (n.auth == Auth::Open || n.auth == Auth::Wep ? ui::kWarn : ui::kFg)});
            }
        }
        const int sel = model_.selected;
        set_items(items);
        model_.select(sel);
    }
    static void details(const Network& n, bool mine) {
        char b[220];
        std::snprintf(b, sizeof b, "Nome: %s\nBSSID: %s\nCanale: %u\nSegnale: %d dBm\nSicurezza: %s\nTrame: %u%s",
                      n.ssid.empty() ? "(nascosta)" : n.ssid.c_str(), polpo::wids::bssid_text(n.bssid).c_str(), n.channel,
                      n.rssi, auth_label(n.auth), static_cast<unsigned>(n.frames), mine ? "\nÈ una delle tue reti." : "");
        show_message("Rete", b);
    }
    static void actions(const Network& n, bool mine) {
        std::vector<MenuItem> items = {{"Dettagli", "", [n, mine] { details(n, mine); }}};
        if (!n.ssid.empty() && !mine)
            items.push_back({"Aggiungi alle mie reti", "", [n] {
                                 nav.pop();
                                 add_to_mine(n.ssid, n.bssid);
                             }});
        open<MenuScreen>(n.ssid.empty() ? "(rete nascosta)" : n.ssid, items);
    }
    uint32_t last_ = 0;
};

class MyNetworksScreen : public MenuScreen {
public:
    MyNetworksScreen()
        : MenuScreen("Le mie reti", {}, storage::ok() ? "OK gestisci   ` indietro" : "Senza microSD: solo in memoria") {
        empty_text_ = "Aggiungile da \"Reti viste\"";
    }
    void on_enter() override { rebuild(); }
    void on_resume() override { rebuild(); }
    void draw() override {
        MenuScreen::draw();
        draw_banner();
    }
    uint32_t redraw_interval_ms() const override { return banner_visible() ? 300 : 0; }

private:
    void rebuild() {
        std::vector<MenuItem> items;
        for (size_t i = 0; i < g_mine.size(); ++i) {
            const MyNetwork m = g_mine[i];
            items.push_back({m.ssid, std::to_string(m.bssids.size()) + " BSSID", [m] { manage(m); }, ui::kOk});
        }
        set_items(items);
    }
    static void manage(const MyNetwork& m) {
        std::string list;
        for (const auto& b : m.bssids) list += polpo::wids::bssid_text(b) + "\n";
        std::vector<MenuItem> items = {
            {"Router (BSSID)", "", [m, list] { show_message(m.ssid, list + "Se la rete compare con un altro BSSID, la Sentinella suona."); }},
            {"Togli dalle mie reti", "", [m] {
                 const std::string ssid = m.ssid;
                 ask_confirm("Togliere?", "Togliere \"" + ssid + "\" dalle tue reti?", [ssid](bool yes) {
                     if (!yes) return;
                     nav.pop();  // il menu della rete
                     for (auto it = g_mine.begin(); it != g_mine.end(); ++it)
                         if (it->ssid == ssid) {
                             g_mine.erase(it);
                             break;
                         }
                     apply_mine("\"" + ssid + "\" tolta.");
                 });
             }},
        };
        open<MenuScreen>(m.ssid, items);
    }
};

void toggle_save() {
    if (g_save) {
        g_save = false;
        return show_message("Salva gli allarmi", "Non salvo più gli allarmi.");
    }
    if (!start_saving()) return show_error("Serve la microSD.");
    g_save = true;
    sound::ok();
    show_message("Salva gli allarmi", std::string("Gli allarmi vanno in ") + kLogFile + " (solo gli allarmi: tempo, tipo, rete, "
                 "BSSID, canale, trame).", ui::kOk);
}

void open_channels() { open<ChannelsScreen>(wids_runner::channel()); }

class WidsMenuScreen : public MenuScreen {
public:
    WidsMenuScreen() : MenuScreen("Sentinella") {}
    void on_enter() override { rebuild(); }
    void on_resume() override { rebuild(); }

private:
    void rebuild() {
        const auto* s = wids_runner::sentinella();
        std::vector<MenuItem> items = {
            {"Allarmi", std::to_string(s ? s->alarms().size() : 0), [] { open<AlarmListScreen>(); }},
            {"Canali", "", open_channels},
            {"Reti viste", std::to_string(s ? s->networks().size() : 0), [] { open<NetworksScreen>(); }},
            {"Le mie reti", std::to_string(g_mine.size()), [] { open<MyNetworksScreen>(); }},
            {"Salva gli allarmi", g_save ? "sì" : "no", toggle_save},
            {"Cosa fa", "", [] {
                 show_message("Sentinella Wi-Fi",
                              "Ascolta le trame di gestione delle reti Wi-Fi intorno e suona se vede:\n"
                              "- disconnessioni forzate (molte deauth per una rete in 2 s);\n"
                              "- una rete gemella meno protetta (stesso nome, altro router);\n"
                              "- una delle tue reti da un router che non è suo;\n"
                              "- molte reti nuove insieme (reti finte).\n"
                              "Non trasmette niente, non legge il traffico e non conserva gli indirizzi di telefoni e "
                              "computer: solo nome, router (BSSID), sicurezza e canale delle reti.\n"
                              ", / sul quadro sceglie il canale: tutti (salto ogni 250 ms) o uno fisso, più sicuro "
                              "per sorvegliare la tua rete.");
             }},
        };
        const int sel = model_.selected;
        set_items(items);
        model_.select(sel);
    }
};

class WidsScreen : public Screen {
public:
    void on_enter() override {
        g_banner_on = false;
        g_save = false;  // «Salva gli allarmi» vale per un ascolto alla volta
        g_saved_seq = 0;
        if (net::active()) {  // Wi-Fi in stazione e Sentinella non vanno insieme: la radio è una sola
            busy_ssid_ = rete_runner::ssid();
            return;
        }
        g_mine = wids_runner::saved_mine();
        ok_ = wids_runner::start(wids_runner::Owner::App, g_last_setting, g_mine, on_alarm);
        if (!ok_ && g_last_setting != 0) {  // il canale scelto l'altra volta non va più: si riparte dal salto
            g_last_setting = 0;
            ok_ = wids_runner::start(wids_runner::Owner::App, 0, g_mine, on_alarm);
        }
        if (ok_) settings::add_xp(1);
    }
    void on_exit() override {
        if (wids_runner::owner() == wids_runner::Owner::App) wids_runner::stop();
        g_banner_on = false;
    }
    uint32_t redraw_interval_ms() const override { return banner_visible() ? 250 : 500; }
    void on_event(const InputEvent& ev) override {
        if (ev.key == Key::Back || ev.key == Key::Backspace) {
            nav.pop();
            return;
        }
        if (!ok_) return;
        if (ev.key == Key::Left || ev.key == Key::Right) {
            const uint8_t cur = wids_runner::setting();
            const uint8_t next = ev.key == Key::Right ? (cur == 13 ? 0 : cur + 1) : (cur == 0 ? 13 : cur - 1);
            if (wids_runner::set_channel(next)) g_last_setting = next;
            else sound::error();
        } else if (ev.key == Key::Ok) {
            open<WidsMenuScreen>();
        } else if (ev.ch == 'a') {
            open<AlarmListScreen>();
        } else if (ev.ch == 'g') {
            open_channels();
        } else if (ev.ch == 'r') {
            open<NetworksScreen>();
        } else if (ev.ch == 'm') {
            open<MyNetworksScreen>();
        } else if (ev.ch == 's') {
            toggle_save();
        }
    }
    void draw() override {
        ui::header("Sentinella Wi-Fi", ui::kAccent2);
        ui::text(6, ui::kContentY + 2, "Solo ascolto: non trasmette nulla.", ui::kDim);
        const auto* s = wids_runner::sentinella();
        if (!busy_ssid_.empty()) {
            ui::wrap(6, ui::kContentY + 24, ui::kW - 12,
                     "Il Polpo è collegato alla rete \"" + busy_ssid_ +
                         "\": la Sentinella non si accende. Scollegalo prima (app Rete, Scollega).",
                     ui::kWarn, 14, 5);
            ui::footer("` indietro");
            return;
        }
        if (!ok_ || !s) {
            ui::wrap(6, ui::kContentY + 24, ui::kW - 12, "Wi-Fi non disponibile: la radio non è partita.", ui::kErr);
            ui::footer("` indietro");
            return;
        }
        const uint8_t setting = wids_runner::setting();
        char b[64];
        std::snprintf(b, sizeof b, "Canale %u", wids_runner::channel());
        ui::text(6, ui::kContentY + 19, b, ui::kFg);
        ui::text_right(ui::kW - 6, ui::kContentY + 19, setting == 0 ? "tutti (salto)" : "fisso", ui::kAccent2);
        std::snprintf(b, sizeof b, "Trame/s %u", static_cast<unsigned>(wids_runner::frames_per_second()));
        ui::text(6, ui::kContentY + 35, b);
        std::snprintf(b, sizeof b, "trame %u", static_cast<unsigned>(s->frames()));
        ui::text_right(ui::kW - 6, ui::kContentY + 35, b, ui::kDim);
        std::snprintf(b, sizeof b, "Reti %u", static_cast<unsigned>(s->networks().size()));
        ui::text(6, ui::kContentY + 51, b);
        std::snprintf(b, sizeof b, "allarmi %u", static_cast<unsigned>(s->alarms_total()));
        ui::text_right(ui::kW - 6, ui::kContentY + 51, b, s->alarms_total() ? ui::kErr : ui::kDim);
        if (g_save) ui::text_right(ui::kW - 6, ui::kContentY + 70, "salvo su SD", ui::kWarn);
        if (s->alarms().empty()) {
            ui::text(6, ui::kContentY + 70, "Nessun allarme", ui::kOk);
        } else {
            const Alarm& a = s->alarms().back();
            ui::text(6, ui::kContentY + 70, std::string("Ultimo: ") + alarm_title(a.type), ui::kErr);
            ui::text(6, ui::kContentY + 86, ui::ellipsize(network_name(a.ssid, a.bssid), ui::kW - 80), ui::kFg);
            ui::text_right(ui::kW - 6, ui::kContentY + 86, ago(since_start() - a.t_ms), ui::kDim);
        }
        ui::footer("OK menu   , / canale   ` esci");
        draw_banner(true);
    }

private:
    bool ok_ = false;
    std::string busy_ssid_;  // collegato a questa rete: Sentinella spenta
};

}  // namespace

void open_wids_app() { open<WidsScreen>(); }
