// Polpo — Sentinella Wi-Fi: dalle trame di gestione lette (frame.h) agli allarmi. Logica pura, senza radio.
//
// Allarmi (al massimo uno ogni 30 s per rete e tipo; vedi studio/docs/PROTOCOLLO_POLPO_LINK.md):
//   deauth        almeno 10 trame di disconnessione (deauth o disassoc) per lo stesso BSSID in 2 s
//   twin          stesso nome (non vuoto), BSSID diverso e sicurezza più debole: le reti con più router e la stessa
//                 sicurezza sono normali e non suonano
//   impostor      una delle "mie reti" trasmessa da un BSSID che non è nel suo elenco
//   beacon_flood  almeno 30 BSSID mai visti prima in 60 s. I primi 20 s dopo l'accensione (o dopo un cambio di
//                 canale) servono a imparare le reti che ci sono già: lì i BSSID nuovi non contano, altrimenti in un
//                 condominio con 40 reti la Sentinella suonerebbe appena accesa.
//
// Si conservano solo reti (BSSID, nome, sicurezza, canale, segnale): al massimo 64, si dimentica quella sentita meno
// di recente. Nessun indirizzo di dispositivi delle persone.
#pragma once

#include <ArduinoJson.h>

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "polpo/wids/frame.h"

namespace polpo {
namespace wids {

using Bssid = std::array<uint8_t, 6>;

constexpr size_t kMaxNetworks = 64;
constexpr size_t kMaxAlarms = 20;         // gli ultimi allarmi tenuti in memoria (e in wids.state)
constexpr size_t kStateNetworks = 40;     // reti in wids.state (le più forti)
constexpr uint32_t kCooldownMs = 30000;   // un allarme ogni 30 s al massimo per rete e tipo
constexpr uint32_t kDeauthWindowMs = 2000;
constexpr uint32_t kDeauthThreshold = 10;
constexpr uint32_t kFloodWindowMs = 60000;
constexpr uint32_t kFloodThreshold = 30;
constexpr uint32_t kLearnMs = 20000;      // apprendimento all'accensione e a ogni cambio di canale
constexpr size_t kMaxMine = 8;            // "mie reti"
constexpr size_t kMaxMineBssids = 4;      // BSSID per rete
constexpr uint8_t kChannels = 13;         // canali 1-13 (Europa)

enum class AlarmType : uint8_t { Deauth, Twin, Impostor, BeaconFlood };
const char* alarm_type_name(AlarmType t);  // "deauth", "twin", "impostor", "beacon_flood"

struct Network {
    Bssid bssid{};
    std::string ssid;  // "" = nascosta
    Auth auth = Auth::Unknown;
    uint8_t channel = 0;
    int8_t rssi = -127;
    uint32_t frames = 0;   // beacon e probe response sentiti da questa rete
    uint32_t last_ms = 0;  // ultima volta che si è sentita
    uint32_t channel_ms = 0;  // ultima volta che si è sentita sul canale scritto qui
};

struct Alarm {
    AlarmType type = AlarmType::Deauth;
    std::string ssid;
    Bssid bssid{};  // per beacon_flood: l'ultima rete nuova
    uint8_t channel = 0;
    uint32_t count = 0;  // le trame (o i BSSID nuovi, per beacon_flood) che l'hanno fatto scattare
    int8_t rssi = -127;
    uint32_t t_ms = 0;   // dall'accensione della Sentinella
    uint32_t seq = 0;    // 1, 2, 3... nell'ordine in cui sono scattati
};

struct MyNetwork {
    std::string ssid;
    std::vector<Bssid> bssids;
};

struct ChannelStats {
    uint32_t networks = 0;
    uint32_t frames = 0;
};

class Sentinella {
public:
    Sentinella();
    // Riparte da zero: niente reti, contatori, allarmi; il tempo dell'accensione è `now_ms`.
    void reset(uint32_t now_ms);
    // Cambio di canale: le reti nuove dei prossimi 20 s non contano per beacon_flood.
    void relearn(uint32_t now_ms);
    void set_mine(std::vector<MyNetwork> mine);
    const std::vector<MyNetwork>& mine() const { return mine_; }

