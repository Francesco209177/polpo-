#include "polpo/wids/frame.h"

#include <cstring>

namespace polpo {
namespace wids {
namespace {

// Sottotipi delle trame di gestione (tipo 0).
constexpr uint8_t kProbeResponse = 5;
constexpr uint8_t kBeacon = 8;
constexpr uint8_t kDisassoc = 10;
constexpr uint8_t kDeauth = 12;

constexpr size_t kHeader = 24;     // controllo, durata, 3 indirizzi, sequenza
constexpr size_t kBssidAt = 16;    // indirizzo 3
constexpr size_t kFixedFields = 12;  // beacon / probe response: marca temporale, intervallo, capacità

uint16_t le16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }

// Le AKM che richiedono WPA3 (o una sicurezza equivalente): SAE, FT-SAE, Suite B, FT-802.1X-SHA384, OWE,
// SAE-EXT-KEY, FT-SAE-EXT-KEY. Le altre note (802.1X, PSK, FT, SHA256, FILS...) valgono come WPA2.
bool wpa3_akm(uint8_t type) {
    switch (type) {
        case 8: case 9: case 11: case 12: case 13: case 18: case 24: case 25: return true;
        default: return false;
    }
}

// Elemento RSN (48): WPA2, oppure WPA3 se TUTTE le AKM standard sono di WPA3 (una rete in modalità di transizione
// WPA2/WPA3 accetta anche WPA2, quindi vale WPA2). Unknown se l'elemento è rovinato.
Auth rsn_auth(const uint8_t* p, size_t n) {
    if (n < 2 || le16(p) != 1) return Auth::Unknown;
    size_t i = 2;
    if (n == i) return Auth::Wpa2;  // campi seguenti assenti: valori predefiniti
    if (n < i + 4) return Auth::Unknown;
    i += 4;  // cifratura di gruppo
    if (n == i) return Auth::Wpa2;
    if (n < i + 2) return Auth::Unknown;
    const size_t pairwise = le16(p + i);
    i += 2;
    if (n < i + 4 * pairwise) return Auth::Unknown;
    i += 4 * pairwise;
    if (n == i) return Auth::Wpa2;
    if (n < i + 2) return Auth::Unknown;
    const size_t akms = le16(p + i);
    i += 2;
    if (n < i + 4 * akms) return Auth::Unknown;
    bool standard = false, all_wpa3 = true;
    for (size_t k = 0; k < akms; ++k, i += 4) {
        if (p[i] != 0x00 || p[i + 1] != 0x0F || p[i + 2] != 0xAC) continue;  // AKM di un produttore: non si giudica
        standard = true;
        if (!wpa3_akm(p[i + 3])) all_wpa3 = false;
    }
    return standard && all_wpa3 ? Auth::Wpa3 : Auth::Wpa2;
}

// Lunghezza della sequenza UTF-8 valida che parte da p (0 se non è valida). Niente sequenze troppo lunghe,
// surrogati o codici oltre U+10FFFF.
size_t utf8_seq(const uint8_t* p, size_t n) {
    const uint8_t c = p[0];
    size_t len;
    uint32_t cp;
    if (c < 0x80) return 1;
    if ((c & 0xE0) == 0xC0) len = 2, cp = c & 0x1F;
    else if ((c & 0xF0) == 0xE0) len = 3, cp = c & 0x0F;
    else if ((c & 0xF8) == 0xF0) len = 4, cp = c & 0x07;
    else return 0;
    if (len > n) return 0;
    for (size_t k = 1; k < len; ++k) {
        if ((p[k] & 0xC0) != 0x80) return 0;
        cp = (cp << 6) | (p[k] & 0x3F);
    }
    if ((len == 2 && cp < 0x80) || (len == 3 && cp < 0x800) || (len == 4 && cp < 0x10000)) return 0;
    if (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF) || (cp >= 0x80 && cp <= 0x9F)) return 0;
    return len;
}

// Nome della rete ripulito: caratteri di controllo e byte non UTF-8 diventano "?". Tutto a zero = rete nascosta.
void copy_ssid(const uint8_t* p, size_t n, char* out) {
    bool all_zero = true;
    for (size_t i = 0; i < n; ++i)
        if (p[i]) all_zero = false;
    size_t o = 0;
    if (!all_zero) {
        for (size_t i = 0; i < n;) {
            const size_t len = utf8_seq(p + i, n - i);
            if (len == 0 || (len == 1 && (p[i] < 0x20 || p[i] == 0x7F))) {
                out[o++] = '?';
                ++i;
                continue;
            }
            std::memcpy(out + o, p + i, len);
            o += len;
            i += len;
        }
    }
    out[o] = '\0';
}

}  // namespace

