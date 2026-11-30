#include "hal/net.h"

#include <Arduino.h>
#include <Network.h>  // incluso esplicitamente: serve alla ricerca delle dipendenze di WiFi
#include <WiFi.h>
#include <esp_mac.h>
#include <esp_netif.h>
#include <esp_netif_net_stack.h>
#include <esp_wifi.h>
#include <lwip/etharp.h>
#include <lwip/inet.h>
#include <lwip/netdb.h>
#include <lwip/netif.h>
#include <lwip/sockets.h>
#include <lwip/tcpip.h>
#include <ping/ping_sock.h>

#include <fcntl.h>
#include <unistd.h>

#include <atomic>
#include <cstdio>
#include <cstring>

#include "polpo/rete/indirizzi.h"
#include "polpo/rete/strumenti.h"

namespace net {
namespace {

// ---------------- collegamento ----------------

// Scritti dal compito degli eventi Wi-Fi, letti dal ciclo principale.
std::atomic<bool> got_ip{false};
std::atomic<uint8_t> last_reason{0};
std::atomic<uint32_t> disconnects{0};

State g_state = State::Off;
std::string g_failure;
uint32_t g_deadline = 0;
uint32_t g_disconnects_seen = 0;

uint32_t to_u32(const IPAddress& a) {
    return (static_cast<uint32_t>(a[0]) << 24) | (static_cast<uint32_t>(a[1]) << 16) | (static_cast<uint32_t>(a[2]) << 8) | a[3];
}

// Il compito della scoperta usa l'interfaccia di rete della stazione: prima di spegnere la radio (che la smonta) gli
// si chiede di fermarsi e lo si aspetta (controlla la richiesta ogni 200 ms al massimo).
void wait_for_job();

void radio_off() {
    wait_for_job();
    WiFi.disconnect(true);
    WiFi.mode(WIFI_OFF);
}

void fail(const std::string& why) {
    g_state = State::Failed;
    g_failure = why;
    radio_off();
}

// ---------------- lavori in un compito a parte (scoperta e DNS) ----------------
// Un lavoro alla volta. Il compito scrive i risultati e poi accende `done`; il ciclo principale li legge solo dopo.

enum class Work : uint8_t { None, Discover, Dns };
struct Job {
    Work kind = Work::None;
    uint32_t self = 0, mask = 0, gateway = 0;
    std::vector<uint32_t> targets;
    polpo::rete::DeviceList devices;
    std::string name;
    std::vector<uint32_t> addresses;
};
Job g_job;
std::atomic<bool> job_running{false}, job_done{false}, job_cancel{false};
std::atomic<uint8_t> job_percent{0};
uint8_t g_rx[1536];  // un pacchetto ricevuto (solo il compito dei lavori lo usa)

struct ArpHit {
    uint32_t ip;
    uint8_t mac[6];
};

void arp_sweep() {
    esp_netif_t* esp = WiFi.STA.netif();
    struct netif* nif = esp ? static_cast<struct netif*>(esp_netif_get_netif_impl(esp)) : nullptr;
    if (!nif) return;
    const size_t n = g_job.targets.size();
    constexpr size_t kBatch = 8;  // la tabella ARP di lwIP ha 10 posti: a gruppi di 8, letti prima che si riempia
    for (size_t i = 0; i < n && !job_cancel; i += kBatch) {
        LOCK_TCPIP_CORE();
        for (size_t j = i; j < n && j < i + kBatch; ++j) {
            ip4_addr_t a;
            a.addr = lwip_htonl(g_job.targets[j]);
            etharp_request(nif, &a);
        }
        UNLOCK_TCPIP_CORE();
        vTaskDelay(pdMS_TO_TICKS(150));
        ArpHit hits[ARP_TABLE_SIZE];
        size_t found = 0;
        LOCK_TCPIP_CORE();
        for (size_t k = 0; k < ARP_TABLE_SIZE; ++k) {
            ip4_addr_t* ip = nullptr;
            struct netif* owner = nullptr;
            struct eth_addr* eth = nullptr;
            if (etharp_get_entry(k, &ip, &owner, &eth) && owner == nif && ip && eth) {
                hits[found].ip = lwip_ntohl(ip->addr);
                memcpy(hits[found].mac, eth->addr, 6);
                ++found;
            }
        }
        UNLOCK_TCPIP_CORE();
        for (size_t k = 0; k < found; ++k) g_job.devices.add_arp(hits[k].ip, hits[k].mac);
        job_percent = static_cast<uint8_t>(10 + 60 * (i + kBatch < n ? i + kBatch : n) / (n ? n : 1));
    }
}

// Invia una domanda a un gruppo multicast da una porta qualsiasi e ascolta le risposte per `ms` millisecondi.
template <typename OnReply>
void ask_group(const uint8_t* query, size_t len, uint32_t group, uint16_t port, uint8_t ttl, uint32_t ms, OnReply on_reply) {
    const int s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s < 0) return;
    sockaddr_in local = {};
    local.sin_family = AF_INET;
    local.sin_port = 0;  // non la 5353: i dispositivi rispondono direttamente al Polpo
    local.sin_addr.s_addr = htonl(INADDR_ANY);
    timeval tv = {0, 200000};
    if (bind(s, reinterpret_cast<sockaddr*>(&local), sizeof local) == 0 &&
        setsockopt(s, IPPROTO_IP, IP_MULTICAST_TTL, &ttl, sizeof ttl) == 0 &&
        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv) == 0) {
        sockaddr_in to = {};
        to.sin_family = AF_INET;
        to.sin_port = htons(port);
        to.sin_addr.s_addr = htonl(group);
        if (sendto(s, query, len, 0, reinterpret_cast<sockaddr*>(&to), sizeof to) >= 0) {
            const uint32_t end = millis() + ms;
            int replies = 0;
            while (!job_cancel && static_cast<int32_t>(millis() - end) < 0 && replies < 48) {
                sockaddr_in from = {};
                socklen_t flen = sizeof from;
                const int got = recvfrom(s, g_rx, sizeof g_rx, 0, reinterpret_cast<sockaddr*>(&from), &flen);
                if (got <= 0) continue;
                ++replies;
                on_reply(g_rx, static_cast<size_t>(got), lwip_ntohl(from.sin_addr.s_addr));
            }
        }
    }
    close(s);
}

