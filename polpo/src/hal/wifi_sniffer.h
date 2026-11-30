// Polpo — radio Wi-Fi in solo ascolto per la Sentinella (modalità promiscua con il filtro "solo trame di gestione").
//
// L'unico punto del firmware che usa la modalità promiscua. Solo funzioni di LETTURA: il firmware non ha (e non deve
// avere) funzioni per trasmettere trame Wi-Fi fatte a mano; lo controlla la CI. Le trame di dati non arrivano nemmeno
// qui (le scarta la radio); delle trame di gestione la funzione di richiamo tiene solo beacon, probe response, deauth e
// disassoc, già lette (polpo/wids/frame.h): niente byte grezzi, niente indirizzi dei dispositivi delle persone.
//
// La funzione di richiamo gira nel compito Wi-Fi; il resto (salto di canale compreso) nel ciclo principale.
#pragma once

#include <cstdint>

#include "polpo/wids/frame.h"

namespace wifi_sniffer {

struct Frame {
    polpo::wids::MgmtFrame frame;
    int8_t rssi = -127;
    uint8_t channel = 0;  // il canale su cui è arrivata
    uint32_t ms = 0;      // millis() all'arrivo
};

constexpr uint32_t kHopMs = 250;  // con il salto: 250 ms su ogni canale, 1-13

// channel 0 = salta i canali 1-13; 1-13 = fisso. Accende il Wi-Fi (in stazione, senza collegarsi a niente).
// false se il Wi-Fi non parte o il canale non si può usare (il Wi-Fi resta spento).
bool begin(uint8_t channel);
// Cambia canale senza spegnere: 0 = salto, 1-13 fisso. false se il canale non si può usare.
bool set_channel(uint8_t channel);
// Spegne la modalità promiscua e il Wi-Fi (WIFI_OFF). Si può chiamare sempre.
void end();
bool active();
bool hopping();
uint8_t channel();  // il canale in ascolto adesso (0 se spento)

void poll(uint32_t now_ms);  // salto di canale: va chiamata spesso dal ciclo principale
bool next(Frame& out);       // la prossima trama ricevuta, in ordine di arrivo
uint32_t lost();             // trame perse perché il ciclo principale non le ha prese in tempo

}  // namespace wifi_sniffer
