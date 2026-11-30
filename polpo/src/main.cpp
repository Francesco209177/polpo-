// Polpo — firmware multi-tool per M5Stack Cardputer.
// Infrarossi, radio 433 MHz, NFC, BadUSB, Bluetooth, Wi-Fi, rete e GPIO, con interfaccia in italiano.
// Da usare solo su dispositivi propri o con autorizzazione.
#include <M5Cardputer.h>

#include "apps/apps.h"
#include "apps/rete_runner.h"
#include "apps/wids_runner.h"
#include "core/gfx.h"
#include "core/input.h"
#include "core/screen.h"
#include "core/settings.h"
#include "core/storage.h"
#include "hal/usb_kbd.h"
#include "link/link.h"

// Più pila del solito (16 KB invece di 8) per il ciclo principale: il compilatore di PolpoScript analizza
// espressioni e blocchi uno dentro l'altro. Il caso peggiore è calcolato da scripts/check_script.py.
SET_LOOP_TASK_STACK_SIZE(16 * 1024);

void setup() {
    usb_kbd::begin();  // l'interfaccia USB tastiera va registrata subito

    auto cfg = M5.config();
    cfg.serial_baudrate = 0;  // la seriale USB è già gestita dal core
    M5Cardputer.begin(cfg, true);
    M5Cardputer.Speaker.setVolume(90);

    settings::load();
    settings::get().boots++;
    settings::save();
    rete_runner::begin();  // Wi-Fi «non persistente» prima di ogni altro uso, e le reti salvate

    ui::begin();
    ui::set_brightness(settings::get().brightness);
    storage::begin();
    pclink::begin();

    nav.set_global_keys(on_global_key);  // Fn + Tab (ultima app) e Fn + ` (menu di accensione)
    open_desktop();
}

void loop() {
    M5Cardputer.update();
    const uint32_t now = millis();
    input.update(now);
    wids_runner::poll(now);  // la Sentinella Wi-Fi, solo se accesa dall'app o da Polpo Link
    rete_runner::poll(now);  // il collegamento Wi-Fi e i lavori di rete (dispositivi, porte, ping, DNS)
    pclink::poll(now);
    nav.run_once(now);
    delay(5);
}