void discover() {
    job_percent = 5;
    arp_sweep();
    if (job_cancel) return;
    job_percent = 70;
    const std::vector<uint8_t> q = polpo::rete::mdns_query(0);
    ask_group(q.data(), q.size(), polpo::rete::kMdnsGroup, polpo::rete::kMdnsPort, 255, 1500,
              [](const uint8_t* data, size_t len, uint32_t from) {
                  polpo::rete::MdnsRecords r;
                  if (polpo::rete::mdns_parse(data, len, r)) g_job.devices.add_mdns(r, from);
              });
    if (job_cancel) return;
    job_percent = 85;
    const std::string m = polpo::rete::ssdp_query();
    ask_group(reinterpret_cast<const uint8_t*>(m.data()), m.size(), polpo::rete::kSsdpGroup, polpo::rete::kSsdpPort, 2, 1500,
              [](const uint8_t* data, size_t len, uint32_t from) {
                  polpo::rete::SsdpReply r;
                  if (polpo::rete::ssdp_parse(reinterpret_cast<const char*>(data), len, r)) g_job.devices.add_ssdp(r, from);
              });
    g_job.devices.mark_gateway(g_job.gateway);
}

void resolve() {
    addrinfo hints = {};
    hints.ai_family = AF_INET;
    addrinfo* res = nullptr;
    if (getaddrinfo(g_job.name.c_str(), nullptr, &hints, &res) != 0 || !res) return;
    for (addrinfo* p = res; p && g_job.addresses.size() < 8; p = p->ai_next) {
        if (p->ai_family != AF_INET || !p->ai_addr) continue;
        const uint32_t ip = lwip_ntohl(reinterpret_cast<sockaddr_in*>(p->ai_addr)->sin_addr.s_addr);
        bool seen = false;
        for (uint32_t a : g_job.addresses) seen = seen || a == ip;
        if (!seen) g_job.addresses.push_back(ip);
    }
    freeaddrinfo(res);
}

void job_task(void*) {
    if (g_job.kind == Work::Discover) discover();
    else if (g_job.kind == Work::Dns) resolve();
    job_percent = 100;
    job_done = true;
    job_running = false;
    vTaskDelete(nullptr);
}

void wait_for_job() {
    if (!job_running) return;
    job_cancel = true;
    const uint32_t start = millis();
    while (job_running && millis() - start < 1000) delay(10);
}

bool job_start(Work kind) {
    if (job_running || g_state != State::Connected) return false;
    g_job.kind = kind;
    job_cancel = false;
    job_done = false;
    job_percent = 0;
    job_running = true;
    if (xTaskCreatePinnedToCore(job_task, "polpo_rete", 8192, nullptr, 1, nullptr, 0) != pdPASS) {
        job_running = false;
        return false;
    }
    return true;
}

// ---------------- porte ----------------

int g_sock = -1;
int g_port_result = 0;

// ---------------- ping ----------------

portMUX_TYPE ping_mux = portMUX_INITIALIZER_UNLOCKED;
esp_ping_handle_t g_ping = nullptr;
int32_t g_ping_ms[polpo::rete::kMaxPings];
uint8_t g_ping_count = 0;  // sempre dentro ping_mux
volatile bool g_ping_end = false;

