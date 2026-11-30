#include "hal/wifi_sniffer.h"

#include <Arduino.h>
#include <Network.h>  // incluso esplicitamente: serve alla ricerca delle dipendenze di WiFi
#include <WiFi.h>
#include <esp_wifi.h>

namespace wifi_sniffer {
namespace {

// Anello di trame già lette, riempito dal compito Wi-Fi e svuotato dal ciclo principale (protetto da mux).
constexpr size_t kRing = 48;
portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
Frame ring[kRing];
size_t head = 0, count = 0;
uint32_t lost_n = 0;

bool started = false;  // Wi-Fi acceso da qui
bool on = false;       // in ascolto
bool hop = false;
uint8_t current = 0;
uint16_t unusable = 0;  // canali che la radio ha rifiutato (bit 1-13)
uint32_t next_hop_ms = 0;

// Compito Wi-Fi. Il filtro lascia passare solo la gestione; qui si tengono beacon, probe response, deauth e disassoc,
// letti subito: i byte della trama (con gli indirizzi dei dispositivi delle persone) non vengono copiati.
void on_frame(void* buf, wifi_promiscuous_pkt_type_t type) {
    if (type != WIFI_PKT_MGMT || !buf) return;
    const wifi_promiscuous_pkt_t* pkt = static_cast<const wifi_promiscuous_pkt_t*>(buf);
    const size_t sig = pkt->rx_ctrl.sig_len;
    if (sig <= 4) return;
    const uint8_t* data = pkt->payload;
    const size_t len = sig - 4;  // senza i 4 byte del controllo finale (FCS)
    if (!polpo::wids::wanted(data, len)) return;  // richieste di probe, associazioni, azioni: scartate qui
    Frame f;
    if (!polpo::wids::parse_mgmt(data, len, f.frame)) return;
    f.rssi = static_cast<int8_t>(pkt->rx_ctrl.rssi);
    f.channel = static_cast<uint8_t>(pkt->rx_ctrl.channel);
    f.ms = millis();
    portENTER_CRITICAL(&mux);
    if (count < kRing) {
        ring[(head + count) % kRing] = f;
        ++count;
    } else {
        ++lost_n;
    }
    portEXIT_CRITICAL(&mux);
}

bool tune(uint8_t ch) {
    if (ch < 1 || ch > 13 || (unusable & (1u << ch))) return false;
    if (esp_wifi_set_channel(ch, WIFI_SECOND_CHAN_NONE) != ESP_OK) {
        unusable |= static_cast<uint16_t>(1u << ch);
        return false;
    }
    current = ch;
    return true;
}

// Il prossimo canale utilizzabile dopo quello attuale (1 dopo 13).
bool hop_next() {
    uint8_t ch = current;
    for (int tries = 0; tries < 13; ++tries) {
        ch = static_cast<uint8_t>(ch % 13 + 1);
        if (tune(ch)) return true;
    }
    return false;
}

void clear_ring() {
    portENTER_CRITICAL(&mux);
    head = count = 0;
    lost_n = 0;
    portEXIT_CRITICAL(&mux);
}

}  // namespace

bool begin(uint8_t channel) {
    end();
    if (channel > 13) return false;
    if (!WiFi.mode(WIFI_STA)) {
        WiFi.mode(WIFI_OFF);
        return false;
    }
    started = true;
    WiFi.disconnect();
    // Canali 1-13 come in Italia (con il paese predefinito "01" la radio ne accetta solo 1-11). In memoria e basta:
    // con WIFI_OFF il Wi-Fi si spegne del tutto e la prossima volta riparte con le impostazioni di sempre.
    esp_wifi_set_storage(WIFI_STORAGE_RAM);
    esp_wifi_set_country_code("IT", false);
    clear_ring();
    unusable = 0;
    wifi_promiscuous_filter_t filter = {};
    filter.filter_mask = WIFI_PROMIS_FILTER_MASK_MGMT;  // SOLO trame di gestione: i dati non arrivano al firmware
    on = esp_wifi_set_promiscuous_filter(&filter) == ESP_OK && esp_wifi_set_promiscuous_rx_cb(&on_frame) == ESP_OK &&
         esp_wifi_set_promiscuous(true) == ESP_OK;
    if (!on || !set_channel(channel)) {
        end();
        return false;
    }
    return true;
}

bool set_channel(uint8_t channel) {
    if (!on || channel > 13) return false;
    if (channel == 0) {
        hop = true;
        current = 0;
        next_hop_ms = millis() + kHopMs;
        return hop_next();
    }
    hop = false;
    return tune(channel);
}

void end() {
    if (started) {
        esp_wifi_set_promiscuous(false);
        esp_wifi_set_promiscuous_rx_cb(nullptr);
        WiFi.mode(WIFI_OFF);
    }
    started = on = hop = false;
    current = 0;
    clear_ring();
}

bool active() { return on; }
bool hopping() { return on && hop; }
uint8_t channel() { return on ? current : 0; }

void poll(uint32_t now_ms) {
    if (!on || !hop || static_cast<int32_t>(now_ms - next_hop_ms) < 0) return;
    next_hop_ms = now_ms + kHopMs;
    hop_next();
}

bool next(Frame& out) {
    bool got = false;
    portENTER_CRITICAL(&mux);
    if (count > 0) {
        out = ring[head];
        head = (head + 1) % kRing;
        --count;
        got = true;
    }
    portEXIT_CRITICAL(&mux);
    return got;
}

uint32_t lost() {
    portENTER_CRITICAL(&mux);
    const uint32_t n = lost_n;
    portEXIT_CRITICAL(&mux);
    return n;
}

}  // namespace wifi_sniffer
