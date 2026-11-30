// Polpo — simulatore: il Wi-Fi in stazione e gli strumenti di rete (al posto di src/hal/net.cpp), sopra la rete locale
// INVENTATA del mondo simulato (comando "lan" di sim/mondo.cpp). Nessun pacchetto vero esce dal computer.
//
// Le risposte mDNS e SSDP sono costruite byte per byte come quelle vere e lette dalle stesse funzioni del firmware
// (polpo/rete/scoperta.h); i tempi (ARP a gruppi di 8, 1,5 s di ascolto per mDNS e SSDP, ping una volta al secondo,
// 300 ms per porta) seguono quelli del dispositivo, nell'orologio virtuale. Ogni collegamento a una porta, ogni
// ricerca e ogni tentativo di collegamento diventano un evento per chi ospita: così le prove vedono che cosa farebbe
// il Polpo vero. La password non compare mai negli eventi.
#include "hal/net.h"

#include <Arduino.h>
#include <WiFi.h>

#include <algorithm>
#include <cctype>
#include <cstdio>

#include "mondo.h"
#include "nucleo.h"
#include "polpo/rete/indirizzi.h"
#include "polpo/rete/strumenti.h"

namespace net {
namespace {

using sim::HostLan;

constexpr const char* kMac = "34:85:18:50:4F:4C";  // il Polpo finto (prefisso Espressif)

State g_state = State::Off;
std::string g_failure, g_ssid;
uint32_t g_due = 0;        // quando arriva l'esito del collegamento
uint8_t g_reason = 0;      // 0 = collegato
bool g_wrong_password = false;

uint32_t ip_of(const std::string& s) {
    uint32_t v = 0;
    return polpo::rete::parse_ipv4(s, v) ? v : 0;
}

const sim::Lan& lan() { return sim::mondo().lan; }

const HostLan* host_at(uint32_t ip) {
    for (const auto& h : lan().host)
        if (ip_of(h.ip) == ip) return &h;
    return nullptr;
}

bool on_lan(uint32_t ip) {
    const uint32_t mask = ip_of(lan().maschera), self = ip_of(lan().ip);
    return mask && (ip & mask) == (self & mask);
}

void evento(const std::string& json) { sim::evento(json); }

// ---------------- risposte inventate, costruite come quelle vere ----------------

void put16(std::vector<uint8_t>& b, uint16_t v) {
    b.push_back(static_cast<uint8_t>(v >> 8));
    b.push_back(static_cast<uint8_t>(v));
}

void put_name(std::vector<uint8_t>& b, const std::vector<std::string>& labels) {
    for (const auto& l : labels) {
        b.push_back(static_cast<uint8_t>(std::min<size_t>(l.size(), 63)));
        b.insert(b.end(), l.begin(), l.begin() + static_cast<long>(std::min<size_t>(l.size(), 63)));
    }
    b.push_back(0);
}

std::vector<std::string> labels(const std::string& first, const std::string& dotted) {
    std::vector<std::string> out;
    if (!first.empty()) out.push_back(first);
    size_t start = 0;
    while (start < dotted.size()) {
        size_t end = dotted.find('.', start);
        if (end == std::string::npos) end = dotted.size();
        out.push_back(dotted.substr(start, end - start));
        start = end + 1;
    }
    return out;
}

void record(std::vector<uint8_t>& b, const std::vector<std::string>& name, uint16_t type, const std::vector<uint8_t>& rd) {
    put_name(b, name);
    put16(b, type);
    put16(b, 0x8001);  // IN, «cache flush»
    put16(b, 0);
    put16(b, 120);     // TTL
    put16(b, static_cast<uint16_t>(rd.size()));
    b.insert(b.end(), rd.begin(), rd.end());
}

std::string host_label(const std::string& nome) {
    std::string h;
    for (char c : nome) {
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) h += c;
        else if (c >= 'A' && c <= 'Z') h += static_cast<char>(c - 'A' + 'a');
        else if (!h.empty() && h.back() != '-') h += '-';
    }
    while (!h.empty() && h.back() == '-') h.pop_back();
    return h.empty() ? "dispositivo" : h;
}

// La risposta mDNS di un dispositivo: PTR per ogni servizio, SRV, TXT (con fn=) e l'indirizzo.
std::vector<uint8_t> mdns_reply(const HostLan& h) {
    std::vector<uint8_t> b;
    const auto host = labels(host_label(h.nome), "local");
    const uint16_t n = static_cast<uint16_t>(h.servizi.size());
    put16(b, 0);
    put16(b, 0x8400);
    put16(b, 0);
    put16(b, n);
    put16(b, 0);
    put16(b, static_cast<uint16_t>(n * (h.fn.empty() ? 1 : 2) + 1));
    for (const auto& s : h.servizi) {
        std::vector<uint8_t> rd;
        put_name(rd, labels(h.nome, s + ".local"));
        record(b, labels("", s + ".local"), 12, rd);
    }
    for (const auto& s : h.servizi) {
        std::vector<uint8_t> rd;
        put16(rd, 0);
        put16(rd, 0);
        put16(rd, h.porte.empty() ? 0 : static_cast<uint16_t>(h.porte.front()));
        put_name(rd, host);
        record(b, labels(h.nome, s + ".local"), 33, rd);
        if (!h.fn.empty()) {
            const std::string fn = "fn=" + h.fn.substr(0, 60);
            std::vector<uint8_t> txt = {static_cast<uint8_t>(fn.size())};
            txt.insert(txt.end(), fn.begin(), fn.end());
            record(b, labels(h.nome, s + ".local"), 16, txt);
        }
    }
    const uint32_t ip = ip_of(h.ip);
    record(b, host, 1, {static_cast<uint8_t>(ip >> 24), static_cast<uint8_t>(ip >> 16), static_cast<uint8_t>(ip >> 8), static_cast<uint8_t>(ip)});
    return b;
}

std::string ssdp_reply(const HostLan& h) {
    return "HTTP/1.1 200 OK\r\nCACHE-CONTROL: max-age=1800\r\nEXT:\r\nLOCATION: http://" + h.ip +
           ":49000/desc.xml\r\nSERVER: " + h.server + "\r\nST: " + (h.st.empty() ? "upnp:rootdevice" : h.st) +
           "\r\nUSN: uuid:" + h.mac + "::upnp:rootdevice\r\n\r\n";
}

// ---------------- lavori ----------------

enum class Work : uint8_t { None, Discover, Dns };
Work g_work = Work::None;
uint32_t g_work_start = 0, g_work_end = 0;
polpo::rete::DeviceList g_devices;
uint32_t g_gateway = 0;
std::vector<uint32_t> g_targets;
std::vector<uint32_t> g_found;

bool g_port_on = false;
uint32_t g_port_due = 0;
int g_port_result = 0;

struct Reply {
    uint32_t due;
    int32_t ms;
};
std::vector<Reply> g_ping;  // vuoto = nessun ping

void build_devices() {
    for (const auto& h : lan().host) {
        const uint32_t ip = ip_of(h.ip);
        uint8_t mac[6] = {};
        unsigned v[6];
        if (h.arp && std::find(g_targets.begin(), g_targets.end(), ip) != g_targets.end() &&
            std::sscanf(h.mac.c_str(), "%2x:%2x:%2x:%2x:%2x:%2x", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5]) == 6) {
            for (int k = 0; k < 6; ++k) mac[k] = static_cast<uint8_t>(v[k]);
            g_devices.add_arp(ip, mac);
        }
    }
    for (const auto& h : lan().host) {  // mDNS: la domanda arriva a tutti, la risposta passa dal lettore vero
        if (h.nome.empty() || h.servizi.empty()) continue;
        const std::vector<uint8_t> r = mdns_reply(h);
        polpo::rete::MdnsRecords rec;
        if (polpo::rete::mdns_parse(r.data(), r.size(), rec)) g_devices.add_mdns(rec, ip_of(h.ip));
    }
    for (const auto& h : lan().host) {
        if (h.server.empty()) continue;
        const std::string r = ssdp_reply(h);
        polpo::rete::SsdpReply rep;
        if (polpo::rete::ssdp_parse(r.data(), r.size(), rep)) g_devices.add_ssdp(rep, ip_of(h.ip));
    }
    g_devices.mark_gateway(g_gateway);
}