void ping_record(int32_t ms) {
    portENTER_CRITICAL(&ping_mux);
    if (g_ping_count < polpo::rete::kMaxPings) g_ping_ms[g_ping_count++] = ms;
    portEXIT_CRITICAL(&ping_mux);
}

void on_ping_success(esp_ping_handle_t h, void*) {
    uint32_t gap = 0;
    esp_ping_get_profile(h, ESP_PING_PROF_TIMEGAP, &gap, sizeof gap);
    ping_record(static_cast<int32_t>(gap));
}
void on_ping_timeout(esp_ping_handle_t, void*) { ping_record(-1); }
void on_ping_end(esp_ping_handle_t, void*) { g_ping_end = true; }

}  // namespace

void begin() {
    WiFi.persistent(false);  // la radio non salva rete e password nella sua memoria: le reti salvate sono solo le nostre
    WiFi.onEvent([](arduino_event_id_t e, arduino_event_info_t info) {
        if (e == ARDUINO_EVENT_WIFI_STA_GOT_IP) {
            got_ip = true;
        } else if (e == ARDUINO_EVENT_WIFI_STA_DISCONNECTED) {
            if (info.wifi_sta_disconnected.reason == WIFI_REASON_ASSOC_LEAVE) return;  // siamo noi che stacchiamo
            last_reason = info.wifi_sta_disconnected.reason;
            ++disconnects;
        }
    });
}

bool connect(const std::string& ssid, const std::string& password) {
    disconnect();
    WiFi.persistent(false);
    if (!WiFi.mode(WIFI_STA)) {
        WiFi.mode(WIFI_OFF);
        return false;
    }
    esp_wifi_set_country_code("IT", false);  // canali 1-13, come in Italia (e come la Sentinella)
    WiFi.setAutoReconnect(false);
    got_ip = false;
    last_reason = 0;
    g_disconnects_seen = disconnects;
    g_failure.clear();
    WiFi.begin(ssid.c_str(), password.empty() ? nullptr : password.c_str());
    g_state = State::Connecting;
    g_deadline = millis() + kConnectTimeoutMs;
    return true;
}

void disconnect() {
    discover_stop();
    port_end();
    ping_stop();
    if (g_state == State::Connecting || g_state == State::Connected) radio_off();
    g_state = State::Off;
    g_failure.clear();
}

void poll(uint32_t now) {
    if (g_state == State::Connecting) {
        if (got_ip) {
            g_state = State::Connected;
            g_disconnects_seen = disconnects;
        } else if (disconnects - g_disconnects_seen >= 2) {  // il primo tentativo e quello che il core ripete da solo
            fail(polpo::rete::disconnect_reason(last_reason));
        } else if (static_cast<int32_t>(now - g_deadline) >= 0) {
            fail("nessuna risposta dalla rete (tempo scaduto)");
        }
    } else if (g_state == State::Connected && disconnects != g_disconnects_seen) {
        discover_stop();
        port_end();
        ping_stop();
        fail(std::string("rete persa: ") + polpo::rete::disconnect_reason(last_reason));
    }
}

State state() { return g_state; }
bool active() { return g_state == State::Connecting || g_state == State::Connected; }
const std::string& failure() { return g_failure; }

