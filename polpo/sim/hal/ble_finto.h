// Polpo — simulatore: il telefono finto che usa Polpo Link via Bluetooth (vedi hal/ble.cpp e host/sim.h).
// Fa ciò che farebbe un telefono vero: si collega al Polpo, si abbina scrivendo il codice mostrato sullo schermo,
// scrive righe a pezzi di MTU − 3 byte e riceve le notifiche. Nessun segnale Bluetooth vero.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace sim {

std::string ble_collega(bool abbinato);  // abbinato: il telefono crede di avere già un legame con il Polpo
std::string ble_abbina(uint32_t codice);  // il codice di 6 cifre scritto sul telefono
std::string ble_scollega();
int ble_scrivi(const uint8_t* dati, size_t n);  // pezzi scritti, -1 se rifiutato (non collegato o non abbinato)
size_t ble_leggi(uint8_t* dati, size_t max);    // byte arrivati con le notifiche
std::string ble_stato();                         // e azzera i contatori di scritture e notifiche

}  // namespace sim
