#include "hal/power.h"

#include <M5Cardputer.h>
#include <driver/gpio.h>
#include <driver/rtc_io.h>
#include <esp_sleep.h>

namespace power {
namespace {

constexpr gpio_num_t kG0 = GPIO_NUM_0;  // tasto laterale G0 (BtnA), attivo basso, con resistenza verso l'alto

// Con G0 ancora premuto il Polpo si risveglierebbe subito: si aspetta che venga lasciato (al massimo 3 s).
void wait_g0_released() {
    const uint32_t start = millis();
    while (gpio_get_level(kG0) == 0 && millis() - start < 3000) delay(10);
    delay(30);
}

void display_off() {
    M5Cardputer.Speaker.stop();
    M5Cardputer.Display.setBrightness(0);
    M5Cardputer.Display.sleep();
}

}  // namespace

bool light_sleep() {
    wait_g0_released();
    display_off();
    gpio_wakeup_enable(kG0, GPIO_INTR_LOW_LEVEL);
    esp_sleep_enable_gpio_wakeup();
    esp_light_sleep_start();
    // sveglio: G0 torna un piedino normale, lo schermo si riaccende (la luminosità la rimette chi chiama)
    esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_GPIO);
    gpio_wakeup_disable(kG0);
    M5Cardputer.Display.wakeup();
    return true;
}

void deep_sleep() {
    wait_g0_released();
    display_off();
    rtc_gpio_pullup_en(kG0);
    rtc_gpio_pulldown_dis(kG0);
    esp_sleep_enable_ext0_wakeup(kG0, 0);
    esp_deep_sleep_start();
}

void restart() { ESP.restart(); }

void woke_up() {}

}  // namespace power
