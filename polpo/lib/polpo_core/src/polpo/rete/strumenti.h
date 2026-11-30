// Polpo — Rete: piccoli strumenti senza hardware. Statistiche del ping, il suono del Cercatore di segnale, il perché
// di un collegamento Wi-Fi non riuscito e le reti salvate (nome, password, «è una rete tua?»).
//
// Le password stanno SOLO nella memoria interna del Polpo (NVS, non cifrata): non vengono mai mostrate (solo puntini),
// mai scritte nei registri e mai inviate con Polpo Link.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace polpo {
namespace rete {

// ---------------- ping ----------------

constexpr uint8_t kMaxPings = 10;

struct PingStats {
    uint8_t sent = 0, received = 0, lost = 0;
    int32_t min = -1, avg = -1, max = -1;  // millisecondi; -1 se non ha risposto nessuno
};
// `ms`: un valore per ogni richiesta, in ordine; negativo = nessuna risposta. La media è arrotondata.
PingStats ping_stats(const std::vector<int32_t>& ms);

// ---------------- Cercatore di segnale ----------------

struct Beep {
    uint32_t interval_ms;  // da un «bip» al successivo: più forte il segnale, più in fretta
    uint16_t hz;
    uint8_t volume;  // per l'altoparlante (0-255)
};
uint8_t signal_percent(int rssi);  // -95 dBm o meno = 0, -35 dBm o più = 100
Beep finder_beep(int rssi);

// ---------------- collegamento ----------------

// Il perché di una disconnessione o di un collegamento non riuscito (codici di ESP-IDF, wifi_err_reason_t).
const char* disconnect_reason(uint8_t reason);

// ---------------- reti salvate ----------------

constexpr size_t kMaxSaved = 8;
constexpr size_t kMaxSsidBytes = 32;
constexpr size_t kMinPassword = 8, kMaxPassword = 63;

struct SavedNetwork {
    std::string ssid;
    std::string password;  // vuota = rete aperta
    bool mine = false;     // «è una rete tua?»: solo sulle tue reti si cercano dispositivi e porte
};

// nullptr = va bene; altrimenti il motivo, in italiano.
const char* check_ssid(const std::string& ssid);          // 1-32 byte di testo UTF-8, senza caratteri di controllo
const char* check_password(const std::string& password);  // vuota, oppure 8-63 caratteri ASCII stampabili

// Una rete in una riga per la memoria interna: "1;<0|1>;<byte del nome>;<nome><password>". Nessuna cifratura.
std::string encode_saved(const SavedNetwork& n);
bool decode_saved(const std::string& text, SavedNetwork& out);  // false se rovinata o non valida

class SavedList {
public:
    enum class Put : uint8_t { Added, Updated, Full, Invalid };
    const std::vector<SavedNetwork>& all() const { return list_; }
    const SavedNetwork* find(const std::string& ssid) const;
    Put put(const SavedNetwork& n);  // aggiunge, o aggiorna quella con lo stesso nome
    bool forget(const std::string& ssid);
    void clear() { list_.clear(); }

private:
    std::vector<SavedNetwork> list_;
};

}  // namespace rete
}  // namespace polpo
