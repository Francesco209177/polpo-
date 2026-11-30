// Polpo — scegliere una rete Wi-Fi da una scansione (Cercatore di segnale, Rete › Reti salvate › Aggiungi).
#pragma once

#include <cstdint>
#include <functional>
#include <string>

struct ScannedNetwork {
    std::string ssid, bssid;  // bssid "AA:BB:CC:DD:EE:FF"
    int rssi = 0;
    uint8_t channel = 0;
    bool open = false;  // senza password
};

// Scansione (senza staccare la rete collegata), elenco per segnale, OK sceglie: la schermata si chiude e `pick` riceve
// la rete. Le reti nascoste si possono scegliere solo se `allow_hidden`.
void open_network_picker(const std::string& title, bool allow_hidden, std::function<void(const ScannedNetwork&)> pick);
