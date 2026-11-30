// Polpo Link via Bluetooth — la schermata «Abbina un dispositivo»: apre per 60 s la finestra di abbinamento e mostra
// il codice di 6 cifre da scrivere sul telefono o sul PC. Fuori da questa schermata nessuno si può abbinare.
#include <Arduino.h>

#include "core/gfx.h"
#include "core/screen.h"
#include "core/settings.h"
#include "core/sound.h"
#include "hal/ble.h"
#include "link/link.h"
#include "link/porta.h"
#include "polpo/link/canali.h"

namespace pclink {
namespace {

using polpo::link::PairingWindow;
using State = PairingWindow::State;

class PairingScreen : public Screen {
public:
    void on_enter() override {
        pairing_window().open(millis());
        name_ = ble::link_name();
    }
    void on_exit() override { pairing_window().close(); }
    uint32_t redraw_interval_ms() const override { return 250; }
    void tick(uint32_t) override {
        const State s = pairing_window().state();
        if (s == shown_) return;
        shown_ = s;
        if (s == State::Code) sound::ok();
        if (s == State::Paired) {
            sound::ok();
            settings::add_xp(1);
        }
        if (s == State::Failed) sound::error();
        invalidate();
    }
    void on_event(const InputEvent& ev) override {
        const bool done = !pairing_window().accepts(millis());
        if (ev.key == Key::Back || ev.key == Key::Backspace || (done && ev.key == Key::Ok)) nav.pop();
    }
    void draw() override {
        PairingWindow& w = pairing_window();
        const uint32_t now = millis();
        ui::header("Abbina un dispositivo", ui::kAccent2);
        int y = ui::kContentY + 3;
        ui::text(6, y, "Sul telefono o sul PC cerca:", ui::kDim);
        ui::text(6, y + 14, name_, ui::kAccent2);
        y += 34;
        switch (w.state()) {
            case State::Waiting:
                ui::wrap(6, y, ui::kW - 12, "In attesa che un dispositivo chieda di abbinarsi...", ui::kFg, 14, 3);
                break;
            case State::Code: {
                ui::text(6, y, "Scrivi questo codice:", ui::kFg);
                const std::string c = polpo::link::format_passkey(w.code());
                const std::string shown = c.substr(0, 3) + " " + c.substr(3);
                ui::big_text_center(y + 18, shown.c_str(), ui::kWarn);
                break;
            }
            case State::Failed:
                ui::wrap(6, y, ui::kW - 12, "Abbinamento non riuscito (codice sbagliato o annullato). Riprova dal telefono.",
                         ui::kErr, 14, 3);
                break;
            case State::Paired:
                ui::wrap(6, y, ui::kW - 12, "Abbinato! Ora il dispositivo può collegarsi a Polpo Link.", ui::kOk, 14, 3);
                break;
            default:
                ui::wrap(6, y, ui::kW - 12, "Tempo scaduto. Esci e rientra per riprovare.", ui::kWarn, 14, 3);
                break;
        }
        if (w.accepts(now)) {
            ui::footer("` annulla   si chiude tra " + std::to_string(w.seconds_left(now)) + " s");
        } else {
            ui::footer("OK / ` indietro");
        }
    }

private:
    std::string name_;
    State shown_ = State::Waiting;
};

}  // namespace

void open_ble_pairing() { open<PairingScreen>(); }

}  // namespace pclink