const char* auth_name(Auth a) {
    switch (a) {
        case Auth::Open: return "open";
        case Auth::Wep: return "wep";
        case Auth::Wpa: return "wpa";
        case Auth::Wpa2: return "wpa2";
        case Auth::Wpa3: return "wpa3";
        default: return "unknown";
    }
}

bool wanted(const uint8_t* data, size_t len) {
    if (!data || len < 2) return false;
    const uint8_t fc = data[0];
    if ((fc & 0x03) != 0 || ((fc >> 2) & 0x03) != 0) return false;  // versione 0, tipo gestione
    const uint8_t sub = fc >> 4;
    return sub == kBeacon || sub == kProbeResponse || sub == kDeauth || sub == kDisassoc;
}

bool parse_mgmt(const uint8_t* data, size_t len, MgmtFrame& out) {
    out = MgmtFrame{};
    if (!wanted(data, len) || len < kHeader) return false;
    const uint8_t sub = data[0] >> 4, flags = data[1];
    if (flags & 0x03) return false;  // verso/da il sistema di distribuzione: non esiste per la gestione
    const size_t header = kHeader + ((flags & 0x80) ? 4 : 0);  // +HTC
    if (len < header) return false;
    std::memcpy(out.bssid, data + kBssidAt, 6);  // solo l'indirizzo 3; gli indirizzi 1 e 2 non si toccano

    if (sub == kDeauth || sub == kDisassoc) {  // il motivo e il resto (forse cifrati, con 802.11w) non servono
        out.kind = sub == kDeauth ? FrameKind::Deauth : FrameKind::Disassoc;
        return true;
    }
    if (flags & 0x40) return false;  // un beacon non è mai cifrato
    out.kind = sub == kBeacon ? FrameKind::Beacon : FrameKind::ProbeResponse;
    if (len < header + kFixedFields) return false;
    const bool privacy = (le16(data + header + 10) & 0x0010) != 0;
    bool ssid_found = false, rsn_found = false, wpa_found = false, truncated = false;
    Auth rsn = Auth::Unknown;
    size_t i = header + kFixedFields;
    while (i + 2 <= len) {
        const uint8_t id = data[i];
        const size_t n = data[i + 1];
        const uint8_t* body = data + i + 2;
        if (i + 2 + n > len) {  // elemento troncato: si tiene ciò che c'era prima, se c'era il nome
            if (!ssid_found) return false;
            truncated = true;
            break;
        }
        if (id == 0 && !ssid_found) {
            if (n > kMaxSsid) return false;
            copy_ssid(body, n, out.ssid);
            ssid_found = true;
        } else if (id == 48 && !rsn_found) {
            rsn = rsn_auth(body, n);
            rsn_found = true;
        } else if (id == 221 && n >= 4 && body[0] == 0x00 && body[1] == 0x50 && body[2] == 0xF2 && body[3] == 0x01) {
            wpa_found = true;  // WPA "vecchio" (elemento del produttore Microsoft, tipo 1)
        }
        i += 2 + n;
    }
    if (rsn_found) out.auth = rsn;
    else if (wpa_found) out.auth = Auth::Wpa;
    else if (privacy && truncated) out.auth = Auth::Unknown;  // protetta, ma l'elemento che dice come è perso
    else out.auth = privacy ? Auth::Wep : Auth::Open;
    return true;
}

}  // namespace wids
}  // namespace polpo