Info info() {
    Info i;
    uint8_t mac[6] = {};
    if (esp_read_mac(mac, ESP_MAC_WIFI_STA) == ESP_OK) {
        char b[18];
        std::snprintf(b, sizeof b, "%02X:%02X:%02X:%02X:%02X:%02X", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
        i.mac = b;
    }
    if (g_state != State::Connected) return i;
    i.connected = true;
    i.ssid = WiFi.SSID().c_str();
    i.bssid = WiFi.BSSIDstr().c_str();
    i.channel = static_cast<uint8_t>(WiFi.channel());
    i.rssi = WiFi.RSSI();
    i.ip = to_u32(WiFi.localIP());
    i.mask = to_u32(WiFi.subnetMask());
    i.gateway = to_u32(WiFi.gatewayIP());
    for (uint8_t k = 0; k < 2; ++k) {
        const uint32_t d = to_u32(WiFi.dnsIP(k));
        if (d) i.dns.push_back(d);
    }
    return i;
}

int rssi() { return g_state == State::Connected ? WiFi.RSSI() : 0; }

void scan_radio_on() {
    if (active()) return;  // collegato: la scansione si fa senza staccare la rete
    WiFi.persistent(false);
    WiFi.mode(WIFI_STA);
    WiFi.disconnect();
}

void scan_radio_off() {
    if (!active()) WiFi.mode(WIFI_OFF);
}

// ---------------- scoperta e DNS ----------------

bool discover_start(uint32_t self, uint32_t mask, uint32_t gateway, const std::vector<uint32_t>& targets) {
    if (job_running) return false;
    g_job = Job();
    g_job.self = self;
    g_job.mask = mask;
    g_job.gateway = gateway;
    g_job.targets = targets;
    g_job.devices = polpo::rete::DeviceList(self, mask);
    return job_start(Work::Discover);
}

bool discover_poll(polpo::rete::DeviceList& out, uint8_t& percent) {
    percent = job_percent;
    if (g_job.kind != Work::Discover || job_running || !job_done) return false;
    out = g_job.devices;
    g_job.kind = Work::None;
    return true;
}

void discover_stop() {
    if (g_job.kind == Work::Discover) job_cancel = true;  // il compito finisce da solo al prossimo passo
}

bool dns_start(const std::string& name) {
    if (job_running) return false;
    g_job = Job();
    g_job.name = name;
    return job_start(Work::Dns);
}

bool dns_poll(std::vector<uint32_t>& addresses) {
    if (g_job.kind != Work::Dns || job_running || !job_done) return false;
    addresses = g_job.addresses;
    g_job.kind = Work::None;
    return true;
}

void dns_stop() {
    if (g_job.kind == Work::Dns) job_cancel = true;
}

// ---------------- porte ----------------

bool port_begin(uint32_t ip, uint16_t port) {
    port_end();
    if (g_state != State::Connected) return false;
    g_sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (g_sock < 0) return false;
    fcntl(g_sock, F_SETFL, fcntl(g_sock, F_GETFL, 0) | O_NONBLOCK);
    sockaddr_in to = {};
    to.sin_family = AF_INET;
    to.sin_port = htons(port);
    to.sin_addr.s_addr = htonl(ip);
    g_port_result = 0;
    if (::connect(g_sock, reinterpret_cast<sockaddr*>(&to), sizeof to) == 0) g_port_result = 1;
    else if (errno != EINPROGRESS) g_port_result = -1;
    return true;
}

int port_poll() {
    if (g_sock < 0 || g_port_result != 0) return g_port_result;
    fd_set w, e;
    FD_ZERO(&w);
    FD_ZERO(&e);
    FD_SET(g_sock, &w);
    FD_SET(g_sock, &e);
    timeval tv = {0, 0};
    if (select(g_sock + 1, nullptr, &w, &e, &tv) > 0) {
        int err = 0;
        socklen_t len = sizeof err;
        getsockopt(g_sock, SOL_SOCKET, SO_ERROR, &err, &len);
        g_port_result = err == 0 ? 1 : -1;
    }
    return g_port_result;
}

void port_end() {
    if (g_sock >= 0) close(g_sock);  // nessun dato inviato: solo la chiusura del collegamento
    g_sock = -1;
    g_port_result = 0;
}

// ---------------- ping ----------------

bool ping_start(uint32_t ip, uint8_t count) {
    ping_stop();
    if (g_state != State::Connected || count < 1 || count > polpo::rete::kMaxPings) return false;
    esp_ping_config_t cfg = ESP_PING_DEFAULT_CONFIG();
    cfg.count = count;
    cfg.interval_ms = 1000;
    cfg.timeout_ms = 1000;
    IP_ADDR4(&cfg.target_addr, (ip >> 24) & 0xFF, (ip >> 16) & 0xFF, (ip >> 8) & 0xFF, ip & 0xFF);
    esp_ping_callbacks_t cbs = {};
    cbs.on_ping_success = on_ping_success;
    cbs.on_ping_timeout = on_ping_timeout;
    cbs.on_ping_end = on_ping_end;
    g_ping_count = 0;
    g_ping_end = false;
    if (esp_ping_new_session(&cfg, &cbs, &g_ping) != ESP_OK) {
        g_ping = nullptr;
        return false;
    }
    if (esp_ping_start(g_ping) != ESP_OK) {
        ping_stop();
        return false;
    }
    return true;
}

bool ping_poll(std::vector<int32_t>& ms) {
    portENTER_CRITICAL(&ping_mux);
    const uint8_t n = g_ping_count;
    int32_t copy[polpo::rete::kMaxPings];
    for (uint8_t i = 0; i < n; ++i) copy[i] = g_ping_ms[i];
    portEXIT_CRITICAL(&ping_mux);
    ms.assign(copy, copy + n);
    if (!g_ping || !g_ping_end) return false;
    ping_stop();
    return true;
}

void ping_stop() {
    if (!g_ping) return;
    esp_ping_stop(g_ping);
    esp_ping_delete_session(g_ping);
    g_ping = nullptr;
}

}  // namespace net
