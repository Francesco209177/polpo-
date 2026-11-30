// Polpo — desktop con la mascotte, menu principale (la Home, secondo il profilo) e Fn + Tab (ultima app usata).
#include <cstdio>

#include "apps/apps.h"
#include "apps/mascot.h"
#include "core/settings.h"
#include "core/sound.h"
#include "core/storage.h"
#include "core/widgets.h"
#include "link/link.h"
#include "polpo/ui_model/profili.h"

using polpo::HomeApp;

namespace {

class DesktopScreen : public Screen {
public:
    void on_event(const InputEvent& ev) override {
        if (ev.key == Key::Ok || ev.key == Key::Down || ev.key == Key::Right) {
            open_main_menu();
        } else if (ev.ch == 'i') {
            open_about_app();
        } else if (ev.ch == 'p') {
            poke_ = millis();
            settings::add_xp(1);
        }
    }
    uint32_t redraw_interval_ms() const override { return 80; }

    void draw() override {
        const uint32_t now = millis();
        const uint32_t idle = now - input.last_activity_ms();
        mascot::Mood mood = mascot::Mood::Happy;
        if (now - poke_ < 1500) {
            mood = mascot::Mood::Excited;
        } else if (!storage::ok()) {
            mood = mascot::Mood::Worried;
        } else if (idle > 60000) {
            mood = mascot::Mood::Sleepy;
        }
        // Fondale marino: qualche bolla che sale.
        auto& g = ui::c();
        for (int b = 0; b < 6; ++b) {
            const int x = 12 + b * 19;
            const int y = 130 - static_cast<int>((now / (14 + b * 3) + b * 37) % 140);
            g.drawCircle(x, y, 2 + b % 3, ui::kPanel);
        }
        mascot::draw(62, 52, 28, now, mood);

        g.setFont(&fonts::FreeSansBold12pt7b);
        g.setTextColor(ui::kFg);
        g.drawString("POLPO", 128, 14);
        g.setFont(&fonts::efontCN_12);

        char buf[48];
        const uint8_t lv = settings::level();
        std::snprintf(buf, sizeof buf, "Livello %u", lv);
        ui::text(130, 44, buf, ui::kAccent);
        static const uint32_t kSteps[] = {0, 20, 80, 200, 500, 500};
        const uint32_t lo = kSteps[lv - 1], hi = kSteps[lv < 5 ? lv : 5];
        const float frac = lv >= 5 ? 1.0f : static_cast<float>(settings::get().xp - lo) / static_cast<float>(hi - lo);
        ui::progress(130, 60, 96, 8, frac);

        ui::text(130, 74, storage::ok() ? "microSD ok" : "microSD assente", storage::ok() ? ui::kOk : ui::kWarn);
        const int bat = ui::battery_level();
        if (bat >= 0) {
            std::snprintf(buf, sizeof buf, "Batteria %d%%", bat);
            ui::text(130, 89, buf, ui::kDim);
        }
        // Al massimo 18 caratteri: la colonna destra è larga 110 pixel.
        const char* msg = mood == mascot::Mood::Sleepy    ? "Zzz..."
                          : mood == mascot::Mood::Worried ? "Manca la microSD"
                                                          : "Pronto!";
        ui::text(130, 104, msg, ui::kDim);
        ui::footer("OK menu   p coccola   i info");
    }

private:
    uint32_t poke_ = 0;
};

// Le voci della Home, nel loro ordine. Il profilo ne nasconde alcune (polpo/ui_model/profili.h).
struct HomeEntry {
    HomeApp app;
    const char* label;
    const char* right;
    void (*open)();
};
const HomeEntry kEntries[] = {
    {HomeApp::Infrarossi, "Infrarossi", "IR", open_ir_app},
    {HomeApp::Radio433, "Radio 433 MHz", "RF", open_rf_app},
    {HomeApp::Nfc, "NFC", "13,56", open_nfc_app},
    {HomeApp::BadUsb, "BadUSB", "USB", open_badusb_app},
    {HomeApp::Bluetooth, "Bluetooth", "BLE", open_ble_app},
    {HomeApp::Wifi, "Wi-Fi", "2,4 GHz", open_wifi_app},
    {HomeApp::Rete, "Rete", "IP", open_net_app},
    {HomeApp::Gpio, "GPIO e I2C", "Grove", open_gpio_app},
    {HomeApp::Script, "Script", "mini-app", open_script_app},
    {HomeApp::File, "File", "SD", open_files_app},
    {HomeApp::Diagnostica, "Diagnostica", "", open_diag_app},
    {HomeApp::Impostazioni, "Impostazioni", "", open_settings_app},
    {HomeApp::Info, "Info", "", open_about_app},
};

polpo::RecentApps g_recent;

polpo::Profile profile() { return polpo::profile_from_index(settings::get().profile); }

void launch(HomeApp app) {
    for (const HomeEntry& e : kEntries)
        if (e.app == app) {
            g_recent.opened(app);
            e.open();
            return;
        }
}

class MainMenuScreen : public MenuScreen {
public:
    explicit MainMenuScreen(HomeApp select) : MenuScreen("Menu") { rebuild(select); }
    // Si torna alla Home: l'app è chiusa. Il profilo può essere cambiato (Impostazioni o Polpo Link).
    void on_resume() override {
        g_recent.closed();
        rebuild(selected_app());
    }

private:
    HomeApp selected_app() const {
        return model_.selected >= 0 && model_.selected < static_cast<int>(apps_.size()) ? apps_[model_.selected] : HomeApp::Infrarossi;
    }
    void rebuild(HomeApp keep) {
        const polpo::Profile p = profile();
        title_ = p == polpo::Profile::Tutto ? "Menu" : std::string("Menu · ") + polpo::profile_title(p);
        apps_ = polpo::home_apps(p);
        std::vector<MenuItem> items;
        int select = 0;
        for (size_t i = 0; i < apps_.size(); ++i) {
            for (const HomeEntry& e : kEntries)
                if (e.app == apps_[i]) {
                    const HomeApp app = e.app;
                    items.push_back({e.label, e.right, [app] { launch(app); }});
                }
            if (apps_[i] == keep) select = static_cast<int>(i);
        }
        set_items(items);
        model_.select(select);
    }
    std::vector<HomeApp> apps_;
};

// Fn + Tab: si chiude l'app aperta (come «Chiudi l'app») e si apre quella usata prima, con la Home sotto.
void switch_to_last_app() {
    HomeApp target = HomeApp::Info;
    if (pclink::session_active() || !g_recent.target(target) || !polpo::profile_shows(profile(), target)) {
        sound::error();  // collegato al PC, nessuna app usata prima, o l'app non è nel profilo
        return;
    }
    nav.pop_to_root();
    open<MainMenuScreen>(target);
    launch(target);
}

}  // namespace

void open_desktop() { open<DesktopScreen>(); }

void open_main_menu() { open<MainMenuScreen>(HomeApp::Infrarossi); }

bool on_global_key(const InputEvent& ev) {
    if (!ev.fn || ev.repeat) return false;
    if (ev.key == Key::Tab) {
        switch_to_last_app();
        return true;
    }
    if (ev.key == Key::Back && ev.ch == '`') {  // il tasto ` (Esc) con Fn; G0 non conta
        open_power_menu();
        return true;
    }
    return false;
}
