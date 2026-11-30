// Polpo — simulatore: il mondo inventato intorno al Polpo e i comandi con cui l'ospite lo cambia.
// Qui si "vedono" anche le trasmissioni del firmware (infrarossi, 433 MHz): vengono decodificate e raccontate
// con un evento, ma nessuna onda viene emessa. E qui ci sono le trame Wi-Fi "nell'aria" per la Sentinella.
#include "mondo.h"

#include <ArduinoJson.h>

#include <array>
#include <cstdio>
#include <cstring>
#include <memory>

#include "nucleo.h"
#include "polpo/ir/ir_codec.h"
#include "polpo/rete/indirizzi.h"
#include "polpo/ir/ir_signal.h"
#include "polpo/nfc/ndef.h"

namespace sim {
namespace {

// Creato al primo uso: così non dipende dall'ordine in cui il programma prepara le variabili globali.
Mondo& mondo_unico() {
    static Mondo m;
    return m;
}
#define g_mondo (mondo_unico())

// Piedini del Cardputer (vedi polpo/include/board_pins.h).
constexpr int kPinIrTx = 44;
constexpr int kPinGroveBianco = 1;  // ricevitore 433 e IR Unit
constexpr int kPinGroveGiallo = 2;  // trasmettitore 433

// ---------------- trasmissioni viste dal mondo ----------------

void vista_ir(const std::vector<Impulso>& impulsi, uint32_t portante) {
    // impulsi alti = luce accesa (la portante modula il livello alto)
    std::vector<uint32_t> durate;
    for (const Impulso& i : impulsi) {
        const bool acceso = i.alto;
        if (durate.empty() && !acceso) continue;
        if ((durate.size() % 2 == 1) == acceso) durate.back() += i.us;  // stesso livello di prima: si somma
        else durate.push_back(i.us);
    }
    if (!durate.empty() && durate.size() % 2 == 0) durate.pop_back();
    polpo::IrSignal s;
    std::string j = "{\"tipo\":\"ir.tx\",\"portante\":" + std::to_string(portante) + ",\"impulsi\":" + std::to_string(durate.size());
    if (polpo::ir_decode(durate, s) && !s.raw) {
        j += ",\"protocollo\":" + json_testo(polpo::ir_protocol_info(s.protocol).name) + ",\"indirizzo\":" + std::to_string(s.address) + ",\"comando\":" + std::to_string(s.command);
    }
    evento(j + ",\"nota\":\"SIMULATO: nessuna luce infrarossa emessa\"}");
}

// Decodifica un codice fisso in stile PT2262/EV1527 (protocollo 1 di rc-switch): 0 = 1:3, 1 = 3:1, pausa lunga 1:31.
bool decodifica_433(const std::vector<int32_t>& d, uint32_t& valore, int& bit, int& impulso) {
    for (size_t inizio = 0; inizio + 1 < d.size(); ++inizio) {
        if (d[inizio] <= 0) continue;
        uint32_t v = 0;
        int n = 0;
        long somma = 0;
        size_t i = inizio;
        for (; i + 1 < d.size() && d[i] > 0 && d[i + 1] < 0; i += 2) {
            const int su = d[i], giu = -d[i + 1];
            if (giu > su * 12) break;  // pausa di sincronismo: il codice è finito
            if (giu > su * 2 && giu < su * 5) v = v << 1;
            else if (su > giu * 2 && su < giu * 5) v = (v << 1) | 1u;
            else { n = -1; break; }
            somma += su + giu;
            if (++n > 32) { n = -1; break; }
        }
        if (n >= 8 && i + 1 < d.size() && d[i] > 0 && -d[i + 1] > d[i] * 12) {
            valore = v;
            bit = n;
            impulso = static_cast<int>(somma / (4L * n));
            return true;
        }
    }
    return false;
}

void vista_433(const std::vector<int32_t>& durate) {
    if (durate.empty()) return;
    uint64_t totale = 0;
    for (int32_t v : durate) totale += static_cast<uint64_t>(v < 0 ? -v : v);
    std::string j = "{\"tipo\":\"rf.tx\",\"impulsi\":" + std::to_string(durate.size()) + ",\"ms\":" + std::to_string(totale / 1000);
    uint32_t valore = 0;
    int bit = 0, impulso = 0;
    if (decodifica_433(durate, valore, bit, impulso)) j += ",\"valore\":" + std::to_string(valore) + ",\"bit\":" + std::to_string(bit) + ",\"impulso\":" + std::to_string(impulso);
    evento(j + ",\"nota\":\"SIMULATO: nessuna onda radio emessa\"}");
}

// Il trasmettitore 433 pilotato a mano (rc-switch): si raccolgono i fronti finché non c'è una pausa di 40 ms.
struct Tx433 {
    bool livello = false;
    uint64_t ultimo = 0;
    uint64_t generazione = 0;
    std::vector<int32_t> durate;
};
Tx433& tx433_unico() {
    static Tx433 t;
    return t;
}
#define g_tx433 (tx433_unico())

void fronte_433(bool livello) {
    if (g_mondo.modulo != Modulo::Rf433) return;  // nessun trasmettitore collegato: il piedino si muove a vuoto
    if (livello == g_tx433.livello) return;
    const uint64_t ora = ora_us();
    if (!g_tx433.durate.empty() || g_tx433.livello) {
        const int32_t d = static_cast<int32_t>(std::min<uint64_t>(ora - g_tx433.ultimo, 2000000));
        g_tx433.durate.push_back(g_tx433.livello ? d : -d);
    }
    g_tx433.livello = livello;
    g_tx433.ultimo = ora;
    const uint64_t g = ++g_tx433.generazione;
    tra(40000, [g] {
        if (g != g_tx433.generazione) return;
        std::vector<int32_t> d;
        d.swap(g_tx433.durate);
        vista_433(d);
    });
}

// ---------------- oggetti del mondo che "parlano" al Polpo ----------------

// Protocolli del telecomando finto a 433 MHz, nello stile di rc-switch: {impulso µs, sincronismo, zero, uno} in multipli dell'impulso.
struct Proto433 {
    int impulso, sync_su, sync_giu, zero_su, zero_giu, uno_su, uno_giu;
};
const Proto433 kProto433[] = {{350, 1, 31, 1, 3, 3, 1}, {650, 1, 10, 1, 2, 2, 1}};

std::string premi_433(uint32_t valore, int bit, int protocollo, int impulso, int ripetizioni) {
    if (g_mondo.modulo != Modulo::Rf433) return "{\"ok\":false,\"errore\":\"nessun ricevitore 433 collegato alla porta Grove\"}";
    if (protocollo < 1 || protocollo > 2 || bit < 1 || bit > 32) return "{\"ok\":false,\"errore\":\"il telecomando finto conosce solo i protocolli 1 e 2, fino a 32 bit\"}";
    Proto433 p = kProto433[protocollo - 1];
    if (impulso > 0) p.impulso = impulso;
    uint64_t t = 1000;
    auto fronte = [&t](bool livello, uint64_t dopo) {
        tra(t, [livello] { pin_imposta(kPinGroveBianco, livello); });
        t += dopo;
    };
    for (int r = 0; r < ripetizioni; ++r) {
        for (int b = bit - 1; b >= 0; --b) {
            const bool uno = (valore >> b) & 1u;
            fronte(true, static_cast<uint64_t>(uno ? p.uno_su : p.zero_su) * p.impulso);
            fronte(false, static_cast<uint64_t>(uno ? p.uno_giu : p.zero_giu) * p.impulso);
        }
        fronte(true, static_cast<uint64_t>(p.sync_su) * p.impulso);
        fronte(false, static_cast<uint64_t>(p.sync_giu) * p.impulso);
    }
    return "{\"ok\":true,\"ms\":" + std::to_string(t / 1000) + "}";
}

std::string premi_ir(const std::vector<uint32_t>& durate) {
    if (g_mondo.modulo != Modulo::IrUnit) return "{\"ok\":false,\"errore\":\"nessuna IR Unit collegata alla porta Grove\"}";
    if (!rmt_in_ascolto(kPinGroveBianco)) return "{\"ok\":false,\"errore\":\"il Polpo non sta ascoltando gli infrarossi\"}";
    // Il ricevitore della IR Unit è attivo basso: livello 0 = luce presente.
    std::vector<Impulso> impulsi;
    uint64_t totale = 0;
    for (size_t i = 0; i < durate.size(); ++i) {
        impulsi.push_back({i % 2 == 1, durate[i]});
        totale += durate[i];
    }
    impulsi.push_back({true, 15000});  // silenzio finale: è ciò che fa chiudere la ricezione
    tra(totale + 15000, [impulsi] { rmt_consegna(kPinGroveBianco, impulsi); });
    return "{\"ok\":true,\"ms\":" + std::to_string(totale / 1000) + "}";
}

// ---------------- l'aria: trame Wi-Fi 802.11 inventate, per la Sentinella ----------------
// Costruite byte per byte come quelle vere e consegnate alla radio simulata (sim::wifi_consegna), che le fa arrivare
// al firmware solo se ascolta su quel canale e se il suo filtro le lascia passare.

using Mac = std::array<uint8_t, 6>;
const Mac kTutti = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
// Il telefono di una persona: compare nelle trame (indirizzo 1 o 2) ma non deve mai uscire dal firmware.
const Mac kTelefono = {0x66, 0x55, 0x44, 0x33, 0x22, 0x11};

bool leggi_mac(const std::string& s, Mac& m) {
    unsigned v[6];
    char coda;
    if (s.size() != 17 || std::sscanf(s.c_str(), "%2x:%2x:%2x:%2x:%2x:%2x%c", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &coda) != 6) return false;
    for (int i = 0; i < 6; ++i) m[i] = static_cast<uint8_t>(v[i]);
    return true;
}

std::vector<uint8_t> intestazione(uint8_t fc0, uint8_t fc1, const Mac& a1, const Mac& a2, const Mac& a3, uint16_t seq) {
    std::vector<uint8_t> t = {fc0, fc1, 0x3A, 0x01};
    for (const Mac* a : {&a1, &a2, &a3}) t.insert(t.end(), a->begin(), a->end());
    t.push_back(static_cast<uint8_t>(seq << 4));
    t.push_back(static_cast<uint8_t>(seq >> 4));
    return t;
}

void elemento(std::vector<uint8_t>& t, uint8_t id, const std::vector<uint8_t>& corpo) {
    t.push_back(id);
    t.push_back(static_cast<uint8_t>(corpo.size()));
    t.insert(t.end(), corpo.begin(), corpo.end());
}

std::vector<uint8_t> rsn(std::initializer_list<uint8_t> akm) {
    std::vector<uint8_t> r = {0x01, 0x00, 0x00, 0x0F, 0xAC, 0x04, 0x01, 0x00, 0x00, 0x0F, 0xAC, 0x04, static_cast<uint8_t>(akm.size()), 0x00};
    for (uint8_t a : akm) r.insert(r.end(), {0x00, 0x0F, 0xAC, a});
    r.insert(r.end(), {0x0C, 0x00});
    return r;
}

const char* const kSicurezze[] = {"aperta", "wep", "wpa", "wpa2", "wpa/wpa2", "enterprise", "wpa3", "wpa2/wpa3"};  // come wifi_auth_mode_t

int auth_da_testo(const std::string& s) {
    if (s == "open") return 0;
    for (int i = 0; i < 8; ++i)
        if (s == kSicurezze[i]) return i;
    return -1;
}

// Beacon (o probe response, indirizzata al telefono che l'ha chiesta) di una rete con la sicurezza `auth`.
std::vector<uint8_t> trama_beacon(bool risposta, const std::string& ssid, const Mac& bssid, int auth, int canale, uint16_t seq) {
    std::vector<uint8_t> t = intestazione(risposta ? 0x50 : 0x80, 0, risposta ? kTelefono : kTutti, bssid, bssid, seq);
    t.insert(t.end(), 8, 0x00);
    t.insert(t.end(), {0x64, 0x00, static_cast<uint8_t>(auth == 0 ? 0x01 : 0x11), 0x04});
    elemento(t, 0, std::vector<uint8_t>(ssid.begin(), ssid.end()));
    elemento(t, 1, {0x82, 0x84, 0x8B, 0x96, 0x0C, 0x12, 0x18, 0x24});
    elemento(t, 3, {static_cast<uint8_t>(canale)});
    switch (auth) {
        case 2: elemento(t, 221, {0x00, 0x50, 0xF2, 0x01, 0x01, 0x00, 0x00, 0x50, 0xF2, 0x02, 0x01, 0x00, 0x00, 0x50, 0xF2, 0x02, 0x01, 0x00, 0x00, 0x50, 0xF2, 0x02}); break;
        case 3: elemento(t, 48, rsn({2})); break;
        case 4:
            elemento(t, 48, rsn({2}));
            elemento(t, 221, {0x00, 0x50, 0xF2, 0x01, 0x01, 0x00, 0x00, 0x50, 0xF2, 0x02, 0x01, 0x00, 0x00, 0x50, 0xF2, 0x02, 0x01, 0x00, 0x00, 0x50, 0xF2, 0x02});
            break;
        case 5: elemento(t, 48, rsn({1})); break;
        case 6: elemento(t, 48, rsn({8})); break;
        case 7: elemento(t, 48, rsn({2, 8})); break;
        default: break;
    }
    elemento(t, 221, {0x00, 0x50, 0xF2, 0x02, 0x01, 0x01, 0x00, 0x00});  // WMM
    return t;
}

struct Raffica {
    std::string tipo;
    int totale = 0, inviate = 0, ricevute = 0;
};

// Manda `trama` dopo `dopo_us`; quando è partita l'ultima della raffica, un evento dice quante sono arrivate al firmware.
void nell_aria(const std::shared_ptr<Raffica>& r, uint64_t dopo_us, std::vector<uint8_t> trama, int rssi, int canale) {
    tra(dopo_us, [r, trama, rssi, canale] {
        if (wifi_consegna(trama, rssi, canale)) ++r->ricevute;
        if (++r->inviate == r->totale)
            evento("{\"tipo\":\"wifi.aria\",\"trama\":" + json_testo(r->tipo) + ",\"inviate\":" + std::to_string(r->inviate) +
                   ",\"ricevute\":" + std::to_string(r->ricevute) + ",\"nota\":\"SIMULATO: nessuna onda radio\"}");
    });
}

std::string aria(const JsonDocument& doc) {
    const std::string tipo = doc["tipo"] | "beacon";
    const int quante = std::max(1, std::min(2000, doc["quante"] | 1));
    const int ogni_ms = std::max(1, std::min(60000, doc["ogni_ms"] | 100));
    const int canale = doc["canale"] | 6;
    const int rssi = std::max(-100, std::min(-10, doc["rssi"] | -50));
    const std::string ssid = doc["ssid"] | "";
    Mac bssid{};
    const bool ha_bssid = doc["bssid"].is<const char*>();
    if (ha_bssid && !leggi_mac(doc["bssid"].as<const char*>(), bssid)) return "{\"ok\":false,\"errore\":\"bssid va scritto come AA:BB:CC:DD:EE:FF\"}";
    if (canale < 1 || canale > 14) return "{\"ok\":false,\"errore\":\"canale da 1 a 14\"}";
    const int auth = auth_da_testo(doc["sicurezza"] | (tipo == "flood" ? "aperta" : "wpa2"));
    if (auth < 0) return "{\"ok\":false,\"errore\":\"sicurezza: aperta, wep, wpa, wpa2, wpa/wpa2, enterprise, wpa3 o wpa2/wpa3\"}";
    auto r = std::make_shared<Raffica>();
    r->tipo = tipo;
    const uint64_t passo = static_cast<uint64_t>(ogni_ms) * 1000;
    if (tipo == "beacon" || tipo == "probe_resp") {
        const bool risposta = tipo == "probe_resp";
        if (ha_bssid) {
            r->totale = quante;
            for (int i = 0; i < quante; ++i) nell_aria(r, 1000 + i * passo, trama_beacon(risposta, ssid, bssid, auth, canale, static_cast<uint16_t>(i)), rssi, canale);
        } else {  // senza bssid: tutte le reti del mondo (quelle della scansione), ognuna sul suo canale
            const auto reti = g_mondo.reti;
            r->totale = quante * static_cast<int>(reti.size());
            if (r->totale == 0) return "{\"ok\":false,\"errore\":\"nel mondo non ci sono reti\"}";
            for (size_t j = 0; j < reti.size(); ++j) {
                Mac b{};
                if (!leggi_mac(reti[j].bssid, b)) b = Mac{0x02, 0, 0, 0, 0, static_cast<uint8_t>(j)};
                for (int i = 0; i < quante; ++i)
                    nell_aria(r, 1000 + j * 7000 + i * passo, trama_beacon(risposta, reti[j].ssid, b, reti[j].auth, reti[j].canale, static_cast<uint16_t>(i)), reti[j].rssi, reti[j].canale);
            }
        }
    } else if (tipo == "deauth" || tipo == "disassoc") {
        if (!ha_bssid) return "{\"ok\":false,\"errore\":\"manca il bssid della rete\"}";
        r->totale = quante;
        for (int i = 0; i < quante; ++i) {  // a nome del router (vero o falso) verso il telefono
            std::vector<uint8_t> t = intestazione(tipo == "deauth" ? 0xC0 : 0xA0, 0, kTelefono, bssid, bssid, static_cast<uint16_t>(i));
            t.insert(t.end(), {0x07, 0x00});
            nell_aria(r, 1000 + i * passo, t, rssi, canale);
        }
    } else if (tipo == "probe_req") {  // un telefono che cerca le sue reti
        r->totale = quante;
        for (int i = 0; i < quante; ++i) {
            std::vector<uint8_t> t = intestazione(0x40, 0, kTutti, kTelefono, kTutti, static_cast<uint16_t>(i));
            elemento(t, 0, std::vector<uint8_t>(ssid.begin(), ssid.end()));
            elemento(t, 1, {0x82, 0x84, 0x8B, 0x96});
            nell_aria(r, 1000 + i * passo, t, rssi, canale);
        }
    } else if (tipo == "dati") {  // traffico di una rete (sembra un EAPOL): la radio non deve nemmeno passarlo
        if (!ha_bssid) bssid = Mac{0xA4, 0x91, 0xB1, 0x2C, 0x10, 0x5E};
        r->totale = quante;
        for (int i = 0; i < quante; ++i) {
            std::vector<uint8_t> t = intestazione(0x08, 0x01, bssid, kTelefono, bssid, static_cast<uint16_t>(i));
            t.insert(t.end(), {0xAA, 0xAA, 0x03, 0x00, 0x00, 0x00, 0x88, 0x8E, 0x02, 0x03, 0x00, 0x5F});
            nell_aria(r, 1000 + i * passo, t, rssi, canale);
        }
    } else if (tipo == "flood") {  // tante reti finte, ognuna con un BSSID nuovo
        r->totale = quante;
        for (int i = 0; i < quante; ++i) {
            const Mac b = {0x02, 0xF1, 0x00, 0x00, static_cast<uint8_t>(i >> 8), static_cast<uint8_t>(i)};
            const std::string nome = (ssid.empty() ? std::string("Wi-Fi gratis") : ssid) + " " + std::to_string(i + 1);
            nell_aria(r, 1000 + i * passo, trama_beacon(false, nome, b, auth, canale, 0), rssi, canale);
        }
    } else {
        return "{\"ok\":false,\"errore\":\"tipo: beacon, probe_resp, deauth, disassoc, probe_req, dati o flood\"}";
    }
    const uint64_t ultima = (static_cast<uint64_t>(quante) - 1) * passo + 1000;
    return "{\"ok\":true,\"trame\":" + std::to_string(r->totale) + ",\"ms\":" + std::to_string(ultima / 1000) + "}";
}

std::string reti(const JsonDocument& doc) {
    auto leggi = [](JsonVariantConst v, ReteWifi& r) {
        Mac m;
        r.ssid = v["ssid"] | "";
        r.bssid = v["bssid"] | "";
        r.rssi = std::max(-100, std::min(-10, v["rssi"] | -60));
        r.canale = v["canale"] | 6;
        r.auth = auth_da_testo(v["sicurezza"] | "wpa2");
        return leggi_mac(r.bssid, m) && r.canale >= 1 && r.canale <= 14 && r.auth >= 0;
    };
    if (doc["reti"].is<JsonArrayConst>()) {
        std::vector<ReteWifi> nuove;
        for (JsonVariantConst v : doc["reti"].as<JsonArrayConst>()) {
            ReteWifi r{};
            if (!leggi(v, r)) return "{\"ok\":false,\"errore\":\"ogni rete vuole bssid, canale da 1 a 14 e una sicurezza valida\"}";
            nuove.push_back(r);
        }
        g_mondo.reti = nuove;
    }
    if (doc["aggiungi"].is<JsonObjectConst>()) {
        ReteWifi r{};
        if (!leggi(doc["aggiungi"], r)) return "{\"ok\":false,\"errore\":\"la rete vuole bssid, canale da 1 a 14 e una sicurezza valida\"}";
        auto& v = g_mondo.reti;
        v.erase(std::remove_if(v.begin(), v.end(), [&r](const ReteWifi& x) { return x.bssid == r.bssid; }), v.end());
        v.push_back(r);
    }
    if (doc["togli"].is<const char*>()) {
        const std::string b = doc["togli"].as<const char*>();
        auto& v = g_mondo.reti;
        v.erase(std::remove_if(v.begin(), v.end(), [&b](const ReteWifi& x) { return x.bssid == b; }), v.end());
    }
    return "{\"ok\":true,\"reti\":" + std::to_string(g_mondo.reti.size()) + "}";
}

// ---------------- la rete locale inventata (Rete: collegamento, dispositivi, porte, ping, DNS) ----------------

bool indirizzo_valido(const std::string& s) {
    uint32_t v = 0;
    return polpo::rete::parse_ipv4(s, v);
}

std::string rete_locale(const JsonDocument& doc) {
    Lan& l = g_mondo.lan;
    Lan nuova = l;
    if (doc["spegni"] | false) {
        nuova.presente = false;
        nuova.caduta = false;
    }
    if (doc["ssid"].is<const char*>()) {
        nuova.ssid = doc["ssid"].as<const char*>();
        nuova.presente = !nuova.ssid.empty();
        nuova.caduta = false;
    }
    if (doc["password"].is<const char*>()) nuova.password = doc["password"].as<const char*>();
    if (doc["bssid"].is<const char*>()) nuova.bssid = doc["bssid"].as<const char*>();
    nuova.canale = doc["canale"] | nuova.canale;
    nuova.rssi = std::max(-100, std::min(-10, doc["rssi"] | nuova.rssi));
    if (doc["ip"].is<const char*>()) nuova.ip = doc["ip"].as<const char*>();
    if (doc["maschera"].is<const char*>()) nuova.maschera = doc["maschera"].as<const char*>();
    if (doc["gateway"].is<const char*>()) nuova.gateway = doc["gateway"].as<const char*>();
    if (doc["caduta"].is<bool>()) nuova.caduta = doc["caduta"].as<bool>();
    if (doc["dns"].is<JsonArrayConst>()) {
        nuova.dns.clear();
        for (JsonVariantConst v : doc["dns"].as<JsonArrayConst>()) nuova.dns.push_back(v | "");
    }
    if (doc["nomi"].is<JsonObjectConst>()) {
        nuova.nomi.clear();
        for (JsonPairConst p : doc["nomi"].as<JsonObjectConst>()) {
            const std::string ind = p.value() | "";
            if (!indirizzo_valido(ind)) return "{\"ok\":false,\"errore\":\"nomi: ogni nome vuole un indirizzo IPv4\"}";
            nuova.nomi.push_back({p.key().c_str(), ind});
        }
    }
    if (doc["internet"].is<JsonObjectConst>()) {
        nuova.internet_ms = doc["internet"]["ping_ms"] | nuova.internet_ms;
        nuova.internet_perdi.clear();
        for (JsonVariantConst v : doc["internet"]["perdi"].as<JsonArrayConst>()) nuova.internet_perdi.push_back(v.as<int>());
    }
    if (doc["host"].is<JsonArrayConst>()) {
        nuova.host.clear();
        for (JsonVariantConst v : doc["host"].as<JsonArrayConst>()) {
            HostLan h;
            Mac m;
            h.ip = v["ip"] | "";
            h.mac = v["mac"] | "";
            if (!indirizzo_valido(h.ip) || !leggi_mac(h.mac, m)) return "{\"ok\":false,\"errore\":\"ogni dispositivo vuole ip e mac (AA:BB:CC:DD:EE:FF)\"}";
            h.nome = v["nome"] | "";
            h.fn = v["fn"] | "";
            for (JsonVariantConst x : v["servizi"].as<JsonArrayConst>()) h.servizi.push_back(x | "");
            h.server = v["server"] | "";
            h.st = v["st"] | "";
            for (JsonVariantConst x : v["porte"].as<JsonArrayConst>()) h.porte.push_back(x.as<int>());
            h.ping_ms = v["ping_ms"] | 4;
            for (JsonVariantConst x : v["perdi"].as<JsonArrayConst>()) h.perdi.push_back(x.as<int>());
            h.arp = v["arp"] | true;
            nuova.host.push_back(h);
        }
    }
    for (const std::string* ind : {&nuova.ip, &nuova.maschera, &nuova.gateway})
        if (!indirizzo_valido(*ind)) return "{\"ok\":false,\"errore\":\"ip, maschera e gateway vanno scritti come 192.168.1.23\"}";
    l = nuova;
    return "{\"ok\":true,\"lan\":" + json_testo(l.presente ? l.ssid : "") + ",\"ip\":" + json_testo(l.ip) + ",\"dispositivi\":" +
           std::to_string(l.host.size()) + (l.caduta ? ",\"caduta\":true}" : "}");
}

// La rete di casa di sempre (è anche tra le reti della scansione): router, stampante, Chromecast, NAS e un telefono.
Lan lan_di_casa() {
    Lan l;
    l.presente = true;
    l.ssid = "Casa-Bianchi";
    l.password = "tartaruga42";
    l.bssid = "A4:91:B1:2C:10:5E";
    l.canale = 6;
    l.rssi = -48;
    HostLan router;
    router.ip = "192.168.1.1";
    router.mac = "A4:91:B1:2C:10:5D";
    router.server = "Linux/4.14 UPnP/1.0 FRITZ!Box 7530";
    router.st = "urn:schemas-upnp-org:device:InternetGatewayDevice:1";
    router.porte = {53, 80, 443};
    router.ping_ms = 2;
    HostLan stampante;
    stampante.ip = "192.168.1.40";
    stampante.mac = "F4:39:09:6D:22:B8";
    stampante.nome = "Stampante ufficio";
    stampante.servizi = {"_ipp._tcp", "_printer._tcp"};
    stampante.porte = {80, 443, 515, 631, 9100};
    stampante.ping_ms = 6;
    HostLan tv;
    tv.ip = "192.168.1.51";
    tv.mac = "F4:F5:D8:3A:6E:12";
    tv.nome = "Chromecast-6f1e2d";
    tv.fn = "TV Soggiorno";
    tv.servizi = {"_googlecast._tcp"};
    tv.server = "Linux/3.8.13 UPnP/1.0 Cast/1.0";
    tv.st = "urn:dial-multiscreen-org:service:dial:1";
    tv.porte = {8443};
    tv.ping_ms = 9;
    HostLan nas;
    nas.ip = "192.168.1.60";
    nas.mac = "00:11:32:AB:CD:EF";
    nas.nome = "NAS di casa";
    nas.servizi = {"_smb._tcp", "_afpovertcp._tcp", "_http._tcp"};
    nas.porte = {22, 80, 139, 443, 445, 548};
    nas.ping_ms = 3;
    HostLan telefono;  // risponde solo all'ARP e al ping
    telefono.ip = "192.168.1.77";
    telefono.mac = "6A:14:9F:20:3B:11";
    telefono.ping_ms = 35;
    l.host = {router, stampante, tv, nas, telefono};
    l.nomi = {{"www.esempio.it", "93.184.216.34"}, {"posta.esempio.it", "93.184.216.40"}};
    return l;
}

const char* nome_modulo(Modulo m) {
    switch (m) {
        case Modulo::Rfid2: return "rfid2";
        case Modulo::Rf433: return "rf433";
        case Modulo::IrUnit: return "ir";
        default: return "nessuno";
    }
}

std::string stato_json() {
    char b[320];
    std::snprintf(b, sizeof b,
                  "{\"ok\":true,\"modulo\":\"%s\",\"sd\":%s,\"batteria\":%d,\"in_carica\":%s,\"pc\":%s,\"telefono\":%s,\"tag\":%s,\"tipo_tag\":\"%s\",\"luminosita\":%u}",
                  nome_modulo(g_mondo.modulo), g_mondo.sd_presente ? "true" : "false", g_mondo.batteria, g_mondo.in_carica ? "true" : "false",
                  g_mondo.pc_collegato ? "true" : "false", g_mondo.telefono_vicino ? "true" : "false", g_mondo.tag_vicino ? "true" : "false",
                  g_mondo.tag.tipo.c_str(), g_mondo.luminosita);
    return b;
}

}  // namespace

Mondo& mondo() { return g_mondo; }

Tag crea_tag(const std::string& tipo) {
    Tag t;
    t.tipo = tipo;
    if (tipo == "classic") {  // MIFARE Classic 1K: il Polpo la riconosce ma non la legge
        t.uid = {0xDE, 0xAD, 0xBE, 0xEF};
        t.sak = 0x08;
        t.atqa = 0x0004;
        t.ha_versione = false;
        return t;
    }
    t.uid = {0x04, 0x51, 0x3A, 0x7C, 0x22, 0x6B, 0x80};
    size_t pagine = 45;
    uint8_t cc2 = 0x12, v6 = 0x0F;
    if (tipo == "ntag215") {
        pagine = 135;
        cc2 = 0x3E;
        v6 = 0x11;
    } else if (tipo == "ultralight") {
        pagine = 16;
        cc2 = 0x06;
        t.ha_versione = false;  // l'Ultralight originale non risponde a GET_VERSION
    } else {
        t.tipo = "ntag213";
    }
    const uint8_t versione[8] = {0x00, 0x04, 0x04, 0x02, 0x01, 0x00, v6, 0x03};
    std::memcpy(t.versione, versione, 8);
    t.memoria.assign(pagine * 4, 0);
    uint8_t* m = t.memoria.data();
    m[0] = t.uid[0]; m[1] = t.uid[1]; m[2] = t.uid[2];
    m[3] = static_cast<uint8_t>(0x88 ^ m[0] ^ m[1] ^ m[2]);
    m[4] = t.uid[3]; m[5] = t.uid[4]; m[6] = t.uid[5]; m[7] = t.uid[6];
    m[8] = static_cast<uint8_t>(m[4] ^ m[5] ^ m[6] ^ m[7]);
    m[9] = 0x48;
    m[12] = 0xE1; m[13] = 0x10; m[14] = cc2; m[15] = 0x00;  // capability container: tag NDEF scrivibile
    m[16] = 0x03; m[17] = 0x00; m[18] = 0xFE;                // messaggio NDEF vuoto
    return t;
}

void mondo_inizia() {
    g_mondo = Mondo{};
    g_mondo.tag = crea_tag("ntag213");
    g_mondo.reti = {
        {"Casa-Bianchi", "A4:91:B1:2C:10:5E", -48, 6, 3},
        {"FRITZ!Box 7530 QK", "3C:A6:2F:90:11:02", -61, 1, 7},
        {"Vodafone-A7F3", "D8:0D:17:5B:A7:F3", -67, 11, 3},
        {"TP-Link_Ospiti", "50:C7:BF:31:9A:40", -72, 6, 0},
        {"Stampante-HP", "F4:39:09:6D:22:B8", -79, 1, 4},
        {"", "9C:53:22:0E:71:AC", -84, 11, 3},
    };
    g_mondo.vicini = {
        {"Cuffie di Marta", "6A:14:9F:20:3B:11", -52, true, 0x004C, true, 1},
        {"Mi Smart Band 7", "D1:7E:44:A0:19:C3", -66, true, 0x0157, true, 2},
        {"TV Soggiorno", "8C:79:F5:12:66:0A", -71, true, 0x0075, false, 0},
        {"", "42:9B:E0:55:D2:7F", -83, false, 0, false, 0},
    };
    g_mondo.lan = lan_di_casa();
    g_tx433 = Tx433{};
    osserva_uscite([](int pin, bool livello) {
        if (pin == kPinGroveGiallo) fronte_433(livello);
    });
    osserva_rmt([](int pin, const std::vector<Impulso>& impulsi, uint32_t portante) {
        if (pin == kPinIrTx) {
            vista_ir(impulsi, portante);
        } else if (pin == kPinGroveGiallo && g_mondo.modulo == Modulo::Rf433) {
            std::vector<int32_t> d;
            for (const Impulso& i : impulsi) {
                const int32_t v = i.alto ? static_cast<int32_t>(i.us) : -static_cast<int32_t>(i.us);
                if (d.empty() && v < 0) continue;
                if (!d.empty() && (d.back() > 0) == (v > 0)) d.back() += v;
                else d.push_back(v);
            }
            vista_433(d);
        }
    });
}

std::string comando(const std::string& json) {
    JsonDocument doc;
    if (deserializeJson(doc, json)) return "{\"ok\":false,\"errore\":\"comando non valido\"}";
    const std::string cmd = doc["cmd"] | "";
    if (cmd == "stato") return stato_json();
    if (cmd == "modulo") {
        const std::string v = doc["valore"] | "nessuno";
        g_mondo.modulo = v == "rfid2" ? Modulo::Rfid2 : v == "rf433" ? Modulo::Rf433 : v == "ir" ? Modulo::IrUnit : Modulo::Nessuno;
        pin_imposta(kPinGroveBianco, g_mondo.modulo == Modulo::IrUnit);  // la IR Unit a riposo tiene la linea alta
        return stato_json();
    }
    if (cmd == "sd") {
        g_mondo.sd_presente = doc["presente"] | true;
        return stato_json();
    }
    if (cmd == "batteria") {
        g_mondo.batteria = std::max(0, std::min(100, doc["livello"] | g_mondo.batteria));
        g_mondo.in_carica = doc["in_carica"] | g_mondo.in_carica;
        return stato_json();
    }
    if (cmd == "pc") {
        g_mondo.pc_collegato = doc["collegato"] | true;
        return stato_json();
    }
    if (cmd == "telefono") {
        g_mondo.telefono_vicino = doc["vicino"] | true;
        return stato_json();
    }
    if (cmd == "tag") {
        if (doc["tipo"].is<const char*>()) g_mondo.tag = crea_tag(doc["tipo"].as<const char*>());
        const std::string url = doc["url"] | "", testo = doc["testo"] | "";
        if ((!url.empty() || !testo.empty()) && g_mondo.tag.memoria.size() > 16) {
            const auto tlv = polpo::ndef_wrap_tlv(url.empty() ? polpo::ndef_text_message(testo) : polpo::ndef_uri_message(url));
            if (tlv.size() + 16 <= g_mondo.tag.memoria.size()) std::copy(tlv.begin(), tlv.end(), g_mondo.tag.memoria.begin() + 16);
        }
        g_mondo.tag_vicino = doc["vicino"] | g_mondo.tag_vicino;
        return stato_json();
    }
    if (cmd == "gpio") {
        const int pin = doc["pin"] | -1;
        if (pin != kPinGroveBianco && pin != kPinGroveGiallo) return "{\"ok\":false,\"errore\":\"sulla porta Grove ci sono solo i piedini 1 e 2\"}";
        pin_imposta(pin, doc["livello"] | false);
        return stato_json();
    }
    if (cmd == "aria") return aria(doc);
    if (cmd == "reti") return reti(doc);
    if (cmd == "lan") return rete_locale(doc);
    if (cmd == "radiocomando") return premi_433(doc["valore"] | 0u, doc["bit"] | 24, doc["protocollo"] | 1, doc["impulso"] | 0, doc["ripetizioni"] | 8);
    if (cmd == "telecomando") {
        std::vector<uint32_t> durate;
        if (doc["grezzo"].is<JsonArray>()) {
            for (JsonVariant v : doc["grezzo"].as<JsonArray>()) durate.push_back(v.as<uint32_t>());
        } else {
            polpo::IrSignal s;
            s.protocol = polpo::ir_protocol_from_name(doc["protocollo"] | "NEC");
            s.address = doc["indirizzo"] | 0u;
            s.command = doc["comando"] | 0u;
            polpo::IrTimings t;
            if (s.protocol == polpo::IrProtocol::Unknown || !polpo::ir_encode(s, t)) return "{\"ok\":false,\"errore\":\"protocollo infrarosso sconosciuto\"}";
            durate = t.durations;
        }
        if (durate.size() < 7) return "{\"ok\":false,\"errore\":\"segnale troppo corto\"}";
        return premi_ir(durate);
    }
    return "{\"ok\":false,\"errore\":\"comando sconosciuto\"}";
}

}  // namespace sim
