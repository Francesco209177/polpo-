#include "apps/rete_runner.h"

#include <Arduino.h>
#include <Preferences.h>

#include "apps/wids_runner.h"
#include "hal/net.h"

using polpo::rete::SavedList;
using polpo::rete::SavedNetwork;
using polpo::rete::Verdict;

namespace rete_runner {
namespace {

constexpr const char* kNamespace = "polpo_reti";  // una chiave "r0".."r7" per rete (polpo/rete/strumenti.h)

SavedList g_saved;
std::string g_ssid;  // la rete collegata o in collegamento

Job g_job = Job::None;
polpo::rete::DeviceList g_devices;
uint8_t g_percent = 0;

polpo::rete::PortScan g_scan;
uint32_t g_target = 0;

bool g_resolving = false;
uint32_t g_ping_ip = 0;
uint8_t g_ping_count = 0;
std::vector<int32_t> g_ping_ms;
std::string g_ping_error;

std::vector<uint32_t> g_dns;

void key(char* b, size_t i) {
    b[0] = 'r';
    b[1] = static_cast<char>('0' + i);
    b[2] = 0;
}

void store() {
    Preferences p;
    p.begin(kNamespace, false);
    char k[3];
    for (size_t i = 0; i < polpo::rete::kMaxSaved; ++i) {
        key(k, i);
        if (i < g_saved.all().size()) p.putString(k, polpo::rete::encode_saved(g_saved.all()[i]).c_str());
        else if (p.isKey(k)) p.remove(k);
    }
    p.end();
}

bool connected() { return net::state() == net::State::Connected; }

}  // namespace

void begin() {
    net::begin();
    g_saved.clear();
    Preferences p;
    p.begin(kNamespace, true);
    char k[3];
    for (size_t i = 0; i < polpo::rete::kMaxSaved; ++i) {
        key(k, i);
        if (!p.isKey(k)) continue;
        SavedNetwork n;
        if (polpo::rete::decode_saved(p.getString(k, "").c_str(), n)) g_saved.put(n);  // le righe rovinate si saltano
    }
    p.end();
}

// ---------------- reti salvate ----------------

const std::vector<SavedNetwork>& saved() { return g_saved.all(); }
const SavedNetwork* find(const std::string& ssid) { return g_saved.find(ssid); }

SavedList::Put save(const SavedNetwork& n, std::string& why) {
    const char* bad = polpo::rete::check_ssid(n.ssid);
    if (!bad) bad = polpo::rete::check_password(n.password);
    if (bad) {
        why = bad;
        return SavedList::Put::Invalid;
    }
    const SavedList::Put r = g_saved.put(n);
    if (r == SavedList::Put::Full) why = "ci sono già 8 reti salvate: dimenticane una";
    if (r == SavedList::Put::Added || r == SavedList::Put::Updated) store();
    return r;
}

bool forget(const std::string& ssid) {
    if (!g_saved.forget(ssid)) return false;
    store();
    if (g_ssid == ssid) disconnect();
    return true;
}

// ---------------- collegamento ----------------

const char* refusal_text(Refusal r) {
    switch (r) {
        case Refusal::NotSaved: return "rete non salvata: salvala prima (con la sua password)";
        case Refusal::Sentinella: return "la Sentinella Wi-Fi sta ascoltando: spegnila prima di collegarti";
        case Refusal::Radio: return "Wi-Fi non disponibile";
        default: return "";
    }
}

Refusal connect(const std::string& ssid) {
    const SavedNetwork* n = g_saved.find(ssid);
    if (!n) return Refusal::NotSaved;
    if (wids_runner::active()) return Refusal::Sentinella;
    stop_job();
    if (!net::connect(n->ssid, n->password)) {
        g_ssid.clear();
        return Refusal::Radio;
    }
    g_ssid = n->ssid;
    return Refusal::None;
}

void disconnect() {
    stop_job();
    net::disconnect();
    g_ssid.clear();
}

std::string ssid() { return net::active() ? g_ssid : std::string(); }

polpo::rete::NetState state() {
    polpo::rete::NetState s;
    const net::Info i = net::info();
    s.connected = i.connected;
    s.ssid = g_ssid;
    const SavedNetwork* n = g_saved.find(g_ssid);
    s.mine = i.connected && n && n->mine;
    s.ip = i.ip;
    s.mask = i.mask;
    return s;
}

// ---------------- lavori ----------------

Job job() { return g_job; }

void stop_job() {
    switch (g_job) {
        case Job::Discover: net::discover_stop(); break;
        case Job::Ports: net::port_end(); break;
        case Job::Ping:
            net::dns_stop();
            net::ping_stop();
            break;
        case Job::Dns: net::dns_stop(); break;
        default: break;
    }
    g_job = Job::None;
}

Verdict discover_start() {
    Verdict v = polpo::rete::may_discover(state());
    if (!v.ok) return v;
    if (g_job != Job::None) return {false, "c'è già un'altra ricerca in corso"};
    const net::Info i = net::info();
    g_devices = polpo::rete::DeviceList(i.ip, i.mask);
    g_percent = 0;
    if (!net::discover_start(i.ip, i.mask, i.gateway, polpo::rete::scan_targets(i.ip, i.mask)))
        return {false, "la ricerca precedente non è ancora finita: riprova tra poco"};
    g_job = Job::Discover;
    return v;
}

uint8_t discover_percent() { return g_job == Job::Discover ? g_percent : 100; }
const polpo::rete::DeviceList& devices() { return g_devices; }

Verdict ports_start(uint32_t ip) {
    Verdict v = polpo::rete::may_scan_ports(state(), ip);
    if (!v.ok) return v;
    if (g_job != Job::None) return {false, "c'è già un'altra ricerca in corso"};
    g_target = ip;
    g_scan.start(millis());
    g_job = Job::Ports;
    return v;
}

uint32_t ports_target() { return g_target; }
size_t ports_tested() { return g_scan.tested(); }
int ports_current() {  // quella in prova o, tra una e l'altra, la prossima
    if (g_job != Job::Ports) return 0;
    const int i = g_scan.current() >= 0 ? g_scan.current() : static_cast<int>(g_scan.tested());
    return i < static_cast<int>(polpo::rete::kCommonPortCount) ? polpo::rete::common_ports()[i].port : 0;
}
const std::vector<uint16_t>& open_ports() { return g_scan.open_ports(); }

bool ping_start(const std::string& host, uint8_t count, std::string& why) {
    if (!connected()) return why = "il Polpo non è collegato a una rete Wi-Fi", false;
    if (g_job != Job::None) return why = "c'è già un'altra ricerca in corso", false;
    if (count < 1 || count > polpo::rete::kMaxPings) return why = "da 1 a 10 richieste", false;
    uint32_t ip = 0;
    const bool literal = polpo::rete::parse_ipv4(host, ip);
    if (!literal && !polpo::rete::valid_hostname(host)) return why = "scrivi un indirizzo (192.168.1.1) o un nome (esempio.it)", false;
    g_ping_ms.clear();
    g_ping_error.clear();
    g_ping_count = count;
    g_ping_ip = literal ? ip : 0;
    g_resolving = !literal;
    if (literal ? !net::ping_start(ip, count) : !net::dns_start(host)) return why = "il ping non è partito", false;
    g_job = Job::Ping;
    return true;
}

bool ping_resolving() { return g_job == Job::Ping && g_resolving; }
uint32_t ping_ip() { return g_ping_ip; }
uint8_t ping_count() { return g_ping_count; }
const std::vector<int32_t>& ping_ms() { return g_ping_ms; }
const std::string& ping_error() { return g_ping_error; }

bool dns_start(const std::string& name, std::string& why) {
    if (!connected()) return why = "il Polpo non è collegato a una rete Wi-Fi", false;
    if (g_job != Job::None) return why = "c'è già un'altra ricerca in corso", false;
    if (!polpo::rete::valid_hostname(name)) return why = "nome non valido (esempio: www.esempio.it)", false;
    g_dns.clear();
    if (!net::dns_start(name)) return why = "la ricerca precedente non è ancora finita: riprova tra poco", false;
    g_job = Job::Dns;
    return true;
}

const std::vector<uint32_t>& dns_addresses() { return g_dns; }

void poll(uint32_t now) {
    net::poll(now);
    if (g_job == Job::None) return;
    if (!connected() && g_job != Job::Discover) {  // la rete è caduta: i lavori finiscono (la scoperta si chiude da sé)
        if (g_job == Job::Ping && g_ping_error.empty()) g_ping_error = "la rete è caduta";
        stop_job();
        return;
    }
    switch (g_job) {
        case Job::Discover:
            if (net::discover_poll(g_devices, g_percent)) g_job = Job::None;
            break;
        case Job::Ports: {
            if (g_scan.current() >= 0) {
                const int r = net::port_poll();
                if (r != 0 || g_scan.timed_out(now)) {
                    net::port_end();
                    g_scan.result(r > 0);
                }
            }
            const int i = g_scan.next(now);
            if (i >= 0 && !net::port_begin(g_target, polpo::rete::common_ports()[i].port)) g_scan.result(false);
            if (g_scan.done()) g_job = Job::None;
            break;
        }
        case Job::Ping:
            if (g_resolving) {
                std::vector<uint32_t> found;
                if (!net::dns_poll(found)) break;
                g_resolving = false;
                if (found.empty()) {
                    g_ping_error = "nome non trovato";
                    g_job = Job::None;
                } else if (g_ping_ip = found[0], !net::ping_start(g_ping_ip, g_ping_count)) {
                    g_ping_error = "il ping non è partito";
                    g_job = Job::None;
                }
            } else if (net::ping_poll(g_ping_ms)) {
                g_job = Job::None;
            }
            break;
        case Job::Dns:
            if (net::dns_poll(g_dns)) g_job = Job::None;
            break;
        default: break;
    }
}

}  // namespace rete_runner