    // Una trama letta sul canale `channel` con segnale `rssi`, ricevuta all'istante `now_ms`. Restituisce gli
    // allarmi scattati (di solito nessuno).
    std::vector<Alarm> feed(const MgmtFrame& f, int8_t rssi, uint8_t channel, uint32_t now_ms);
    // Per comodità (prove): legge i byte e poi come sopra; le trame scartate non contano.
    std::vector<Alarm> feed_raw(const uint8_t* data, size_t len, int8_t rssi, uint8_t channel, uint32_t now_ms);

    const std::vector<Network>& networks() const { return nets_; }
    std::vector<const Network*> networks_by_signal() const;  // dal segnale più forte (poi per BSSID)
    bool is_mine(const Network& n) const;
    const std::vector<Alarm>& alarms() const { return alarms_; }  // gli ultimi 20, dal più vecchio
    uint32_t alarms_total() const { return seq_; }
    uint32_t frames() const { return frames_; }
    ChannelStats channel_stats(uint8_t channel) const;  // 1-13
    uint32_t elapsed_ms(uint32_t now_ms) const { return now_ms - start_ms_; }

private:
    struct Deauths {
        Bssid bssid{};
        uint32_t times[16] = {};
        uint8_t n = 0, head = 0;
        uint32_t last_ms = 0;
    };
    struct Cooldown {
        AlarmType type;
        Bssid bssid;
        uint32_t ms;
    };
    Network* find(const Bssid& b);
    bool seen_before(const Bssid& b);  // e lo segna come visto
    bool allow(AlarmType t, const Bssid& b, uint32_t now_ms);
    void raise(std::vector<Alarm>& out, AlarmType t, const std::string& ssid, const Bssid& b, uint8_t channel,
               uint32_t count, int8_t rssi, uint32_t now_ms);
    void on_beacon(const MgmtFrame& f, int8_t rssi, uint8_t channel, uint32_t now_ms, std::vector<Alarm>& out);
    void on_deauth(const MgmtFrame& f, int8_t rssi, uint8_t channel, uint32_t now_ms, std::vector<Alarm>& out);

    std::vector<Network> nets_;
    std::vector<Alarm> alarms_;
    std::vector<MyNetwork> mine_;
    std::vector<Deauths> deauths_;
    std::vector<Cooldown> cooldowns_;
    std::vector<uint8_t> seen_;  // filtro di Bloom dei BSSID già visti (8192 bit)
    uint32_t flood_times_[64] = {};
    uint8_t flood_n_ = 0, flood_head_ = 0;
    uint32_t frames_ = 0;
    uint32_t channel_frames_[kChannels + 1] = {};
    uint32_t start_ms_ = 0, learn_until_ms_ = 0;
    uint32_t seq_ = 0;
};

// ---------------- testo ----------------

std::string bssid_text(const Bssid& b);                 // "AA:BB:CC:DD:EE:FF"
bool parse_bssid(const std::string& s, Bssid& out);     // accetta maiuscole e minuscole, solo con i due punti

// ---------------- Polpo Link (JSON) ----------------

void alarm_to_json(const Alarm& a, JsonObject o);  // {type, ssid, bssid, channel, count, rssi, t_s}
// wids.state: active, channel, frames, networks (≤ 40, le più forti), channels (13), alarms (≤ 20).
// Con s == nullptr (Sentinella spenta) elenchi vuoti e contatori a zero.
void state_to_json(const Sentinella* s, bool active, uint8_t channel, JsonDocument& d);
void stats_to_json(const Sentinella& s, uint8_t channel, JsonDocument& d);  // wids.stats {frames, networks, channel}

// "Mie reti" (argomento `mine` di wids.start e file /polpo/wifi/mie_reti.json): [{"ssid": "…", "bssids": ["…"]}].
// strict (Polpo Link): oltre 8 reti, 4 BSSID, nomi vuoti o più lunghi di 32 byte e BSSID scritti male sono errori;
// altrimenti (il file, magari scritto a mano) si tengono le voci buone e si scartano le altre.
bool mine_from_json(JsonVariantConst v, bool strict, std::vector<MyNetwork>& out, std::string& error);
bool mine_from_text(const std::string& text, std::vector<MyNetwork>& out);  // il file: false se non è JSON
std::string mine_to_text(const std::vector<MyNetwork>& mine);               // il file (indentato)

// ---------------- registro (/polpo/logs/sentinella.csv) ----------------

extern const char* const kAlarmCsvHeader;  // "t_s,tipo,ssid,bssid,canale,trame\n"
std::string alarm_csv(const Alarm& a);     // una riga, con \n

}  // namespace wids
}  // namespace polpo
