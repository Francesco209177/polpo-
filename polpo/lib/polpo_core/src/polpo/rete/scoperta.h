// Polpo — Rete: i dispositivi della TUA rete e i loro nomi.
//
// Come si trovano (src/hal/net.cpp): una richiesta ARP a ogni indirizzo del /24 permesso (polpo/rete/indirizzi.h),
// poi una domanda mDNS per i servizi comuni (stampanti, Chromecast, AirPlay, condivisioni...) e una ricerca SSDP.
// Qui c'è la parte pura: la domanda mDNS da inviare, la lettura delle risposte mDNS (record PTR, SRV, A e il nome
// «fn=» dei TXT) e SSDP (solo le intestazioni SERVER, ST e USN: nessuna pagina viene scaricata), e l'elenco dei
// dispositivi che mette insieme le tre fonti. Le letture accettano qualsiasi sequenza di byte senza uscire dai limiti.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace polpo {
namespace rete {

// ---------------- mDNS (RFC 6762) ----------------

constexpr uint16_t kMdnsPort = 5353;
constexpr uint32_t kMdnsGroup = 0xE00000FBu;  // 224.0.0.251

struct MdnsService {
    const char* type;   // "_ipp._tcp" (+ ".local")
    const char* label;  // ciò che si mostra: "stampante", "chromecast"...
};
const std::vector<MdnsService>& mdns_services();

// Una domanda (PTR, classe IN) per ogni servizio comune, in un solo pacchetto. Va inviata da una porta che non è la
// 5353: così i dispositivi rispondono direttamente al Polpo (risposta «unicast», RFC 6762 §6.7).
std::vector<uint8_t> mdns_query(uint16_t id);

// Un nome DNS come elenco di etichette: «Stampante HP», «_ipp», «_tcp», «local».
using DnsName = std::vector<std::string>;
bool dns_name_equal(const DnsName& a, const DnsName& b);  // senza distinzione tra maiuscole e minuscole (ASCII)

struct MdnsRecords {
    struct Ptr {
        DnsName service, instance;
    };
    struct Srv {
        DnsName instance, target;
        uint16_t port = 0;
    };
    struct A {
        DnsName host;
        uint32_t ip = 0;
    };
    struct Txt {
        DnsName instance;
        std::string friendly;  // il valore di "fn=" (nome dato dall'utente, es. Chromecast), se c'è
    };
    std::vector<Ptr> ptr;
    std::vector<Srv> srv;
    std::vector<A> a;
    std::vector<Txt> txt;
};

// Legge una risposta mDNS (o DNS). false se non è una risposta ben formata; i record che non interessano si saltano.
// Al massimo 64 record per pacchetto; i nomi compressi sono seguiti con un limite (niente giri infiniti).
bool mdns_parse(const uint8_t* data, size_t len, MdnsRecords& out);

// ---------------- SSDP (UPnP) ----------------

constexpr uint16_t kSsdpPort = 1900;
constexpr uint32_t kSsdpGroup = 0xEFFFFFFAu;  // 239.255.255.250

std::string ssdp_query();  // M-SEARCH per tutti i dispositivi (ST: ssdp:all, MX: 1)

struct SsdpReply {
    std::string server;  // es. "Linux/4.9 UPnP/1.0 Sonos/63.2"
    std::string st;      // il tipo cercato o trovato
    std::string usn;     // identificativo del dispositivo
};
// Legge la risposta a un M-SEARCH ("HTTP/1.1 200 OK" e intestazioni). Solo testo stampabile, al massimo 96 byte per
// intestazione. false se non è una risposta SSDP.
bool ssdp_parse(const char* data, size_t len, SsdpReply& out);

// ---------------- l'elenco dei dispositivi ----------------

constexpr size_t kMaxDevices = 64;

struct Device {
    uint32_t ip = 0;
    std::string mac;  // "AA:BB:CC:DD:EE:FF" dall'ARP ("" se il dispositivo ha risposto solo a mDNS o SSDP)
    std::string name;
    std::vector<std::string> services;  // "stampante", "chromecast", "upnp", "router"... (al massimo 8)
    uint8_t name_rank = 0;              // da dove viene il nome: si tiene quello più affidabile (uso interno)
};

// Mette insieme le risposte: solo gli indirizzi permessi (il /24 del Polpo, vedi is_scan_target), al massimo 64
// dispositivi, in ordine di indirizzo. Il nome viene da mDNS (nome dato dall'utente, poi istanza, poi host) e, se
// manca, dall'intestazione SERVER dell'SSDP.
class DeviceList {
public:
    DeviceList(uint32_t self = 0, uint32_t mask = 0) : self_(self), mask_(mask) {}
    void add_arp(uint32_t ip, const uint8_t mac[6]);
    void add_mdns(const MdnsRecords& records, uint32_t source_ip);
    void add_ssdp(const SsdpReply& reply, uint32_t source_ip);
    void mark_gateway(uint32_t gateway);  // il router: servizio "router" e, se non ha nome, «router»
    const std::vector<Device>& devices() const { return devices_; }
    size_t size() const { return devices_.size(); }
    void clear() { devices_.clear(); }

private:
    Device* at(uint32_t ip);  // trova o aggiunge (nullptr se non permesso o elenco pieno)
    uint32_t self_, mask_;
    std::vector<Device> devices_;
};

}  // namespace rete
}  // namespace polpo