void stop_everything() {
    g_work = Work::None;
    g_port_on = false;
    g_ping.clear();
}

void fail(const std::string& why) {
    stop_everything();
    g_state = State::Failed;
    g_failure = why;
    WiFi.mode(WIFI_OFF);
}

}  // namespace

void begin() {}

bool connect(const std::string& ssid, const std::string& password) {
    disconnect();
    WiFi.mode(WIFI_STA);
    g_ssid = ssid;
    g_failure.clear();
    const sim::Lan& l = lan();
    if (!l.presente || l.caduta || l.ssid != ssid) {
        g_reason = 201;  // non c'è: dopo la ricerca su tutti i canali
        g_due = millis() + 3000;
    } else if (l.password != password) {
        g_reason = 15;  // la stretta di mano a quattro tempi non va: password sbagliata
        g_due = millis() + 2500;
    } else {
        g_reason = 0;
        g_due = millis() + 1200;
    }
    g_state = State::Connecting;
    return true;
}

void disconnect() {
    stop_everything();
    if (g_state == State::Connecting || g_state == State::Connected) WiFi.mode(WIFI_OFF);
    g_state = State::Off;
    g_failure.clear();
}

void poll(uint32_t now) {
    if (g_state == State::Connecting && static_cast<int32_t>(now - g_due) >= 0) {
        if (g_reason == 0) {
            g_state = State::Connected;
            evento("{\"tipo\":\"rete.collegamento\",\"ssid\":" + sim::json_testo(g_ssid) + ",\"esito\":\"collegato\",\"ip\":" + sim::json_testo(lan().ip) + "}");
        } else {
            fail(polpo::rete::disconnect_reason(g_reason));
            evento("{\"tipo\":\"rete.collegamento\",\"ssid\":" + sim::json_testo(g_ssid) + ",\"esito\":" + sim::json_testo(g_failure) + "}");
        }
    } else if (g_state == State::Connected && (lan().caduta || !lan().presente || lan().ssid != g_ssid)) {
        fail(std::string("rete persa: ") + polpo::rete::disconnect_reason(200));
        evento("{\"tipo\":\"rete.collegamento\",\"ssid\":" + sim::json_testo(g_ssid) + ",\"esito\":" + sim::json_testo(g_failure) + "}");
    }
}

