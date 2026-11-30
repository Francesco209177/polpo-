// Polpo — la Sentinella Wi-Fi in funzione: radio in ascolto (hal/wifi_sniffer) + logica (polpo/wids/sentinella).
// Una sola alla volta, accesa dall'app «Wi-Fi › Sentinella» finché è aperta, oppure da Polpo Link (wids.start) finché
// dura la sessione. Niente servizio nascosto: chiusa l'app o finita la sessione, la radio si spegne.
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "polpo/wids/sentinella.h"

namespace wids_runner {

enum class Owner : uint8_t { None, App, Link };

using AlarmListener = std::function<void(const polpo::wids::Alarm&)>;

// channel 0 = salto 1-13, 1-13 fisso. false se è già accesa o se il Wi-Fi non parte.
bool start(Owner who, uint8_t channel, const std::vector<polpo::wids::MyNetwork>& mine, AlarmListener on_alarm);
void stop();  // spegne la radio e dimentica reti, contatori e allarmi
bool active();
Owner owner();
bool set_channel(uint8_t channel);  // 0 = salto; le reti nuove dei 20 s seguenti si imparano
uint8_t setting();                  // 0 = salto, 1-13 fisso
uint8_t channel();                  // in ascolto adesso (0 se spenta)
void set_mine(const std::vector<polpo::wids::MyNetwork>& mine);
const polpo::wids::Sentinella* sentinella();  // nullptr se spenta
uint32_t frames_per_second();
uint32_t now_ms();  // il tempo usato per gli allarmi (millis)

// Un giro: salto di canale, trame dalla radio alla Sentinella, allarmi all'ascoltatore. Nel ciclo principale.
void poll(uint32_t now);

// «Le mie reti»: /polpo/wifi/mie_reti.json sulla microSD; senza microSD restano in memoria finché il Polpo è acceso.
constexpr const char* kMineFile = "/polpo/wifi/mie_reti.json";
std::vector<polpo::wids::MyNetwork> saved_mine();
bool save_mine(const std::vector<polpo::wids::MyNetwork>& mine);  // false se non è stato scritto sulla microSD

}  // namespace wids_runner
