// Polpo — menu di accensione (Fn + `): spegnere lo schermo, sospendere, spegnere (sonno profondo), chiudere l'app
// aperta, riavviare. Il risveglio è sempre il tasto laterale G0 (per lo schermo spento basta un tasto qualsiasi).
#include <M5Cardputer.h>

#include "apps/apps.h"
#include "apps/rete_runner.h"
#include "apps/wids_runner.h"
#include "core/settings.h"
#include "core/sound.h"
#include "core/widgets.h"
#include "hal/power.h"
#include "link/link.h"

namespace {

void backlight_on() { ui::set_brightness(settings::get().brightness); }

// Schermo spento: retroilluminazione a zero, tutto il resto continua (Polpo Link, Sentinella, collegamento Wi-Fi).
// Un tasto qualsiasi la riaccende (e non fa altro). Se un'altra schermata arriva sopra (una conferma di Polpo Link),
// lo schermo si riaccende da solo.
class ScreenOffScreen : public Screen {
public:
    void on_enter() override { M5Cardputer.Display.setBrightness(0); }
    void on_pause() override {
        backlight_on();
        paused_ = true;
    }
    void on_resume() override {
        if (paused_) nav.pop();  // tornati qui dopo la conferma: lo schermo resta acceso
    }
    void on_exit() override { backlight_on(); }
    bool global_keys() const override { return false; }
    void on_event(const InputEvent& ev) override {
        if (ev.repeat) return;
        nav.pop();
    }
    void draw() override { ui::c().fillScreen(TFT_BLACK); }

private:
    bool paused_ = false;
};

// Sonno (leggero o profondo). Prima di dormire le app sono già chiuse (pop_to_root): radio, Grove e Polpo Link
// liberi. Qui si stacca anche il Wi-Fi e, se acceso, il Link via Bluetooth (che si riaccende al risveglio).
class SleepScreen : public Screen {
public:
    explicit SleepScreen(bool deep) : deep_(deep) {}
    bool global_keys() const override { return false; }
    void on_enter() override {
        rete_runner::disconnect();
        wids_runner::stop();
        ble_was_on_ = settings::get().ble_link;
        if (ble_was_on_) pclink::set_ble(false);
        settings::save();
    }
    void tick(uint32_t) override {
        if (!asleep_) {
            asleep_ = true;
            M5Cardputer.Display.setBrightness(0);
            if (deep_) {
                power::deep_sleep();  // sul Cardputer non si torna qui: G0 fa ripartire il Polpo da capo
                return;
            }
            if (power::light_sleep()) woke_ms_ = millis() | 1;  // sul Cardputer: siamo appena tornati (now è di prima)
        } else if (woke_ms_ && millis() - woke_ms_ > 400) {
            wake();  // il G0 del risveglio è già stato lasciato prima che il Polpo lo leggesse
        }
    }
    void on_event(const InputEvent& ev) override {
        if (asleep_ && ev.key == Key::Back && ev.ch == 0) wake();  // solo G0 sveglia
    }
    void draw() override { ui::c().fillScreen(TFT_BLACK); }

private:
    void wake() {
        if (woken_) return;
        woken_ = true;
        power::woke_up();
        backlight_on();
        if (ble_was_on_) pclink::set_ble(true);
        nav.pop();
    }
    bool deep_;
    bool asleep_ = false, woken_ = false, ble_was_on_ = false;
    uint32_t woke_ms_ = 0;
};

class PowerMenuScreen : public MenuScreen {
public:
    PowerMenuScreen()
        : MenuScreen("Accensione", {}, "OK scegli   ` chiudi") {
        set_items({
            {"Spegni lo schermo", "un tasto", [] { replace_with(new ScreenOffScreen()); }},
            {"Sospendi", "G0", [] { sleep(false); }},
            {"Spegni", "G0", [] { sleep(true); }},
            {"Chiudi l'app", "", [] { nav.pop_to_root(); }},
            {"Riavvia", "", [] {
                 settings::save();
                 power::restart();  // sul Cardputer non ritorna
                 nav.pop_to_root();
             }},
        });
    }
    // Fn + ` di nuovo chiude il menu; le altre scorciatoie qui non servono.
    bool global_keys() const override { return false; }

protected:
    bool on_extra_key(const InputEvent& ev) override {
        if (ev.fn && ev.key == Key::Back && ev.ch == '`') {
            nav.pop();
            return true;
        }
        return false;
    }

private:
    static void replace_with(Screen* s) { nav.replace(std::unique_ptr<Screen>(s)); }
    // Sospendi e Spegni chiudono prima le app aperte (e il collegamento con il PC), come «Chiudi l'app».
    static void sleep(bool deep) {
        nav.pop_to_root();
        nav.push(std::unique_ptr<Screen>(new SleepScreen(deep)));
    }
};

}  // namespace

void open_power_menu() {
    sound::click();
    open<PowerMenuScreen>();
}