State state() { return g_state; }
bool active() { return g_state == State::Connecting || g_state == State::Connected; }
const std::string& failure() { return g_failure; }

Info info() {
    Info i;
    i.mac = kMac;
    if (g_state != State::Connected) return i;
    const sim::Lan& l = lan();
    i.connected = true;
    i.ssid = l.ssid;
    i.bssid = l.bssid;
    i.channel = static_cast<uint8_t>(l.canale);
    i.rssi = l.rssi;
    i.ip = ip_of(l.ip);
    i.mask = ip_of(l.maschera);
    i.gateway = ip_of(l.gateway);
    for (const auto& d : l.dns)
        if (ip_of(d)) i.dns.push_back(ip_of(d));
    return i;
}

int rssi() { return g_state == State::Connected ? lan().rssi : 0; }

void scan_radio_on() {
    if (!active()) WiFi.mode(WIFI_STA);
}

void scan_radio_off() {
    if (!active()) WiFi.mode(WIFI_OFF);
}

// ---------------- scoperta ----------------

bool discover_start(uint32_t self, uint32_t mask, uint32_t gateway, const std::vector<uint32_t>& targets) {
    if (g_work != Work::None || g_state != State::Connected) return false;
    g_work = Work::Discover;
    g_devices = polpo::rete::DeviceList(self, mask);
    g_gateway = gateway;
    g_targets = targets;
    g_work_start = millis();
    const uint32_t arp_ms = static_cast<uint32_t>((targets.size() + 7) / 8) * 150;  // a gruppi di 8, come sul Cardputer
    g_work_end = g_work_start + arp_ms + 1500 + 1500;
    evento("{\"tipo\":\"rete.scoperta\",\"arp\":" + std::to_string(targets.size()) + ",\"primo\":" +
           sim::json_testo(targets.empty() ? "" : polpo::rete::format_ipv4(targets.front())) + ",\"ultimo\":" +
           sim::json_testo(targets.empty() ? "" : polpo::rete::format_ipv4(targets.back())) + ",\"mdns\":" +
           std::to_string(polpo::rete::mdns_services().size()) + ",\"ssdp\":1}");
    return true;
}

