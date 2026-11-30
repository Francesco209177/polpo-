#include "polpo/rete/scoperta.h"

#include <algorithm>
#include <cstdio>

#include "polpo/rete/indirizzi.h"
#include "polpo/util/utf8.h"

namespace polpo {
namespace rete {
namespace {

constexpr uint16_t kTypeA = 1, kTypePtr = 12, kTypeTxt = 16, kTypeSrv = 33;
constexpr size_t kMaxRecords = 64;
constexpr size_t kMaxNameLength = 255;
constexpr int kMaxJumps = 16;

char lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }

bool iequal(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (lower(a[i]) != lower(b[i])) return false;
    return true;
}

// Testo sicuro da mostrare e da mettere nel JSON: UTF-8 valido, niente caratteri di controllo, al massimo `max` byte
// (senza spezzare un carattere).
std::string clean_text(const std::string& in, size_t max) {
    std::string out;
    size_t i = 0;
    while (i < in.size()) {
        uint32_t cp = 0;
        const bool ok = utf8_next(in, i, cp);
        std::string piece;
        if (!ok || cp < 0x20 || cp == 0x7F) piece = "?";
        else utf8_append(piece, cp);
        if (out.size() + piece.size() > max) break;
        out += piece;
    }
    return out;
}

uint16_t be16(const uint8_t* p) { return static_cast<uint16_t>((p[0] << 8) | p[1]); }

// Legge un nome a partire da `pos` (seguendo i puntatori della compressione). `after` = dove continua il record.
bool read_name(const uint8_t* data, size_t len, size_t pos, DnsName& out, size_t& after) {
    out.clear();
    bool jumped = false;
    int jumps = 0;
    size_t total = 0;
    for (;;) {
        if (pos >= len) return false;
        const uint8_t b = data[pos];
        if (b == 0) {
            if (!jumped) after = pos + 1;
            return true;
        }
        if ((b & 0xC0) == 0xC0) {
            if (pos + 1 >= len || ++jumps > kMaxJumps) return false;
            const size_t target = (static_cast<size_t>(b & 0x3F) << 8) | data[pos + 1];
            if (!jumped) after = pos + 2;
            jumped = true;
            if (target >= len) return false;
            pos = target;
            continue;
        }
        if (b & 0xC0) return false;  // tipi di etichetta riservati
        if (pos + 1 + b > len) return false;
        total += b + 1u;
        if (total > kMaxNameLength) return false;
        out.push_back(clean_text(std::string(reinterpret_cast<const char*>(data + pos + 1), b), 63));
        pos += 1u + b;
    }
}

void put_name(std::vector<uint8_t>& out, const std::string& dotted) {
    size_t start = 0;
    while (start < dotted.size()) {
        size_t end = dotted.find('.', start);
        if (end == std::string::npos) end = dotted.size();
        out.push_back(static_cast<uint8_t>(end - start));
        out.insert(out.end(), dotted.begin() + static_cast<long>(start), dotted.begin() + static_cast<long>(end));
        start = end + 1;
    }
    out.push_back(0);
}

void put16(std::vector<uint8_t>& out, uint16_t v) {
    out.push_back(static_cast<uint8_t>(v >> 8));
    out.push_back(static_cast<uint8_t>(v));
}

DnsName split_name(const std::string& dotted) {
    DnsName n;
    size_t start = 0;
    while (start <= dotted.size()) {
        size_t end = dotted.find('.', start);
        if (end == std::string::npos) end = dotted.size();
        n.push_back(dotted.substr(start, end - start));
        start = end + 1;
    }
    return n;
}

const MdnsService* service_of(const DnsName& name) {
    for (const MdnsService& s : mdns_services()) {
        DnsName full = split_name(s.type);
        full.push_back("local");
        if (dns_name_equal(full, name)) return &s;
    }
    return nullptr;
}

// «A1B2C3D4E5F6@Soggiorno» (AirPlay audio): il nome è dopo la chiocciola.
std::string instance_label(const DnsName& instance, const MdnsService* service) {
    if (instance.empty()) return "";
    std::string label = instance.front();
    const size_t at = label.find('@');
    if (service && std::string(service->type) == "_raop._tcp" && at == 12 && at + 1 < label.size()) label = label.substr(at + 1);
    return label;
}

void add_unique(std::vector<std::string>& list, const std::string& value) {
    if (value.empty() || list.size() >= 8) return;
    if (std::find(list.begin(), list.end(), value) == list.end()) list.push_back(value);
}

// Da dove viene il nome di un dispositivo: si tiene il più affidabile.
enum NameRank : uint8_t { kNoName = 0, kFromSsdp = 1, kFromGateway = 2, kFromHost = 3, kFromInstance = 4, kFromFriendly = 5 };

}  // namespace

const std::vector<MdnsService>& mdns_services() {
    static const std::vector<MdnsService> kServices = {
        {"_ipp._tcp", "stampante"},       {"_printer._tcp", "stampante"},   {"_pdl-datastream._tcp", "stampante"},
        {"_googlecast._tcp", "chromecast"}, {"_airplay._tcp", "airplay"},   {"_raop._tcp", "airplay"},
        {"_smb._tcp", "condivisione"},    {"_afpovertcp._tcp", "condivisione"}, {"_hap._tcp", "homekit"},
        {"_spotify-connect._tcp", "spotify"}, {"_http._tcp", "web"},
    };
    return kServices;
}

std::vector<uint8_t> mdns_query(uint16_t id) {
    std::vector<uint8_t> q;
    put16(q, id);
    put16(q, 0);  // domanda normale
    put16(q, static_cast<uint16_t>(mdns_services().size()));
    put16(q, 0);
    put16(q, 0);
    put16(q, 0);
    for (const MdnsService& s : mdns_services()) {
        put_name(q, std::string(s.type) + ".local");
        put16(q, kTypePtr);
        put16(q, 1);  // classe IN
    }
    return q;
}

bool dns_name_equal(const DnsName& a, const DnsName& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (!iequal(a[i], b[i])) return false;
    return true;
}

bool mdns_parse(const uint8_t* data, size_t len, MdnsRecords& out) {
    out = MdnsRecords();
    if (!data || len < 12) return false;
    if (!(data[2] & 0x80)) return false;  // è una domanda, non una risposta
    const size_t questions = be16(data + 4);
    const size_t records = static_cast<size_t>(be16(data + 6)) + be16(data + 8) + be16(data + 10);
    size_t pos = 12;
    DnsName name;
    for (size_t i = 0; i < questions; ++i) {
        size_t after = 0;
        if (!read_name(data, len, pos, name, after) || after + 4 > len) return false;
        pos = after + 4;
    }
    for (size_t i = 0; i < records && i < kMaxRecords; ++i) {
        size_t after = 0;
        if (!read_name(data, len, pos, name, after) || after + 10 > len) return false;
        const uint16_t type = be16(data + after);
        const uint16_t cls = be16(data + after + 2) & 0x7FFF;  // il bit alto è «cache flush»
        const size_t rdlen = be16(data + after + 8);
        const size_t rd = after + 10;
        if (rd + rdlen > len) return false;
        pos = rd + rdlen;
        if (cls != 1) continue;
        if (type == kTypeA && rdlen == 4) {
            MdnsRecords::A a;
            a.host = name;
            a.ip = (static_cast<uint32_t>(data[rd]) << 24) | (static_cast<uint32_t>(data[rd + 1]) << 16) |
                   (static_cast<uint32_t>(data[rd + 2]) << 8) | data[rd + 3];
            out.a.push_back(a);
        } else if (type == kTypePtr) {
            MdnsRecords::Ptr p;
            p.service = name;
            size_t ignore = 0;
            if (read_name(data, rd + rdlen, rd, p.instance, ignore)) out.ptr.push_back(p);
        } else if (type == kTypeSrv && rdlen >= 7) {
            MdnsRecords::Srv s;
            s.instance = name;
            s.port = be16(data + rd + 4);
            size_t ignore = 0;
            if (read_name(data, rd + rdlen, rd + 6, s.target, ignore)) out.srv.push_back(s);
        } else if (type == kTypeTxt) {
            size_t p = rd;
            while (p < rd + rdlen) {
                const size_t n = data[p];
                if (p + 1 + n > rd + rdlen) break;
                const std::string entry(reinterpret_cast<const char*>(data + p + 1), n);
                if (entry.size() > 3 && iequal(entry.substr(0, 3), "fn=")) {
                    MdnsRecords::Txt t;
                    t.instance = name;
                    t.friendly = clean_text(entry.substr(3), 63);
                    if (!t.friendly.empty()) out.txt.push_back(t);
                    break;
                }
                p += 1 + n;
            }
        }
    }
    return true;
}

// ---------------- SSDP ----------------

std::string ssdp_query() {
    return "M-SEARCH * HTTP/1.1\r\n"
           "HOST: 239.255.255.250:1900\r\n"
           "MAN: \"ssdp:discover\"\r\n"
           "MX: 1\r\n"
           "ST: ssdp:all\r\n"
           "USER-AGENT: Polpo UPnP/1.1 Polpo/1\r\n"
           "\r\n";
}

bool ssdp_parse(const char* data, size_t len, SsdpReply& out) {
    out = SsdpReply();
    if (!data) return false;
    if (len > 2048) len = 2048;
    const std::string text(data, len);
    size_t start = 0;
    bool first = true;
    while (start < text.size()) {
        size_t end = text.find('\n', start);
        if (end == std::string::npos) end = text.size();
        std::string line = text.substr(start, end - start);
        start = end + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (first) {
            first = false;
            if (line.size() < 12 || !iequal(line.substr(0, 7), "HTTP/1.") || line.find(" 200") == std::string::npos) return false;
            continue;
        }
        if (line.empty()) break;  // fine delle intestazioni: ciò che segue non interessa
        const size_t colon = line.find(':');
        if (colon == std::string::npos) continue;
        std::string key = line.substr(0, colon), value = line.substr(colon + 1);
        while (!key.empty() && (key.back() == ' ' || key.back() == '\t')) key.pop_back();
        size_t a = 0;
        while (a < value.size() && (value[a] == ' ' || value[a] == '\t')) ++a;
        value = value.substr(a);
        while (!value.empty() && (value.back() == ' ' || value.back() == '\t')) value.pop_back();
        value = clean_text(value, 96);
        if (iequal(key, "server")) out.server = value;
        else if (iequal(key, "st")) out.st = value;
        else if (iequal(key, "usn")) out.usn = value;
    }
    return !first;
}

// ---------------- l'elenco ----------------

Device* DeviceList::at(uint32_t ip) {
    if (!is_scan_target(self_, mask_, ip)) return nullptr;
    auto it = std::lower_bound(devices_.begin(), devices_.end(), ip, [](const Device& d, uint32_t v) { return d.ip < v; });
    if (it != devices_.end() && it->ip == ip) return &*it;
    if (devices_.size() >= kMaxDevices) return nullptr;
    Device d;
    d.ip = ip;
    return &*devices_.insert(it, d);
}

void DeviceList::add_arp(uint32_t ip, const uint8_t mac[6]) {
    Device* d = at(ip);
    if (!d || !mac) return;
    char b[18];
    std::snprintf(b, sizeof b, "%02X:%02X:%02X:%02X:%02X:%02X", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    d->mac = b;
}

void DeviceList::add_mdns(const MdnsRecords& r, uint32_t source_ip) {
    auto ip_of_host = [&r](const DnsName& host, uint32_t& ip) {
        for (const auto& a : r.a)
            if (dns_name_equal(a.host, host)) return ip = a.ip, true;
        return false;
    };
    auto name = [](Device* d, const std::string& value, uint8_t rank) {
        if (d && !value.empty() && rank > d->name_rank) {
            d->name = value;
            d->name_rank = rank;
        }
    };
    for (const auto& p : r.ptr) {
        const MdnsService* service = service_of(p.service);
        if (!service) continue;
        uint32_t ip = source_ip;
        DnsName host;
        for (const auto& s : r.srv)
            if (dns_name_equal(s.instance, p.instance)) {
                host = s.target;
                ip_of_host(s.target, ip);
                break;
            }
        Device* d = at(ip);
        if (!d) continue;
        add_unique(d->services, service->label);
        for (const auto& t : r.txt)
            if (dns_name_equal(t.instance, p.instance)) name(d, t.friendly, kFromFriendly);
        name(d, instance_label(p.instance, service), kFromInstance);
        if (!host.empty()) name(d, host.front(), kFromHost);
    }
    for (const auto& a : r.a)
        if (!a.host.empty()) name(at(a.ip), a.host.front(), kFromHost);
}

void DeviceList::add_ssdp(const SsdpReply& reply, uint32_t source_ip) {
    Device* d = at(source_ip);
    if (!d) return;
    add_unique(d->services, "upnp");
    if (reply.st.find("InternetGatewayDevice") != std::string::npos) add_unique(d->services, "router");
    else if (reply.st.find("MediaRenderer") != std::string::npos) add_unique(d->services, "multimediale");
    else if (reply.st.find("Printer") != std::string::npos) add_unique(d->services, "stampante");
    if (!reply.server.empty() && d->name_rank < kFromSsdp) {
        d->name = reply.server.size() > 48 ? clean_text(reply.server, 48) : reply.server;
        d->name_rank = kFromSsdp;
    }
}

void DeviceList::mark_gateway(uint32_t gateway) {
    for (Device& d : devices_)
        if (d.ip == gateway) {
            add_unique(d.services, "router");
            if (d.name_rank < kFromGateway) {
                d.name = "router";
                d.name_rank = kFromGateway;
            }
        }
}

}  // namespace rete
}  // namespace polpo
