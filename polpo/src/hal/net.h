// Polpo — il Wi-Fi in stazione (collegato a una rete come un telefono) e gli strumenti di rete: informazioni,
// dispositivi (ARP, mDNS, SSDP), porte TCP comuni, ping e DNS.
//
// L'unico punto del firmware che usa lwIP, i socket e il Wi-Fi in stazione. Le regole su che cosa si può guardare
// (solo la tua rete, solo indirizzi privati, solo il /24 del Polpo) stanno in polpo/rete/indirizzi.h e le applica
// apps/rete_runner: qui si fa solo ciò che viene chiesto. Le password arrivano qui solo per collegarsi: non vengono
// mai scritte da nessuna parte (il Wi-Fi è in modalità «non persistente»: la radio non le salva nella sua memoria).
//
// Nel simulatore questo file è sostituito per intero da sim/hal/net.cpp, con una rete inventata dal mondo simulato.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "polpo/rete/scoperta.h"

namespace net {

enum class State : uint8_t { Off, Connecting, Connected, Failed };

struct Info {
    bool connected = false;
    std::string ssid, bssid;
    uint8_t channel = 0;
    int rssi = 0;
    uint32_t ip = 0, mask = 0, gateway = 0;
    std::vector<uint32_t> dns;
    std::string mac;  // del Polpo
};

constexpr uint32_t kConnectTimeoutMs = 15000;

void begin();  // in setup(), prima di ogni altro uso del Wi-Fi
// Comincia a collegarsi (non blocca): poi state() dice com'è andata. Password vuota = rete aperta.
bool connect(const std::string& ssid, const std::string& password);
void disconnect();  // stacca e spegne la radio
void poll(uint32_t now_ms);
State state();
bool active();  // in collegamento o collegato: la radio Wi-Fi è in stazione
const std::string& failure();  // perché non si è collegato, o perché la rete è caduta
Info info();
int rssi();  // della rete collegata (0 se non collegato)

// Le scansioni delle altre app (Wi-Fi, Cercatore, prova, Polpo Link): accendono la radio senza staccare la rete
// collegata, e la spengono dopo solo se non si è collegati.
void scan_radio_on();
void scan_radio_off();

// ---- lavori lunghi: uno alla volta (false = ce n'è già uno) ----

// I dispositivi: ARP a `targets` (già controllati), poi mDNS e SSDP. Avanza da solo; discover_poll() = true alla fine.
bool discover_start(uint32_t self, uint32_t mask, uint32_t gateway, const std::vector<uint32_t>& targets);
bool discover_poll(polpo::rete::DeviceList& out, uint8_t& percent);
void discover_stop();

// Un collegamento TCP a una porta: nessun dato inviato, si chiude appena si sa la risposta.
bool port_begin(uint32_t ip, uint16_t port);
int port_poll();  // 0 = ancora nessuna risposta, 1 = aperta, -1 = chiusa o irraggiungibile
void port_end();

// Ping ICMP: `count` richieste (1-10), una al secondo, 1 s di attesa ciascuna.
bool ping_start(uint32_t ip, uint8_t count);
bool ping_poll(std::vector<int32_t>& ms);  // ms: le richieste finite finora (-1 = nessuna risposta); true alla fine
void ping_stop();

// Nome -> indirizzi IPv4 (con i server DNS della rete collegata).
bool dns_start(const std::string& name);
bool dns_poll(std::vector<uint32_t>& addresses);  // true alla fine; vuoto = nome non trovato
void dns_stop();

}  // namespace net