bool discover_poll(polpo::rete::DeviceList& out, uint8_t& percent) {
    if (g_work != Work::Discover) {
        percent = 100;
        return false;
    }
    const uint32_t now = millis(), total = g_work_end - g_work_start;
    percent = static_cast<uint8_t>(std::min<uint32_t>(99, (now - g_work_start) * 100 / (total ? total : 1)));
    if (static_cast<int32_t>(now - g_work_end) < 0) return false;
    build_devices();
    out = g_devices;
    percent = 100;
    g_work = Work::None;
    return true;
}

void discover_stop() {
    if (g_work == Work::Discover) g_work = Work::None;
}

// ---------------- DNS ----------------

bool dns_start(const std::string& name) {
    if (g_work != Work::None || g_state != State::Connected) return false;
    g_work = Work::Dns;
    g_found.clear();
    for (const auto& n : lan().nomi) {
        std::string a = n.first, b = name;
        for (auto& c : a) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        for (auto& c : b) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (!b.empty() && b.back() == '.') b.pop_back();
        if (a == b && ip_of(n.second)) g_found.push_back(ip_of(n.second));
    }
    g_work_end = millis() + 40;
    evento("{\"tipo\":\"rete.dns\",\"nome\":" + sim::json_testo(name) + "}");
    return true;
}

bool dns_poll(std::vector<uint32_t>& addresses) {
    if (g_work != Work::Dns || static_cast<int32_t>(millis() - g_work_end) < 0) return false;
    addresses = g_found;
    g_work = Work::None;
    return true;
}

void dns_stop() {
    if (g_work == Work::Dns) g_work = Work::None;
}

// ---------------- porte ----------------

bool port_begin(uint32_t ip, uint16_t port) {
    port_end();
    if (g_state != State::Connected) return false;
    g_port_on = true;
    char b[120];
    std::snprintf(b, sizeof b, "{\"tipo\":\"rete.porta\",\"ip\":\"%s\",\"porta\":%u,\"ms\":%u}", polpo::rete::format_ipv4(ip).c_str(),
                  port, static_cast<unsigned>(millis()));
    evento(b);
    const HostLan* h = host_at(ip);
    if (!h) {  // nessuno a quell'indirizzo: nessuna risposta, si aspetta il tempo massimo
        g_port_result = 0;
        g_port_due = UINT32_MAX;
        return true;
    }
    const bool open = std::find(h->porte.begin(), h->porte.end(), port) != h->porte.end();
    g_port_result = open ? 1 : -1;  // aperta: il collegamento riesce; chiusa: il dispositivo risponde «rifiutato»
    g_port_due = millis() + static_cast<uint32_t>(std::max(1, h->ping_ms));
    return true;
}

int port_poll() {
    if (!g_port_on || g_port_due == UINT32_MAX || static_cast<int32_t>(millis() - g_port_due) < 0) return 0;
    return g_port_result;
}

void port_end() { g_port_on = false; }

// ---------------- ping ----------------

bool ping_start(uint32_t ip, uint8_t count) {
    ping_stop();
    if (g_state != State::Connected || count < 1 || count > polpo::rete::kMaxPings) return false;
    const HostLan* h = host_at(ip);
    const bool inside = on_lan(ip);
    const int ms = h ? h->ping_ms : inside ? -1 : lan().internet_ms;
    const std::vector<int>& lose = h ? h->perdi : lan().internet_perdi;
    const uint32_t t0 = millis();
    for (uint8_t i = 1; i <= count; ++i) {
        const bool lost = ms < 0 || std::find(lose.begin(), lose.end(), i) != lose.end();
        const uint32_t sent = t0 + (i - 1) * 1000u;
        const int32_t took = std::max(1, ms + static_cast<int>((i * 37) % 9) - 4);  // un po' di variazione, sempre la stessa
        g_ping.push_back({lost ? sent + 1000 : sent + static_cast<uint32_t>(took), lost ? -1 : took});
    }
    evento("{\"tipo\":\"rete.ping\",\"ip\":" + sim::json_testo(polpo::rete::format_ipv4(ip)) + ",\"richieste\":" + std::to_string(count) + "}");
    return true;
}

bool ping_poll(std::vector<int32_t>& ms) {
    ms.clear();
    if (g_ping.empty()) return false;
    const uint32_t now = millis();
    for (const Reply& r : g_ping) {
        if (static_cast<int32_t>(now - r.due) < 0) return false;
        ms.push_back(r.ms);
    }
    g_ping.clear();
    return true;
}

void ping_stop() { g_ping.clear(); }

}  // namespace net
