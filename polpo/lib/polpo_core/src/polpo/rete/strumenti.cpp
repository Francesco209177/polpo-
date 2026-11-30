#include "polpo/rete/strumenti.h"

#include "polpo/util/utf8.h"

namespace polpo {
namespace rete {

PingStats ping_stats(const std::vector<int32_t>& ms) {
    PingStats s;
    int64_t sum = 0;
    for (int32_t v : ms) {
        if (s.sent < 255) ++s.sent;
        if (v < 0) {
            if (s.lost < 255) ++s.lost;
            continue;
        }
        if (s.received < 255) ++s.received;
        sum += v;
        if (s.min < 0 || v < s.min) s.min = v;
        if (v > s.max) s.max = v;
    }
    if (s.received) s.avg = static_cast<int32_t>((sum + s.received / 2) / s.received);
    return s;
}

uint8_t signal_percent(int rssi) {
    if (rssi <= -95) return 0;
    if (rssi >= -35) return 100;
    return static_cast<uint8_t>((rssi + 95) * 100 / 60);
}

Beep finder_beep(int rssi) {
    const uint32_t p = signal_percent(rssi);
    const uint32_t far = 100 - p;  // 0 = vicinissimo
    Beep b;
    b.interval_ms = 70 + 1430 * far * far / 10000;  // da 1,5 s (lontano) a 70 ms (vicino): come un contatore Geiger
    b.hz = static_cast<uint16_t>(700 + 16 * p);     // da 700 a 2300 Hz
    b.volume = static_cast<uint8_t>(70 + 150 * p / 100);
    return b;
}

const char* disconnect_reason(uint8_t reason) {
    switch (reason) {
        case 15:   // 4WAY_HANDSHAKE_TIMEOUT
        case 202:  // AUTH_FAIL
        case 204:  // HANDSHAKE_TIMEOUT
            return "password sbagliata";
        case 201: return "rete assente: il Polpo non la vede";
        case 2: return "il router non risponde (segnale debole?)";
        case 210:
        case 211: return "sicurezza della rete non adatta (rete WEP o WPA vecchia?)";
        case 212: return "segnale troppo debole";
        case 200: return "la rete non risponde più (segnale perso)";
        case 3:
        case 8: return "scollegato";
        case 5: return "il router ha troppi dispositivi collegati";
        case 23: return "rete aziendale (802.1X): non supportata";
        case 203:
        case 205: return "il router ha rifiutato il collegamento";
        default: return "collegamento non riuscito";
    }
}

// ---------------- reti salvate ----------------

const char* check_ssid(const std::string& ssid) {
    if (ssid.empty()) return "manca il nome della rete";
    if (ssid.size() > kMaxSsidBytes) return "il nome della rete è più lungo di 32 byte";
    if (!utf8_valid(ssid)) return "il nome della rete non è testo valido";
    for (unsigned char c : ssid)
        if (c < 0x20 || c == 0x7F) return "il nome della rete contiene caratteri non validi";
    return nullptr;
}

const char* check_password(const std::string& password) {
    if (password.empty()) return nullptr;  // rete aperta
    if (password.size() < kMinPassword) return "la password deve avere almeno 8 caratteri";
    if (password.size() > kMaxPassword) return "la password può avere al massimo 63 caratteri";
    for (unsigned char c : password)
        if (c < 0x20 || c > 0x7E) return "la password può contenere solo lettere, numeri e simboli senza accenti";
    return nullptr;
}

std::string encode_saved(const SavedNetwork& n) {
    return std::string("1;") + (n.mine ? "1" : "0") + ";" + std::to_string(n.ssid.size()) + ";" + n.ssid + n.password;
}

bool decode_saved(const std::string& text, SavedNetwork& out) {
    if (text.size() < 7 || text.compare(0, 2, "1;") != 0 || (text[2] != '0' && text[2] != '1') || text[3] != ';') return false;
    size_t i = 4, len = 0;
    const size_t digits = i;
    while (i < text.size() && text[i] >= '0' && text[i] <= '9' && i - digits < 2) len = len * 10 + static_cast<size_t>(text[i++] - '0');
    if (i == digits || i >= text.size() || text[i] != ';') return false;
    ++i;
    if (len == 0 || len > kMaxSsidBytes || i + len > text.size()) return false;
    SavedNetwork n;
    n.mine = text[2] == '1';
    n.ssid = text.substr(i, len);
    n.password = text.substr(i + len);
    if (check_ssid(n.ssid) || check_password(n.password)) return false;
    out = n;
    return true;
}

const SavedNetwork* SavedList::find(const std::string& ssid) const {
    for (const SavedNetwork& n : list_)
        if (n.ssid == ssid) return &n;
    return nullptr;
}

SavedList::Put SavedList::put(const SavedNetwork& n) {
    if (check_ssid(n.ssid) || check_password(n.password)) return Put::Invalid;
    for (SavedNetwork& old : list_)
        if (old.ssid == n.ssid) {
            old = n;
            return Put::Updated;
        }
    if (list_.size() >= kMaxSaved) return Put::Full;
    list_.push_back(n);
    return Put::Added;
}

bool SavedList::forget(const std::string& ssid) {
    for (size_t i = 0; i < list_.size(); ++i)
        if (list_[i].ssid == ssid) {
            list_.erase(list_.begin() + static_cast<long>(i));
            return true;
        }
    return false;
}

}  // namespace rete
}  // namespace polpo
