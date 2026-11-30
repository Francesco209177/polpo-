// Polpo — simulatore: le funzioni di ESP-IDF per ascoltare il Wi-Fi in modalità promiscua, quelle che usa
// src/hal/wifi_sniffer.cpp e nient'altro. Le trame arrivano dal mondo simulato (comando "aria" di sim/mondo.cpp) e
// passano da sim::wifi_consegna (nucleo.h), che fa ciò che fa la radio vera: canale e filtro.
// Le funzioni per trasmettere trame fatte a mano non ci sono, come non devono esserci nel firmware.
#pragma once

#include <WiFi.h>

#include <cstdint>

typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_INVALID_ARG 0x102
#define ESP_ERR_WIFI_NOT_INIT 0x3001

typedef enum { WIFI_SECOND_CHAN_NONE = 0, WIFI_SECOND_CHAN_ABOVE, WIFI_SECOND_CHAN_BELOW } wifi_second_chan_t;
typedef enum { WIFI_STORAGE_FLASH, WIFI_STORAGE_RAM } wifi_storage_t;
typedef enum { WIFI_COUNTRY_POLICY_AUTO, WIFI_COUNTRY_POLICY_MANUAL } wifi_country_policy_t;
typedef struct {
    char cc[3];
    uint8_t schan;
    uint8_t nchan;
    int8_t max_tx_power;
    wifi_country_policy_t policy;
} wifi_country_t;

typedef enum { WIFI_PKT_MGMT, WIFI_PKT_CTRL, WIFI_PKT_DATA, WIFI_PKT_MISC } wifi_promiscuous_pkt_type_t;
#define WIFI_PROMIS_FILTER_MASK_ALL (0xFFFFFFFF)
#define WIFI_PROMIS_FILTER_MASK_MGMT (1)
#define WIFI_PROMIS_FILTER_MASK_CTRL (1 << 1)
#define WIFI_PROMIS_FILTER_MASK_DATA (1 << 2)
#define WIFI_PROMIS_FILTER_MASK_MISC (1 << 3)
typedef struct {
    uint32_t filter_mask;
} wifi_promiscuous_filter_t;

// Solo i campi che servono, con gli stessi nomi dell'intestazione vera.
typedef struct {
    signed rssi : 8;
    unsigned channel : 4;
    unsigned secondary_channel : 4;
    unsigned sig_len : 12;  // lunghezza della trama, compresi i 4 byte del controllo finale (FCS)
    unsigned : 4;
} wifi_pkt_rx_ctrl_t;
typedef struct {
    wifi_pkt_rx_ctrl_t rx_ctrl;
    uint8_t payload[0];  // la trama 802.11, dall'intestazione
} wifi_promiscuous_pkt_t;
typedef void (*wifi_promiscuous_cb_t)(void* buf, wifi_promiscuous_pkt_type_t type);

esp_err_t esp_wifi_set_promiscuous_filter(const wifi_promiscuous_filter_t* filter);
esp_err_t esp_wifi_set_promiscuous_rx_cb(wifi_promiscuous_cb_t cb);
esp_err_t esp_wifi_set_promiscuous(bool en);
esp_err_t esp_wifi_get_promiscuous(bool* en);
esp_err_t esp_wifi_set_channel(uint8_t primary, wifi_second_chan_t second);
esp_err_t esp_wifi_get_channel(uint8_t* primary, wifi_second_chan_t* second);
esp_err_t esp_wifi_set_storage(wifi_storage_t storage);
esp_err_t esp_wifi_set_country_code(const char* country, bool ieee80211d_enabled);
esp_err_t esp_wifi_get_country(wifi_country_t* country);
esp_err_t esp_wifi_set_country(const wifi_country_t* country);
