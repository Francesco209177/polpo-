// Polpo — Sentinella Wi-Fi: lettura delle trame di gestione 802.11 (solo ascolto).
//
// Dalla trama si leggono SOLO: tipo e sottotipo, il BSSID (indirizzo 3, l'indirizzo pubblico del router) e, da beacon
// e probe response, il nome della rete e la sicurezza (elementi RSN e WPA, bit "privacy"). Gli indirizzi 1 e 2, che
// possono essere quelli dei dispositivi delle persone, non vengono mai letti né copiati: la struttura MgmtFrame non ha
// nemmeno un campo dove metterli. Le richieste di probe (i telefoni che cercano le reti), le trame di autenticazione e
// associazione, le azioni e tutto il resto vengono scartate subito. Niente EAPOL, handshake o PMKID: sono trame di
// dati, che il filtro della radio non lascia nemmeno arrivare.
//
// Nessuna memoria allocata: la lettura gira anche dentro il compito Wi-Fi (src/hal/wifi_sniffer.cpp).
#pragma once

#include <cstddef>
#include <cstdint>

namespace polpo {
namespace wids {

// Sicurezza di una rete, dalla più debole alla più forte. Unknown: elementi rovinati, non si può dire.
enum class Auth : uint8_t { Open = 0, Wep = 1, Wpa = 2, Wpa2 = 3, Wpa3 = 4, Unknown = 0xFF };
const char* auth_name(Auth a);  // "open", "wep", "wpa", "wpa2", "wpa3", "unknown" (come nel protocollo)

enum class FrameKind : uint8_t { Beacon, ProbeResponse, Deauth, Disassoc };

constexpr size_t kMaxSsid = 32;

struct MgmtFrame {
    FrameKind kind = FrameKind::Beacon;
    uint8_t bssid[6] = {};     // indirizzo 3: la rete (il router)
    char ssid[kMaxSsid + 1] = {};  // UTF-8 ripulito; "" = rete nascosta o trama di disconnessione
    Auth auth = Auth::Unknown;     // solo beacon e probe response
};

// La trama vista dalla radio (l'intestazione 802.11 parte da data[0], senza i 4 byte del controllo finale FCS).
// true solo per beacon, probe response, deauthentication e disassociation ben formati; false per tutto il resto
// (richieste di probe comprese) e per le trame corte o rovinate.
bool parse_mgmt(const uint8_t* data, size_t len, MgmtFrame& out);

// Guarda solo i primi due byte (controllo della trama): è una delle quattro trame che interessano?
bool wanted(const uint8_t* data, size_t len);

}  // namespace wids
}  // namespace polpo
