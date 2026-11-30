// Polpo — Bluetooth Low Energy: scansione dei dispositivi vicini, telecomando multimediale (HID Consumer Control) da
// abbinare al proprio telefono o PC e servizio GATT di Polpo Link (studio/docs/PROTOCOLLO_POLPO_LINK.md).
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace ble {

struct Device {
    std::string name;
    std::string addr;
    int rssi = -127;
    bool has_mfr = false;
    uint16_t mfr_id = 0;
    bool connectable = false;
    uint8_t services = 0;
};

bool scan_start(uint32_t duration_ms);
bool scanning();
std::vector<Device> scan_results();  // ordinati per segnale

// Codici "Consumer" HID più usati.
constexpr uint16_t kPlayPause = 0xCD;
constexpr uint16_t kNext = 0xB5;
constexpr uint16_t kPrev = 0xB6;
constexpr uint16_t kVolUp = 0xE9;
constexpr uint16_t kVolDown = 0xEA;
constexpr uint16_t kMute = 0xE2;

// Il telecomando non parte mentre il Link via Bluetooth è acceso: false anche in quel caso.
bool remote_begin(const char* name);
bool remote_connected();
void remote_press(uint16_t usage);

// Ferma scansione e telecomando. Se il Link via Bluetooth è acceso il Bluetooth resta acceso per lui; altrimenti
// si spegne del tutto e libera la memoria.
void end();

// ---------------- Polpo Link via Bluetooth ----------------
// Servizio 506f6c70-6f4c-696e-6b00-000000000001: RX ...0002 (scrittura con risposta) e TX ...0003 (notifiche),
// entrambe cifrate e autenticate, comprese le iscrizioni alle notifiche. Abbinamento LE Secure Connections con
// protezione MITM e legame salvato: il Polpo (solo schermo) mostra un codice di 6 cifre. Le regole su quando ci si
// può abbinare e su chi va scollegato stanno in src/link/porta.cpp; qui c'è solo la pila Bluetooth.

struct LinkState {
    bool on = false;          // servizio attivo e annunciato
    bool connected = false;   // un dispositivo è collegato (magari non ancora abbinato)
    bool secure = false;      // cifrato, autenticato e con legame salvato: si possono scambiare righe
    bool subscribed = false;  // ha chiesto le notifiche di TX
    bool refused = false;     // ha chiesto di abbinarsi quando non era permesso: va scollegato
    uint16_t mtu = 23;
    uint32_t connection = 0;  // cambia a ogni nuovo collegamento
    uint32_t passkey = 0;     // l'ultimo codice da mostrare
    uint32_t passkeys = 0;    // quanti codici sono stati chiesti (cambia quando ne arriva uno nuovo)
    uint32_t paired = 0;      // abbinamenti riusciti
    uint32_t failed = 0;      // abbinamenti falliti
    uint32_t rx_lost = 0;     // byte ricevuti e persi perché la memoria di ricezione era piena
};

bool link_begin();  // accende servizio e annunci («Polpo-XXXX»)
void link_end();    // scollega, smette di annunciare e spegne il Bluetooth se non serve ad altro
bool link_active();
std::string link_name();  // «Polpo-XXXX»: le ultime 4 cifre esadecimali dell'indirizzo Bluetooth
LinkState link_state();
void link_allow_pairing(bool allow);  // la finestra di abbinamento, decisa da chi la mostra
size_t link_read(uint8_t* out, size_t max);      // byte arrivati su RX
bool link_notify(const uint8_t* data, size_t n);  // un pezzo su TX; false se adesso non parte (si riprova)
void link_disconnect();
int bonds();          // dispositivi abbinati; -1 se non si sa (Bluetooth spento)
bool forget_bonds();  // cancella tutti i legami (anche quello del telecomando)

}  // namespace ble
