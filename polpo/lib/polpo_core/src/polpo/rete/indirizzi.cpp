#include "polpo/rete/indirizzi.h"

namespace polpo {
namespace rete {

bool parse_ipv4(const std::string& text, uint32_t& out) {
    if (text.empty() || text.size() > 15) return false;
    uint32_t ip = 0;
    int parts = 0;
    size_t i = 0;
    while (parts < 4) {
        if (i >= text.size() || text[i] < '0' || text[i] > '9') return false;
        const size_t start = i;
        uint32_t v = 0;
        while (i < text.size() && text[i] >= '0' && text[i] <= '9') {
            v = v * 10 + static_cast<uint32_t>(text[i] - '0');
            if (v > 255 || i - start >= 3) return false;
            ++i;
        }
        if (i - start > 1 && text[start] == '0') return false;  // "010": ottale o decimale? meglio rifiutare
        ip = (ip << 8) | v;
        ++parts;
        if (parts < 4) {
            if (i >= text.size() || text[i] != '.') return false;
            ++i;
        }
    }
    if (i != text.size()) return false;
    out = ip;
    return true;
}

std::string format_ipv4(uint32_t ip) {
    return std::to_string(ip >> 24) + "." + std::to_string((ip >> 16) & 0xFF) + "." + std::to_string((ip >> 8) & 0xFF) +
           "." + std::to_string(ip & 0xFF);
}

bool is_private(uint32_t ip) {
    return (ip >> 24) == 10 || (ip >> 20) == ((172u << 4) | 1u) || (ip >> 16) == ((192u << 8) | 168u);
}

bool valid_hostname(const std::string& name) {
    if (name.empty() || name.size() > 253) return false;
    size_t label = 0;
    for (size_t i = 0; i < name.size(); ++i) {
        const char c = name[i];
        if (c == '.') {
            if (label == 0 || name[i - 1] == '-') return false;
            label = 0;
            continue;
        }
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_';
        if (!ok || (c == '-' && label == 0) || ++label > 63) return false;
    }
    return name.back() == '.' || (label > 0 && name.back() != '-');
}

int prefix_length(uint32_t mask) {
    if (mask == 0) return -1;
    int n = 0;
    while (n < 32 && (mask & (0x80000000u >> n))) ++n;
    const uint32_t expected = n == 32 ? 0xFFFFFFFFu : ~(0xFFFFFFFFu >> n);
    return mask == expected ? n : -1;
}

bool valid_mask(uint32_t mask) { return prefix_length(mask) > 0; }

namespace {

// Il /24 del Polpo intersecato con la sua sottorete: [first, last], estremi utilizzabili compresi.
bool window(uint32_t self, uint32_t mask, uint32_t& first, uint32_t& last) {
    const int prefix = prefix_length(mask);
    if (prefix < 1 || prefix > 30 || !is_private(self)) return false;  // /31 e /32: nessun altro dispositivo
    const uint32_t net = self & mask, bcast = net | ~mask;
    const uint32_t w24 = self & 0xFFFFFF00u;
    first = w24 + 1;
    last = w24 + 254;
    if (net + 1 > first) first = net + 1;
    if (bcast - 1 < last) last = bcast - 1;
    return first <= last;
}

}  // namespace

std::vector<uint32_t> scan_targets(uint32_t self, uint32_t mask) {
    std::vector<uint32_t> out;
    uint32_t first = 0, last = 0;
    if (!window(self, mask, first, last)) return out;
    out.reserve(last - first + 1);
    for (uint32_t ip = first; ip <= last; ++ip)
        if (ip != self) out.push_back(ip);
    return out;
}

bool is_scan_target(uint32_t self, uint32_t mask, uint32_t target) {
    uint32_t first = 0, last = 0;
    return window(self, mask, first, last) && target >= first && target <= last && target != self;
}

Verdict may_discover(const NetState& net) {
    Verdict v;
    if (!net.connected) {
        v.reason = "il Polpo non è collegato a una rete Wi-Fi";
    } else if (!net.mine) {
        v.reason = "la rete \"" + net.ssid + "\" non è salvata come tua: dispositivi e porte si guardano solo sulla tua rete";
    } else if (net.ip == 0 || !valid_mask(net.mask)) {
        v.reason = "indirizzo o maschera della rete non validi";
    } else if (!is_private(net.ip)) {
        v.reason = "l'indirizzo del Polpo (" + format_ipv4(net.ip) +
                   ") non è privato: dispositivi e porte si guardano solo in una rete privata";
    } else if (scan_targets(net.ip, net.mask).empty()) {
        v.reason = "nella sottorete del Polpo non ci sono altri indirizzi";
    } else {
        v.ok = true;
    }
    return v;
}

Verdict may_scan_ports(const NetState& net, uint32_t target) {
    Verdict v = may_discover(net);
    if (!v.ok) return v;
    v.ok = false;
    uint32_t first = 0, last = 0;
    window(net.ip, net.mask, first, last);
    if (!is_private(target)) {
        v.reason = format_ipv4(target) + " è un indirizzo pubblico: le porte si guardano solo nella tua rete privata";
    } else if (target == net.ip) {
        v.reason = format_ipv4(target) + " è il Polpo stesso";
    } else if (!is_scan_target(net.ip, net.mask, target)) {
        v.reason = format_ipv4(target) + " è fuori dalla parte di rete permessa (" + format_ipv4(first) + " - " +
                   format_ipv4(last) + ")";
    } else {
        v.ok = true;
    }
    return v;
}

// ---------------- porte comuni ----------------

namespace {

const CommonPort kPorts[kCommonPortCount] = {
    {21, "ftp", "trasferimento file (FTP)"},
    {22, "ssh", "terminale sicuro (SSH)"},
    {23, "telnet", "terminale non cifrato (Telnet)"},
    {25, "smtp", "posta in uscita (SMTP)"},
    {53, "dns", "nomi di rete (DNS)"},
    {80, "http", "pagina web"},
    {110, "pop3", "posta (POP3)"},
    {139, "netbios", "condivisioni Windows vecchie"},
    {143, "imap", "posta (IMAP)"},
    {443, "https", "pagina web sicura"},
    {445, "smb", "condivisioni Windows"},
    {515, "lpd", "stampante (LPD)"},
    {548, "afp", "condivisioni Apple"},
    {554, "rtsp", "video (telecamere)"},
    {631, "ipp", "stampante (IPP)"},
    {1883, "mqtt", "domotica (MQTT)"},
    {3389, "rdp", "desktop remoto"},
    {8080, "http-alt", "pagina web (porta 8080)"},
    {8443, "https-alt", "pagina web sicura (8443)"},
    {9100, "jetdirect", "stampante (RAW)"},
};

}  // namespace

const CommonPort* common_ports() { return kPorts; }

const CommonPort* find_port(uint16_t port) {
    for (const CommonPort& p : kPorts)
        if (p.port == port) return &p;
    return nullptr;
}

void PortScan::start(uint32_t now_ms) {
    *this = PortScan();
    started_ = true;
    slot_start_ = now_ms - kPortSlotMs;  // la prima porta può partire subito
}

int PortScan::next(uint32_t now_ms) {
    if (!started_ || current_ >= 0 || index_ >= kCommonPortCount) return -1;
    if (now_ms - slot_start_ < kPortSlotMs) return -1;  // non ancora il suo turno
    current_ = static_cast<int>(index_++);
    slot_start_ = now_ms;
    return current_;
}

bool PortScan::timed_out(uint32_t now_ms) const { return current_ >= 0 && now_ms - slot_start_ >= kPortSlotMs; }

void PortScan::result(bool open) {
    if (current_ < 0) return;
    if (open) open_.push_back(kPorts[current_].port);
    ++tested_;
    current_ = -1;
}

}  // namespace rete
}  // namespace polpo
