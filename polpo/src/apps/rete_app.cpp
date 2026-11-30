// Polpo — app «Rete»: il Polpo si collega come un telefono alle reti SALVATE (al massimo 8), con la password scritta
// sul Polpo (mostrata solo come puntini) e la risposta a «È una rete tua?». Collegato, offre: informazioni, i
// dispositivi della rete con i loro nomi, le porte comuni di un dispositivo, ping con grafico e DNS.
// Dispositivi e porte solo sulla TUA rete privata e solo nel /24 del Polpo (polpo/rete/indirizzi.h): altrimenti la
// schermata spiega perché no. Il lavoro vero lo fa apps/rete_runner (lo stesso dei comandi net.* di Polpo Link).
#include <Arduino.h>

#include <cstdio>

#include "apps/apps.h"
#include "apps/rete_runner.h"
#include "apps/wifi_scan.h"
#include "core/settings.h"
#include "core/sound.h"
#include "core/widgets.h"
#include "hal/net.h"

using polpo::rete::format_ipv4;
using polpo::rete::SavedNetwork;
using polpo::rete::Verdict;

namespace {

constexpr const char* kNotConnected = "Il Polpo non è collegato a una rete: prima scegli Collega.";

bool connected() { return net::state() == net::State::Connected; }

void open_info();

// ---------------- collegamento ----------------

class ConnectScreen : public Screen {
public:
    explicit ConnectScreen(std::string ssid) : ssid_(std::move(ssid)) {}
    void on_enter() override {
        start_ = millis();
        const rete_runner::Refusal r = rete_runner::connect(ssid_);
        if (r != rete_runner::Refusal::None) {
            error_ = rete_runner::refusal_text(r);
            sound::error();
        }
    }
    uint32_t redraw_interval_ms() const override { return 250; }
    void tick(uint32_t) override {
        if (!error_.empty() || done_) return;
        if (net::state() == net::State::Connected) {
            done_ = true;
            sound::ok();
            settings::add_xp(1);
            nav.pop();
            open_info();
        } else if (net::state() == net::State::Failed) {
            error_ = net::failure();
            sound::error();
        }
    }
    void on_event(const InputEvent& ev) override {
        if (ev.key == Key::Back || ev.key == Key::Backspace) {
            if (error_.empty()) rete_runner::disconnect();  // annullato mentre si collegava
            nav.pop();
        } else if (ev.key == Key::Ok && !error_.empty()) {
            nav.pop();
        }
    }
    void draw() override {
        ui::header("Collegamento", ui::kAccent2);
        ui::text(6, ui::kContentY + 4, ui::ellipsize(ssid_, ui::kW - 12), ui::kFg);
        if (!error_.empty()) {
            ui::text(6, ui::kContentY + 26, "Non collegato:", ui::kErr);
            ui::wrap(6, ui::kContentY + 42, ui::kW - 12, error_, ui::kErr, 14, 3);
            ui::wrap(6, ui::kContentY + 68, ui::kW - 12, "Controlla la rete e la password in Reti salvate.", ui::kDim, 13, 2);
            ui::footer("OK chiudi");
            return;
        }
        const uint32_t s = (millis() - start_) / 1000;
        ui::text(6, ui::kContentY + 26, "Collegamento in corso... " + std::to_string(s) + " s", ui::kAccent);
        ui::progress(6, ui::kContentY + 46, ui::kW - 12, 10, static_cast<float>(millis() - start_) / net::kConnectTimeoutMs, ui::kAccent2);
        ui::footer("` annulla");
    }

private:
    std::string ssid_, error_;
    uint32_t start_ = 0;
    bool done_ = false;
};

void connect_to(const std::string& ssid) { open<ConnectScreen>(ssid); }

// ---------------- informazioni ----------------

class InfoScreen : public Screen {
public:
    uint32_t redraw_interval_ms() const override { return 1000; }
    void on_event(const InputEvent& ev) override {
        if (ev.key == Key::Back || ev.key == Key::Backspace || ev.key == Key::Ok) nav.pop();
    }
    void draw() override {
        ui::header("Informazioni di rete", ui::kAccent2);
        const net::Info i = net::info();
        if (!i.connected) {
            const bool connecting = net::state() == net::State::Connecting;
            ui::text(6, ui::kContentY + 6, connecting ? "Collegamento in corso..." : "Non collegato", connecting ? ui::kAccent : ui::kWarn);
            if (net::state() == net::State::Failed) ui::wrap(6, ui::kContentY + 24, ui::kW - 12, net::failure(), ui::kDim, 14, 3);
            ui::text(6, ui::kContentY + 76, "MAC del Polpo  " + i.mac, ui::kDim);
            ui::footer("` indietro");
            return;
        }
        int y = ui::kContentY + 1;
        auto line = [&](const char* k, const std::string& v, uint16_t c = ui::kFg) {
            ui::text(6, y, k, ui::kDim);
            ui::text(72, y, ui::ellipsize(v, ui::kW - 78), c);
            y += 14;
        };
        const auto* saved = rete_runner::find(rete_runner::ssid());
        const bool mine = saved && saved->mine;
        line("Rete", i.ssid, ui::kAccent2);
        ui::text_right(ui::kW - 6, y - 14, mine ? "tua" : "non tua", mine ? ui::kOk : ui::kDim);
        line("Router", i.bssid);
        char b[48];
        std::snprintf(b, sizeof b, "%u    segnale %d dBm", i.channel, i.rssi);
        line("Canale", b);
        const int prefix = polpo::rete::prefix_length(i.mask);
        line("Indirizzo", format_ipv4(i.ip) + (prefix > 0 ? " /" + std::to_string(prefix) : std::string()));
        line("Gateway", format_ipv4(i.gateway));
        std::string dns;
        for (uint32_t d : i.dns) dns += (dns.empty() ? "" : "  ") + format_ipv4(d);
        line("DNS", dns.empty() ? "-" : dns);
        line("MAC", i.mac, ui::kDim);
        ui::footer("` indietro");
    }
};

void open_info() { open<InfoScreen>(); }

// ---------------- reti salvate ----------------

void save_network(const SavedNetwork& n) {
    std::string why;
    const auto r = rete_runner::save(n, why);
    if (r == polpo::rete::SavedList::Put::Added || r == polpo::rete::SavedList::Put::Updated) {
        sound::ok();
        show_message("Rete salvata",
                     "\"" + n.ssid + "\" è salvata" + (n.mine ? " come rete tua." : " (non tua: solo collegamento, ping e DNS).") +
                         "\nLa password resta solo nel Polpo.",
                     ui::kOk);
    } else {
        show_error(why);
    }
}

void ask_mine(const std::string& ssid, const std::string& password) {
    // (il carattere dei titoli non ha le maiuscole accentate: niente «È»)
    open<ConfirmScreen>("Rete tua?",
                        "\"" + ssid + "\" è una rete tua (di casa tua o che gestisci)? Solo sulle tue reti il Polpo "
                                      "cerca dispositivi e porte.",
                        [ssid, password](bool yes) {
                            SavedNetwork n;
                            n.ssid = ssid;
                            n.password = password;
                            n.mine = yes;
                            save_network(n);
                        });
}

void ask_password(const std::string& ssid, bool open_network) {
    if (open_network) return ask_mine(ssid, "");
    open<TextInputScreen>("Password di " + ssid, "", polpo::rete::kMaxPassword, TextInputScreen::Kind::Password,
                          [ssid](const std::string& password) {
                              if (const char* bad = polpo::rete::check_password(password)) return show_error(bad);
                              ask_mine(ssid, password);
                          });
}

bool room_for_one_more() {
    if (rete_runner::saved().size() < polpo::rete::kMaxSaved) return true;
    show_message("Reti salvate", "Ci sono già 8 reti salvate: dimenticane una prima di aggiungerne un'altra.", ui::kWarn);
    return false;
}

class SavedNetworkScreen : public MenuScreen {
public:
    explicit SavedNetworkScreen(std::string ssid) : MenuScreen(ssid), ssid_(std::move(ssid)) { rebuild(); }
    void on_resume() override { rebuild(); }

private:
    void rebuild() {
        const SavedNetwork* n = rete_runner::find(ssid_);
        if (!n) {
            nav.pop();
            return;
        }
        const std::string ssid = ssid_;
        set_items({
            {"Collega", rete_runner::ssid() == ssid ? "collegato" : "", [ssid] { connect_to(ssid); }},
            {"Rete tua", n->mine ? "sì" : "no", [this, ssid] {
                 const SavedNetwork* cur = rete_runner::find(ssid);
                 if (!cur) return;
                 SavedNetwork copy = *cur;
                 copy.mine = !copy.mine;
                 std::string why;
                 rete_runner::save(copy, why);
                 rebuild();
             }},
            {"Cambia password", "", [ssid] {
                 open<TextInputScreen>("Nuova password", "", polpo::rete::kMaxPassword, TextInputScreen::Kind::Password,
                                       [ssid](const std::string& password) {
                                           if (const char* bad = polpo::rete::check_password(password)) return show_error(bad);
                                           const SavedNetwork* cur = rete_runner::find(ssid);
                                           if (!cur) return;
                                           SavedNetwork copy = *cur;
                                           copy.password = password;
                                           save_network(copy);
                                       });
             }},
            {"Dimentica", "", [ssid] {
                 ask_confirm("Dimenticare?", "La rete \"" + ssid + "\" e la sua password vengono cancellate dal Polpo.",
                             [ssid](bool yes) {
                                 if (yes && rete_runner::forget(ssid)) sound::ok();
                             });
             }},
        });
    }
    std::string ssid_;
};

class SavedListScreen : public MenuScreen {
public:
    SavedListScreen() : MenuScreen("Reti salvate") { rebuild(); }
    void on_resume() override { rebuild(); }

private:
    void rebuild() {
        std::vector<MenuItem> items;
        for (const SavedNetwork& n : rete_runner::saved()) {
            const std::string ssid = n.ssid;
            items.push_back({ssid, n.mine ? "tua" : "", [ssid] { open<SavedNetworkScreen>(ssid); }});
        }
        items.push_back({"+ Aggiungi da una scansione", "", [] {
                             if (!room_for_one_more()) return;
                             open_network_picker("Scegli la rete", false, [](const ScannedNetwork& n) { ask_password(n.ssid, n.open); });
                         },
                         ui::kAccent2});
        items.push_back({"+ Aggiungi scrivendo il nome", "", [] {
                             if (!room_for_one_more()) return;
                             open<TextInputScreen>("Nome della rete", "", polpo::rete::kMaxSsidBytes, TextInputScreen::Kind::Any,
                                                   [](const std::string& ssid) {
                                                       if (const char* bad = polpo::rete::check_ssid(ssid)) return show_error(bad);
                                                       ask_password(ssid, false);
                                                   });
                         },
                         ui::kAccent2});
        const int sel = model_.selected;
        set_items(items);
        model_.select(sel);
    }
};

class ConnectPickScreen : public MenuScreen {
public:
    ConnectPickScreen() : MenuScreen("Collega a...") {
        empty_text_ = "Nessuna rete salvata";
        std::vector<MenuItem> items;
        for (const SavedNetwork& n : rete_runner::saved()) {
            const std::string ssid = n.ssid;
            items.push_back({ssid, n.mine ? "tua" : "", [ssid] {
                                 nav.pop();
                                 connect_to(ssid);
                             }});
        }
        set_items(items);
    }

protected:
    void draw_empty() override {
        ui::wrap(6, ui::kContentY + 20, ui::kW - 12, "Nessuna rete salvata: aggiungila prima in Reti salvate.", ui::kDim, 14, 4);
    }
};

// ---------------- porte di un dispositivo ----------------

class PortsScreen : public Screen {
public:
    explicit PortsScreen(uint32_t ip) : ip_(ip) {}
    void on_enter() override {
        const Verdict v = rete_runner::ports_start(ip_);
        if (!v.ok) {
            denied_ = v.reason;
            sound::error();
        } else {
            running_ = true;
        }
    }
    void on_exit() override {
        if (running_) rete_runner::stop_job();
    }
    uint32_t redraw_interval_ms() const override { return running_ ? 150 : 0; }
    void tick(uint32_t) override {
        if (running_ && rete_runner::job() != rete_runner::Job::Ports) {
            running_ = false;
            sound::ok();
            settings::add_xp(1);
            invalidate();
        }
    }
    void on_event(const InputEvent& ev) override {
        if (ev.key == Key::Back || ev.key == Key::Backspace || (!running_ && ev.key == Key::Ok)) nav.pop();
    }
    void draw() override {
        ui::header("Porte di " + format_ipv4(ip_), ui::kAccent2);
        if (!denied_.empty()) {
            ui::text(6, ui::kContentY + 4, "Non si può:", ui::kWarn);
            ui::wrap(6, ui::kContentY + 20, ui::kW - 12, denied_, ui::kFg, 14, 6);
            ui::footer("` indietro");
            return;
        }
        const size_t tested = rete_runner::ports_tested();
        ui::progress(6, ui::kContentY + 4, ui::kW - 12, 10, tested / static_cast<float>(polpo::rete::kCommonPortCount));
        char b[64];
        if (running_) std::snprintf(b, sizeof b, "Provo la porta %d  (%u/20)", rete_runner::ports_current(), static_cast<unsigned>(tested));
        else std::snprintf(b, sizeof b, "Fatto: %u porte provate", static_cast<unsigned>(tested));
        ui::text(6, ui::kContentY + 18, b, running_ ? ui::kAccent : ui::kOk);
        const auto& open_ports = rete_runner::open_ports();
        std::snprintf(b, sizeof b, "Aperte: %u", static_cast<unsigned>(open_ports.size()));
        ui::text(6, ui::kContentY + 34, b, ui::kFg);
        for (size_t k = 0; k < open_ports.size() && k < 10; ++k) {
            const auto* p = polpo::rete::find_port(open_ports[k]);
            const int x = k < 5 ? 6 : 122, y = ui::kContentY + 50 + static_cast<int>(k % 5) * 11;
            std::snprintf(b, sizeof b, "%u %s", open_ports[k], p ? p->service : "");
            ui::text(x, y, b, ui::kAccent2);
        }
        if (open_ports.size() > 10) ui::text_right(ui::kW - 6, ui::kContentY + 34, "+" + std::to_string(open_ports.size() - 10), ui::kDim);
        ui::footer(running_ ? "solo il collegamento, nessun dato" : "` indietro");
    }

private:
    uint32_t ip_;
    std::string denied_;
    bool running_ = false;
};

// ---------------- ping con grafico ----------------

class PingScreen : public Screen {
public:
    explicit PingScreen(std::string host) : host_(std::move(host)) {}
    void on_enter() override {
        std::string why;
        if (!rete_runner::ping_start(host_, polpo::rete::kMaxPings, why)) {
            error_ = why;
            sound::error();
        } else {
            running_ = true;
        }
    }
    void on_exit() override {
        if (running_) rete_runner::stop_job();
    }
    uint32_t redraw_interval_ms() const override { return running_ ? 200 : 0; }
    void tick(uint32_t) override {
        if (running_ && rete_runner::job() != rete_runner::Job::Ping) {
            running_ = false;
            if (!rete_runner::ping_error().empty()) error_ = rete_runner::ping_error();
            sound::ok();
            invalidate();
        }
    }
    void on_event(const InputEvent& ev) override {
        if (ev.key == Key::Back || ev.key == Key::Backspace || (!running_ && ev.key == Key::Ok)) nav.pop();
    }
    void draw() override {
        ui::header(ui::ellipsize("Ping " + host_, ui::kW - 40), ui::kAccent2);
        if (!error_.empty()) {
            ui::wrap(6, ui::kContentY + 10, ui::kW - 12, error_, ui::kErr, 14, 5);
            ui::footer("` indietro");
            return;
        }
        if (rete_runner::ping_resolving()) {
            ui::text(6, ui::kContentY + 10, "Cerco il nome...", ui::kAccent);
            ui::footer("` annulla");
            return;
        }
        const auto& ms = rete_runner::ping_ms();
        const uint8_t count = rete_runner::ping_count();
        ui::text(6, ui::kContentY + 1, format_ipv4(rete_runner::ping_ip()), ui::kDim);
        // grafico: una colonna per richiesta, alta quanto il tempo di risposta; x rossa = nessuna risposta
        int32_t top = 20;
        for (int32_t v : ms) top = v > top ? v : top;
        auto& g = ui::c();
        const int base = ui::kContentY + 80, height = 56, w = 18, gap = 4, x0 = 10;
        g.drawFastHLine(6, base, ui::kW - 12, ui::kPanel);
        g.setFont(&fonts::Font0);
        for (uint8_t i = 0; i < count; ++i) {
            const int x = x0 + i * (w + gap);
            if (i >= ms.size()) {
                g.drawRect(x, base - 4, w, 4, ui::kPanel);  // non ancora
                continue;
            }
            if (ms[i] < 0) {
                g.drawLine(x + 3, base - 14, x + w - 4, base - 3, ui::kErr);
                g.drawLine(x + w - 4, base - 14, x + 3, base - 3, ui::kErr);
                continue;
            }
            const int h = 2 + static_cast<int>((height - 2) * ms[i] / top);
            g.fillRect(x, base - h, w, h, ms[i] > 200 ? ui::kWarn : ui::kOk);
            const std::string label = std::to_string(ms[i]);
            g.setTextColor(ui::kFg);
            g.drawString(label.c_str(), x + (w - static_cast<int>(label.size()) * 6) / 2, base - h - 9);
        }
        g.setFont(&fonts::efontCN_12);
        const polpo::rete::PingStats s = polpo::rete::ping_stats(ms);
        char b[80];
        if (s.received) std::snprintf(b, sizeof b, "min %d  media %d  max %d ms", static_cast<int>(s.min), static_cast<int>(s.avg), static_cast<int>(s.max));
        else std::snprintf(b, sizeof b, "%s", ms.empty() ? "In attesa della prima risposta..." : "Nessuna risposta");
        ui::text(6, ui::kContentY + 84, b, s.received ? ui::kFg : ui::kWarn);
        std::snprintf(b, sizeof b, "perse %u/%u", s.lost, static_cast<unsigned>(ms.size()));
        ui::text_right(ui::kW - 6, ui::kContentY + 1, b, s.lost ? ui::kErr : ui::kDim);
        ui::footer(running_ ? "una richiesta al secondo   ` ferma" : "` indietro");
    }

private:
    std::string host_, error_;
    bool running_ = false;
};

void ask_ping(const std::string& initial) {
    if (!connected()) return show_message("Ping", kNotConnected, ui::kWarn);
    open<TextInputScreen>("Ping: indirizzo o nome", initial, 64, TextInputScreen::Kind::Any,
                          [](const std::string& host) { open<PingScreen>(host); });
}

// ---------------- DNS ----------------

class DnsScreen : public Screen {
public:
    explicit DnsScreen(std::string name) : name_(std::move(name)) {}
    void on_enter() override {
        std::string why;
        if (!rete_runner::dns_start(name_, why)) error_ = why;
        else running_ = true;
    }
    void on_exit() override {
        if (running_) rete_runner::stop_job();
    }
    uint32_t redraw_interval_ms() const override { return running_ ? 200 : 0; }
    void tick(uint32_t) override {
        if (running_ && rete_runner::job() != rete_runner::Job::Dns) {
            running_ = false;
            if (rete_runner::dns_addresses().empty()) sound::error();
            else sound::ok();
            invalidate();
        }
    }
    void on_event(const InputEvent& ev) override {
        if (ev.key == Key::Back || ev.key == Key::Backspace || ev.key == Key::Ok) nav.pop();
    }
    void draw() override {
        ui::header("DNS", ui::kAccent2);
        ui::text(6, ui::kContentY + 4, ui::ellipsize(name_, ui::kW - 12), ui::kFg);
        if (!error_.empty()) {
            ui::wrap(6, ui::kContentY + 24, ui::kW - 12, error_, ui::kErr, 14, 4);
        } else if (running_) {
            ui::text(6, ui::kContentY + 24, "Cerco...", ui::kAccent);
        } else if (rete_runner::dns_addresses().empty()) {
            ui::text(6, ui::kContentY + 24, "Nome non trovato", ui::kWarn);
        } else {
            int y = ui::kContentY + 24;
            for (uint32_t a : rete_runner::dns_addresses()) {
                ui::text(6, y, format_ipv4(a), ui::kOk);
                y += 15;
                if (y > ui::kContentY + 90) break;
            }
        }
        ui::footer("` indietro");
    }

private:
    std::string name_, error_;
    bool running_ = false;
};

void ask_dns() {
    if (!connected()) return show_message("DNS", kNotConnected, ui::kWarn);
    open<TextInputScreen>("DNS: quale nome?", "", 64, TextInputScreen::Kind::Any, [](const std::string& name) { open<DnsScreen>(name); });
}

// ---------------- dispositivi ----------------

std::string join(const std::vector<std::string>& v) {
    std::string s;
    for (const auto& x : v) s += (s.empty() ? "" : ", ") + x;
    return s;
}

void open_device(const polpo::rete::Device& d) {
    const uint32_t ip = d.ip;
    const std::string title = d.name.empty() ? format_ipv4(ip) : d.name;
    const std::string details = "Nome: " + (d.name.empty() ? std::string("-") : d.name) + "\nIndirizzo: " + format_ipv4(ip) +
                                "\nMAC: " + (d.mac.empty() ? std::string("-") : d.mac) +
                                "\nServizi: " + (d.services.empty() ? std::string("-") : join(d.services));
    open<MenuScreen>(title, std::vector<MenuItem>{
                                {"Indirizzo", format_ipv4(ip), [title, details] { show_message(title, details); }},
                                {"Servizi", d.services.empty() ? "-" : join(d.services), [title, details] { show_message(title, details); }},
                                {"Porte comuni", "20", [ip] { open<PortsScreen>(ip); }},
                                {"Ping", "", [ip] { open<PingScreen>(format_ipv4(ip)); }},
                            });
}

class DevicesScreen : public MenuScreen {
public:
    DevicesScreen() : MenuScreen("Dispositivi", {}, "OK apri   r ripeti   ` indietro") {}
    void on_enter() override { start(); }
    void on_exit() override {
        if (running_) rete_runner::stop_job();
    }
    uint32_t redraw_interval_ms() const override { return running_ ? 300 : 0; }
    void tick(uint32_t) override {
        if (!running_ || rete_runner::job() == rete_runner::Job::Discover) return;
        running_ = false;
        std::vector<MenuItem> items;
        for (const auto& d : rete_runner::devices().devices()) {
            const polpo::rete::Device copy = d;
            items.push_back({d.name.empty() ? format_ipv4(d.ip) : d.name, d.name.empty() ? (d.services.empty() ? "" : d.services[0]) : format_ipv4(d.ip),
                             [copy] { open_device(copy); }});
        }
        set_items(items);
        sound::ok();
        settings::add_xp(1);
    }

protected:
    bool on_extra_key(const InputEvent& ev) override {
        if (ev.ch == 'r' && !running_) {
            start();
            return true;
        }
        return false;
    }
    void draw_empty() override {
        if (!denied_.empty()) {
            ui::text(6, ui::kContentY + 4, "Non si può:", ui::kWarn);
            ui::wrap(6, ui::kContentY + 20, ui::kW - 12, denied_, ui::kFg, 14, 6);
        } else if (running_) {
            ui::text(6, ui::kContentY + 10, "Cerco i dispositivi della tua rete...", ui::kAccent);
            ui::progress(6, ui::kContentY + 30, ui::kW - 12, 10, rete_runner::discover_percent() / 100.0f, ui::kAccent2);
            ui::wrap(6, ui::kContentY + 48, ui::kW - 12, "ARP sul /24 del Polpo, poi i nomi da mDNS e SSDP.", ui::kDim, 13, 3);
        } else {
            ui::text_center(ui::kContentY + 40, "Nessun dispositivo trovato", ui::kDim);
        }
    }

private:
    void start() {
        set_items({});
        denied_.clear();
        const Verdict v = rete_runner::discover_start();
        running_ = v.ok;
        if (!v.ok) {
            denied_ = v.reason;
            sound::error();
        }
    }
    std::string denied_;
    bool running_ = false;
};

// ---------------- menu dell'app ----------------

class NetMenuScreen : public MenuScreen {
public:
    NetMenuScreen() : MenuScreen("Rete") { rebuild(); }
    void on_resume() override { rebuild(); }
    uint32_t redraw_interval_ms() const override { return 500; }
    void tick(uint32_t) override {
        if (net::state() != shown_) rebuild();  // collegato, caduto...
    }

private:
    void rebuild() {
        shown_ = net::state();
        std::string status = "non collegato";
        uint16_t color = ui::kFg;
        if (shown_ == net::State::Connected) {
            status = rete_runner::ssid();
            color = ui::kOk;
        } else if (shown_ == net::State::Connecting) {
            status = "collegamento...";
        }
        const bool on = shown_ == net::State::Connected || shown_ == net::State::Connecting;
        char count[8];
        std::snprintf(count, sizeof count, "%u/%u", static_cast<unsigned>(rete_runner::saved().size()),
                      static_cast<unsigned>(polpo::rete::kMaxSaved));
        std::vector<MenuItem> items = {
            {"Informazioni", status, [] { open_info(); }, color},
            on ? MenuItem{"Scollega", "", [this] {
                     rete_runner::disconnect();
                     sound::ok();
                     rebuild();
                 }}
               : MenuItem{"Collega", "", [] { open<ConnectPickScreen>(); }},
            {"Reti salvate", count, [] { open<SavedListScreen>(); }},
            {"Dispositivi", "tua rete", [] {
                 if (!connected()) return show_message("Dispositivi", kNotConnected, ui::kWarn);
                 open<DevicesScreen>();
             }},
            {"Ping", "", [] { ask_ping(connected() ? format_ipv4(net::info().gateway) : ""); }},
            {"DNS", "", [] { ask_dns(); }},
            {"Cosa fa", "", [] {
                 show_message("Rete",
                              "Il Polpo si collega come un telefono alle reti salvate qui (al massimo 8). La password "
                              "resta nella memoria del Polpo, NON cifrata: non si vede e non esce mai, nemmeno verso "
                              "Polpo Studio.\nSolo sulle reti segnate come tue cerca i dispositivi (ARP, mDNS, SSDP) e "
                              "guarda le 20 porte comuni di un dispositivo alla volta: solo il collegamento, nessun dato "
                              "inviato, nessuna prova di password. Ping e DNS vanno ovunque.\nMentre è collegato la "
                              "Sentinella Wi-Fi resta spenta.");
             }},
        };
        const int sel = model_.selected;
        set_items(items);
        model_.select(sel);
    }
    net::State shown_ = net::State::Off;
};

}  // namespace

void open_net_app() { open<NetMenuScreen>(); }
