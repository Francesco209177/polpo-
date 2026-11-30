// Polpo — simulatore: Bluetooth Low Energy SIMULATO (stessa interfaccia di src/hal/ble.h).
// È l'unico modulo hardware del firmware sostituito per intero: la pila Bluetooth vera (NimBLE) non esiste qui.
// I dispositivi "vicini" sono inventati dal mondo simulato; nessun dispositivo vero viene cercato o contattato.
// Per Polpo Link via Bluetooth c'è un telefono finto (hal/ble_finto.h) che si collega, si abbina e scrive righe.
// Le regole su chi si può abbinare e su chi va scollegato NON stanno qui: sono quelle vere di src/link/porta.cpp.
#include "hal/ble.h"

#include <Arduino.h>
#include <Preferences.h>

#include <algorithm>
#include <cstdio>
#include <deque>

#include "hal/ble_finto.h"
#include "mondo.h"
#include "nucleo.h"

namespace ble {
namespace {
uint64_t scansione_inizio = 0, scansione_fine = 0;
bool telecomando = false;
uint64_t collegato_da = 0;

// ---------------- Polpo Link via Bluetooth ----------------

// Il nome viene da un indirizzo inventato, …:7E:57.
const char* const kNome = "Polpo-7E57";
const char* const kServizio = "506f6c70-6f4c-696e-6b00-000000000001";
constexpr uint16_t kMtuTelefono = 247;  // il telefono finto accetta i 247 byte chiesti dal Polpo
constexpr size_t kRx = 4096;            // come la memoria di ricezione del firmware vero

struct Link {
    bool acceso = false;
    bool collegato = false;
    bool cifrato = false;
    bool iscritto = false;
    bool rifiutato = false;
    bool in_abbinamento = false;  // il Polpo ha mostrato un codice e aspetta che il telefono lo scriva
    bool permesso = false;        // finestra di abbinamento aperta (lo decide il firmware)
    uint16_t mtu = 23;
    uint32_t collegamento = 0, codici = 0, riusciti = 0, falliti = 0, persi = 0;
    uint32_t codice = 0;
    uint32_t seme = 20260601;  // codici sempre uguali da una prova all'altra
    std::deque<uint8_t> rx;    // dal telefono al firmware
    std::string tx;            // notifiche arrivate al telefono
    uint32_t scritture = 0, notifiche = 0, pezzo_max = 0;
    uint64_t lotto_us = 0;
    int crediti = 0;
};
Link& link() {
    static Link l;
    return l;
}

// Il legame del telefono finto sta nella memoria delle impostazioni (come quella NVS della pila vera): sopravvive
// allo spegnimento e si salva con lo stato del simulatore.
bool legame() {
    Preferences p;
    p.begin("polpo_ble", true);
    const bool v = p.getBool("legame", false);
    p.end();
    return v;
}
void salva_legame(bool v) {
    Preferences p;
    p.begin("polpo_ble", false);
    p.putBool("legame", v);
    p.end();
}

uint32_t prossimo_codice() {
    Link& l = link();
    l.seme = l.seme * 1103515245u + 12345u;
    return (l.seme >> 8) % 1000000;
}

void chiudi_collegamento() {
    Link& l = link();
    if (l.in_abbinamento) ++l.falliti;
    l.collegato = l.cifrato = l.iscritto = l.rifiutato = l.in_abbinamento = false;
    l.mtu = 23;
    l.rx.clear();
}

std::string vero(bool b) { return b ? "true" : "false"; }

}  // namespace

bool scan_start(uint32_t duration_ms) {
    scansione_inizio = sim::ora_us();
    scansione_fine = scansione_inizio + static_cast<uint64_t>(duration_ms) * 1000;
    return true;
}

bool scanning() { return sim::ora_us() < scansione_fine; }

std::vector<Device> scan_results() {
    std::vector<Device> out;
    if (scansione_fine == 0) return out;
    // I dispositivi compaiono uno alla volta mentre la scansione procede, i più vicini per primi.
    const auto& vicini = sim::mondo().vicini;
    const uint64_t ora = std::min(sim::ora_us(), scansione_fine);
    const uint64_t durata = std::max<uint64_t>(1, scansione_fine - scansione_inizio);
    const size_t visibili = std::min(vicini.size(), static_cast<size_t>(1 + (ora - scansione_inizio) * vicini.size() / durata));
    for (size_t i = 0; i < visibili; ++i) {
        Device d;
        d.name = vicini[i].nome;
        d.addr = vicini[i].indirizzo;
        d.rssi = vicini[i].rssi;
        d.has_mfr = vicini[i].ha_produttore;
        d.mfr_id = vicini[i].produttore;
        d.connectable = vicini[i].collegabile;
        d.services = vicini[i].servizi;
        out.push_back(d);
    }
    std::sort(out.begin(), out.end(), [](const Device& a, const Device& b) { return a.rssi > b.rssi; });
    return out;
}

bool remote_begin(const char* name) {
    if (link().acceso) return false;  // come sul dispositivo: non insieme al Link via Bluetooth
    if (telecomando) return true;
    telecomando = true;
    collegato_da = sim::ora_us() + 2500000;  // il telefono finto impiega un paio di secondi ad abbinarsi
    sim::evento("{\"tipo\":\"ble.annuncio\",\"nome\":" + sim::json_testo(name ? name : "") + ",\"nota\":\"SIMULATO: nessun segnale Bluetooth emesso\"}");
    return true;
}

bool remote_connected() { return telecomando && sim::mondo().telefono_vicino && sim::ora_us() >= collegato_da; }

void remote_press(uint16_t usage) {
    if (!remote_connected()) return;
    sim::evento("{\"tipo\":\"ble.tasto\",\"uso\":" + std::to_string(usage) + "}");
    delay(30);
}

void end() {
    telecomando = false;
    scansione_fine = 0;
}

// ---------------- Polpo Link via Bluetooth: il lato del Polpo ----------------

bool link_begin() {
    Link& l = link();
    if (l.acceso) return true;
    telecomando = false;
    l.acceso = true;
    sim::evento("{\"tipo\":\"ble.annuncio\",\"nome\":" + sim::json_testo(kNome) + ",\"servizio\":\"" + kServizio +
                "\",\"nota\":\"SIMULATO: nessun segnale Bluetooth emesso\"}");
    return true;
}

void link_end() {
    Link& l = link();
    if (!l.acceso) return;
    chiudi_collegamento();
    l.acceso = false;
    sim::evento("{\"tipo\":\"ble.spento\"}");
}

bool link_active() { return link().acceso; }

std::string link_name() { return kNome; }

LinkState link_state() {
    const Link& l = link();
    LinkState s;
    s.on = l.acceso;
    s.connected = l.collegato;
    s.secure = l.cifrato;
    s.subscribed = l.iscritto;
    s.refused = l.rifiutato;
    s.mtu = l.mtu;
    s.connection = l.collegamento;
    s.passkey = l.codice;
    s.passkeys = l.codici;
    s.paired = l.riusciti;
    s.failed = l.falliti;
    s.rx_lost = l.persi;
    return s;
}

void link_allow_pairing(bool allow) { link().permesso = allow; }

size_t link_read(uint8_t* out, size_t max) {
    Link& l = link();
    size_t n = 0;
    while (n < max && !l.rx.empty()) {
        out[n++] = l.rx.front();
        l.rx.pop_front();
    }
    return n;
}

bool link_notify(const uint8_t* data, size_t n) {
    Link& l = link();
    if (!l.collegato || !l.cifrato || !l.iscritto) return false;
    if (n + 3 > l.mtu) {  // non deve succedere: il firmware spezza le righe
        sim::evento("{\"tipo\":\"ble.errore\",\"testo\":\"notifica più lunga di MTU - 3\"}");
        return false;
    }
    // Come la pila vera, ne accetta solo qualcuna per evento di collegamento (7,5 ms): le altre si riprovano.
    const uint64_t ora = sim::ora_us();
    if (ora - l.lotto_us >= 7500) {
        l.lotto_us = ora;
        l.crediti = 4;
    }
    if (l.crediti <= 0) return false;
    --l.crediti;
    l.tx.append(reinterpret_cast<const char*>(data), n);
    ++l.notifiche;
    l.pezzo_max = std::max<uint32_t>(l.pezzo_max, static_cast<uint32_t>(n));
    return true;
}

void link_disconnect() {
    Link& l = link();
    if (!l.collegato) return;
    chiudi_collegamento();
    sim::evento("{\"tipo\":\"ble.scollegato\",\"da\":\"polpo\"}");
}

int bonds() { return legame() ? 1 : 0; }

bool forget_bonds() {
    salva_legame(false);
    return true;
}

}  // namespace ble

// ---------------- il telefono finto ----------------

namespace sim {

std::string ble_collega(bool abbinato) {
    ble::Link& l = ble::link();
    if (!l.acceso) return "{\"ok\":false,\"errore\":\"nessun Polpo nei dintorni: il Link via Bluetooth è spento\"}";
    if (l.collegato) return "{\"ok\":false,\"errore\":\"il telefono finto è già collegato\"}";
    ble::chiudi_collegamento();
    l.collegato = true;
    ++l.collegamento;
    l.mtu = ble::kMtuTelefono;
    if (abbinato && ble::legame()) {
        // Il legame c'è da entrambe le parti: il collegamento si cifra subito e il telefono si iscrive a TX.
        l.cifrato = l.iscritto = true;
        return "{\"ok\":true,\"cifrato\":true}";
    }
    // Niente legame (o il Polpo l'ha dimenticato): il Polpo chiede sicurezza, il telefono chiede di abbinarsi e il
    // Polpo deve mostrare un codice. Fuori dalla finestra non lo mostra e il firmware scollega il telefono.
    const uint32_t codice = ble::prossimo_codice();
    if (l.permesso) {
        l.codice = codice;
        ++l.codici;
        l.in_abbinamento = true;
        char sei[12];
        std::snprintf(sei, sizeof sei, "%06u", static_cast<unsigned>(codice));
        evento(std::string("{\"tipo\":\"ble.codice\",\"codice\":\"") + sei +
               "\",\"nota\":\"SIMULATO: il codice che il Polpo mostra sullo schermo\"}");
    } else {
        l.rifiutato = true;
    }
    return "{\"ok\":true,\"cifrato\":false,\"codice_chiesto\":" + ble::vero(l.in_abbinamento) + "}";
}

std::string ble_abbina(uint32_t codice) {
    ble::Link& l = ble::link();
    if (!l.collegato) return "{\"ok\":false,\"errore\":\"il telefono finto non è collegato\"}";
    if (!l.in_abbinamento) return "{\"ok\":false,\"errore\":\"il Polpo non ha chiesto un codice\"}";
    l.in_abbinamento = false;
    if (codice != l.codice) {
        // Abbinamento fallito: il telefono finto rinuncia e si scollega, come fanno molti telefoni veri.
        ++l.falliti;
        ble::chiudi_collegamento();
        return "{\"ok\":false,\"errore\":\"codice sbagliato: abbinamento non riuscito\"}";
    }
    ++l.riusciti;
    l.cifrato = l.iscritto = true;
    ble::salva_legame(true);
    return "{\"ok\":true,\"abbinato\":true}";
}

std::string ble_scollega() {
    if (!ble::link().collegato) return "{\"ok\":false,\"errore\":\"il telefono finto non è collegato\"}";
    ble::chiudi_collegamento();
    return "{\"ok\":true}";
}

int ble_scrivi(const uint8_t* dati, size_t n) {
    ble::Link& l = ble::link();
    if (!l.collegato || !l.cifrato) return -1;  // la pila vera risponde «autenticazione insufficiente»
    const size_t pezzo = l.mtu - 3;
    int pezzi = 0;
    for (size_t i = 0; i < n; i += pezzo, ++pezzi) {  // una scrittura con risposta per pezzo
        for (size_t k = i; k < std::min(n, i + pezzo); ++k) {
            if (l.rx.size() >= ble::kRx) {
                ++l.persi;
            } else {
                l.rx.push_back(dati[k]);
            }
        }
        ++l.scritture;
    }
    return pezzi;
}

size_t ble_leggi(uint8_t* dati, size_t max) {
    ble::Link& l = ble::link();
    const size_t n = std::min(max, l.tx.size());
    std::copy(l.tx.begin(), l.tx.begin() + static_cast<std::ptrdiff_t>(n), dati);
    l.tx.erase(0, n);
    return n;
}

std::string ble_stato() {
    ble::Link& l = ble::link();
    std::string j = "{\"acceso\":" + ble::vero(l.acceso) + ",\"nome\":\"" + ble::kNome + "\",\"collegato\":" + ble::vero(l.collegato) +
                    ",\"cifrato\":" + ble::vero(l.cifrato) + ",\"legame\":" + ble::vero(ble::legame()) +
                    ",\"mtu\":" + std::to_string(l.mtu) + ",\"scritture\":" + std::to_string(l.scritture) +
                    ",\"notifiche\":" + std::to_string(l.notifiche) + ",\"pezzo_max\":" + std::to_string(l.pezzo_max) + "}";
    l.scritture = l.notifiche = l.pezzo_max = 0;
    return j;
}

}  // namespace sim
