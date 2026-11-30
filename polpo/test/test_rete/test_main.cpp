// Test della Rete (parte pura): indirizzi, regole «solo sulla tua rete», porte comuni e il loro ritmo, mDNS, SSDP,
// elenco dei dispositivi, ping, Cercatore di segnale, motivi di disconnessione, reti salvate. Le risposte mDNS sono
// costruite a mano, byte per byte; le letture sono provate anche con byte a caso (con i controlli di memoria).
#include <unity.h>

#include <cstring>
#include <random>
#include <string>
#include <vector>

#include "polpo/rete/indirizzi.h"
#include "polpo/rete/scoperta.h"
#include "polpo/rete/strumenti.h"

using namespace polpo::rete;

void setUp() {}
void tearDown() {}

namespace {

uint32_t ip(const char* s) {
    uint32_t v = 0;
    TEST_ASSERT_TRUE_MESSAGE(parse_ipv4(s, v), s);
    return v;
}

NetState casa(bool mine = true) {
    NetState n;
    n.connected = true;
    n.mine = mine;
    n.ssid = "Casa-Bianchi";
    n.ip = ip("192.168.1.23");
    n.mask = ip("255.255.255.0");
    return n;
}

// ---- costruzione di risposte DNS ----
using Bytes = std::vector<uint8_t>;

void put16(Bytes& b, uint16_t v) {
    b.push_back(static_cast<uint8_t>(v >> 8));
    b.push_back(static_cast<uint8_t>(v));
}
void put32(Bytes& b, uint32_t v) {
    put16(b, static_cast<uint16_t>(v >> 16));
    put16(b, static_cast<uint16_t>(v));
}
void name(Bytes& b, const std::vector<std::string>& labels) {
    for (const auto& l : labels) {
        b.push_back(static_cast<uint8_t>(l.size()));
        b.insert(b.end(), l.begin(), l.end());
    }
    b.push_back(0);
}
void header(Bytes& b, uint16_t questions, uint16_t answers, uint16_t additional = 0) {
    put16(b, 0);
    put16(b, 0x8400);
    put16(b, questions);
    put16(b, answers);
    put16(b, 0);
    put16(b, additional);
}
// un record: nome già scritto, poi tipo, classe (con «cache flush»), TTL e dati
void record(Bytes& b, uint16_t type, const Bytes& rdata) {
    put16(b, type);
    put16(b, 0x8001);
    put32(b, 120);
    put16(b, static_cast<uint16_t>(rdata.size()));
    b.insert(b.end(), rdata.begin(), rdata.end());
}

// Una stampante: PTR _ipp._tcp.local -> «Stampante ufficio._ipp._tcp.local», SRV -> hp-ufficio.local:631,
// TXT con fn (non la usa per le stampanti, ma c'è), A hp-ufficio.local -> 192.168.1.40. Il nome del servizio è compresso.
Bytes printer_reply() {
    Bytes b;
    header(b, 0, 1, 3);
    const size_t service_at = b.size();
    name(b, {"_ipp", "_tcp", "local"});
    Bytes rd;
    rd.push_back(17);
    const std::string inst = "Stampante ufficio";
    rd.insert(rd.end(), inst.begin(), inst.end());
    rd.push_back(0xC0);
    rd.push_back(static_cast<uint8_t>(service_at));
    record(b, 12, rd);
    // SRV con il nome dell'istanza compresso (etichetta + puntatore al servizio)
    const size_t inst_at = b.size();
    b.push_back(17);
    b.insert(b.end(), inst.begin(), inst.end());
    b.push_back(0xC0);
    b.push_back(static_cast<uint8_t>(service_at));
    Bytes srv;
    put16(srv, 0);
    put16(srv, 0);
    put16(srv, 631);
    name(srv, {"hp-ufficio", "local"});
    record(b, 33, srv);
    b.push_back(0xC0);
    b.push_back(static_cast<uint8_t>(inst_at));
    Bytes txt = {6, 't', 'x', 't', 'v', 'e', 'r'};
    record(b, 16, txt);
    name(b, {"hp-ufficio", "local"});
    record(b, 1, {192, 168, 1, 40});
    return b;
}

// Un Chromecast: istanza tecnica, nome dato dall'utente nel TXT (fn=), indirizzo nell'A.
Bytes chromecast_reply() {
    Bytes b;
    header(b, 1, 1, 3);
    name(b, {"_googlecast", "_tcp", "local"});  // la domanda ripetuta (risposta «unicast»)
    put16(b, 12);
    put16(b, 1);
    name(b, {"_googlecast", "_tcp", "local"});
    Bytes rd;
    name(rd, {"Chromecast-6f1e2d", "_googlecast", "_tcp", "local"});
    record(b, 12, rd);
    name(b, {"Chromecast-6f1e2d", "_googlecast", "_tcp", "local"});
    Bytes srv;
    put16(srv, 0);
    put16(srv, 0);
    put16(srv, 8009);
    name(srv, {"6f1e2d-cast", "local"});
    record(b, 33, srv);
    name(b, {"Chromecast-6f1e2d", "_googlecast", "_tcp", "local"});
    Bytes txt = {7, 'i', 'd', '=', '6', 'f', '1', 'e'};
    const std::string fn = "fn=TV Soggiorno";
    txt.push_back(static_cast<uint8_t>(fn.size()));
    txt.insert(txt.end(), fn.begin(), fn.end());
    record(b, 16, txt);
    name(b, {"6f1e2d-cast", "local"});
    record(b, 1, {192, 168, 1, 51});
    return b;
}

}  // namespace

// ---------------- indirizzi ----------------

void test_ipv4_parse_format() {
    uint32_t v = 0;
    TEST_ASSERT_TRUE(parse_ipv4("192.168.1.10", v));
    TEST_ASSERT_EQUAL_HEX32(0xC0A8010A, v);
    TEST_ASSERT_TRUE(parse_ipv4("0.0.0.0", v));
    TEST_ASSERT_EQUAL_HEX32(0, v);
    TEST_ASSERT_TRUE(parse_ipv4("255.255.255.255", v));
    TEST_ASSERT_EQUAL_HEX32(0xFFFFFFFF, v);
    const char* bad[] = {"", "1.2.3", "1.2.3.4.5", "256.1.1.1", "1.2.3.-4", "01.2.3.4", "1.2.3.4 ", " 1.2.3.4", "1..2.3",
                         "a.b.c.d", "1.2.3.4x", "1234.1.1.1", "1.2.3.", ".1.2.3"};
    for (const char* b : bad) TEST_ASSERT_FALSE_MESSAGE(parse_ipv4(b, v), b);
    TEST_ASSERT_EQUAL_STRING("192.168.1.10", format_ipv4(0xC0A8010A).c_str());
    TEST_ASSERT_EQUAL_STRING("10.0.0.255", format_ipv4(ip("10.0.0.255")).c_str());
}

void test_private_and_masks() {
    TEST_ASSERT_TRUE(is_private(ip("10.1.2.3")));
    TEST_ASSERT_TRUE(is_private(ip("172.16.0.1")));
    TEST_ASSERT_TRUE(is_private(ip("172.31.255.254")));
    TEST_ASSERT_TRUE(is_private(ip("192.168.0.1")));
    TEST_ASSERT_FALSE(is_private(ip("172.15.0.1")));
    TEST_ASSERT_FALSE(is_private(ip("172.32.0.1")));
    TEST_ASSERT_FALSE(is_private(ip("192.169.0.1")));
    TEST_ASSERT_FALSE(is_private(ip("8.8.8.8")));
    TEST_ASSERT_FALSE(is_private(ip("100.64.0.1")));  // CGNAT: non è una rete privata di casa
    TEST_ASSERT_EQUAL(24, prefix_length(ip("255.255.255.0")));
    TEST_ASSERT_EQUAL(16, prefix_length(ip("255.255.0.0")));
    TEST_ASSERT_EQUAL(32, prefix_length(0xFFFFFFFF));
    TEST_ASSERT_EQUAL(-1, prefix_length(0));
    TEST_ASSERT_EQUAL(-1, prefix_length(ip("255.0.255.0")));
    TEST_ASSERT_FALSE(valid_mask(ip("255.255.255.1")));
    TEST_ASSERT_TRUE(valid_hostname("www.esempio.it"));
    TEST_ASSERT_TRUE(valid_hostname("router"));
    TEST_ASSERT_TRUE(valid_hostname("esempio.it."));
    TEST_ASSERT_TRUE(valid_hostname("hp-ufficio.local"));
    TEST_ASSERT_FALSE(valid_hostname(""));
    TEST_ASSERT_FALSE(valid_hostname(".esempio.it"));
    TEST_ASSERT_FALSE(valid_hostname("esempio..it"));
    TEST_ASSERT_FALSE(valid_hostname("-esempio.it"));
    TEST_ASSERT_FALSE(valid_hostname("esempio-.it"));
    TEST_ASSERT_FALSE(valid_hostname("esem pio.it"));
    TEST_ASSERT_FALSE(valid_hostname("caffè.it"));
    TEST_ASSERT_FALSE(valid_hostname(std::string(64, 'a') + ".it"));
    TEST_ASSERT_FALSE(valid_hostname(std::string(254, 'a')));
    TEST_ASSERT_TRUE(valid_mask(ip("128.0.0.0")));
}

void test_scan_targets_slash24() {
    const auto t = scan_targets(ip("192.168.1.23"), ip("255.255.255.0"));
    TEST_ASSERT_EQUAL(253, t.size());  // .1-.254 senza il Polpo
    TEST_ASSERT_EQUAL_HEX32(ip("192.168.1.1"), t.front());
    TEST_ASSERT_EQUAL_HEX32(ip("192.168.1.254"), t.back());
    for (uint32_t v : t) TEST_ASSERT_TRUE(v != ip("192.168.1.23"));
    TEST_ASSERT_FALSE(is_scan_target(ip("192.168.1.23"), ip("255.255.255.0"), ip("192.168.1.0")));
    TEST_ASSERT_FALSE(is_scan_target(ip("192.168.1.23"), ip("255.255.255.0"), ip("192.168.1.255")));
    TEST_ASSERT_FALSE(is_scan_target(ip("192.168.1.23"), ip("255.255.255.0"), ip("192.168.1.23")));
    TEST_ASSERT_TRUE(is_scan_target(ip("192.168.1.23"), ip("255.255.255.0"), ip("192.168.1.40")));
}

void test_scan_targets_bigger_and_smaller_subnets() {
    // sottorete /16: solo il /24 del Polpo, mai di più
    auto t = scan_targets(ip("10.20.30.40"), ip("255.255.0.0"));
    TEST_ASSERT_EQUAL(253, t.size());
    TEST_ASSERT_EQUAL_HEX32(ip("10.20.30.1"), t.front());
    TEST_ASSERT_EQUAL_HEX32(ip("10.20.30.254"), t.back());
    TEST_ASSERT_FALSE(is_scan_target(ip("10.20.30.40"), ip("255.255.0.0"), ip("10.20.31.5")));
    // sottorete /26 (64 indirizzi): solo quella, senza rete e broadcast
    t = scan_targets(ip("192.168.5.70"), ip("255.255.255.192"));
    TEST_ASSERT_EQUAL(61, t.size());  // .65-.126 senza il Polpo
    TEST_ASSERT_EQUAL_HEX32(ip("192.168.5.65"), t.front());
    TEST_ASSERT_EQUAL_HEX32(ip("192.168.5.126"), t.back());
    // /31, /32, maschera rotta, indirizzo pubblico: niente
    TEST_ASSERT_EQUAL(0, scan_targets(ip("192.168.5.70"), ip("255.255.255.254")).size());
    TEST_ASSERT_EQUAL(0, scan_targets(ip("192.168.5.70"), 0xFFFFFFFF).size());
    TEST_ASSERT_EQUAL(0, scan_targets(ip("192.168.5.70"), ip("255.0.255.0")).size());
    TEST_ASSERT_EQUAL(0, scan_targets(ip("85.10.20.30"), ip("255.255.255.0")).size());
    // /30: due indirizzi, uno è il Polpo
    t = scan_targets(ip("172.16.0.1"), ip("255.255.255.252"));
    TEST_ASSERT_EQUAL(1, t.size());
    TEST_ASSERT_EQUAL_HEX32(ip("172.16.0.2"), t[0]);
}

void test_may_discover() {
    TEST_ASSERT_TRUE(may_discover(casa()).ok);
    Verdict v = may_discover(casa(false));
    TEST_ASSERT_FALSE(v.ok);
    TEST_ASSERT_NOT_NULL(std::strstr(v.reason.c_str(), "non è salvata come tua"));
    NetState off;
    v = may_discover(off);
    TEST_ASSERT_FALSE(v.ok);
    TEST_ASSERT_NOT_NULL(std::strstr(v.reason.c_str(), "non è collegato"));
    NetState pub = casa();
    pub.ip = ip("85.10.20.30");
    v = may_discover(pub);
    TEST_ASSERT_FALSE(v.ok);
    TEST_ASSERT_NOT_NULL(std::strstr(v.reason.c_str(), "non è privato"));
    NetState rotta = casa();
    rotta.mask = ip("255.0.255.0");
    TEST_ASSERT_FALSE(may_discover(rotta).ok);
}

void test_may_scan_ports() {
    TEST_ASSERT_TRUE(may_scan_ports(casa(), ip("192.168.1.40")).ok);
    Verdict v = may_scan_ports(casa(), ip("8.8.8.8"));
    TEST_ASSERT_FALSE(v.ok);
    TEST_ASSERT_NOT_NULL(std::strstr(v.reason.c_str(), "pubblico"));
    v = may_scan_ports(casa(), ip("192.168.1.23"));
    TEST_ASSERT_FALSE(v.ok);
    TEST_ASSERT_NOT_NULL(std::strstr(v.reason.c_str(), "il Polpo stesso"));
    v = may_scan_ports(casa(), ip("192.168.2.40"));
    TEST_ASSERT_FALSE(v.ok);
    TEST_ASSERT_NOT_NULL(std::strstr(v.reason.c_str(), "fuori dalla parte di rete permessa (192.168.1.1 - 192.168.1.254)"));
    v = may_scan_ports(casa(), ip("192.168.1.255"));
    TEST_ASSERT_FALSE(v.ok);
    v = may_scan_ports(casa(false), ip("192.168.1.40"));
    TEST_ASSERT_FALSE(v.ok);
    TEST_ASSERT_NOT_NULL(std::strstr(v.reason.c_str(), "non è salvata come tua"));
}

// ---------------- porte ----------------

void test_common_ports() {
    const uint16_t expected[] = {21, 22, 23, 25, 53, 80, 110, 139, 143, 443, 445, 515, 548, 554, 631, 1883, 3389, 8080, 8443, 9100};
    const CommonPort* p = common_ports();
    for (size_t i = 0; i < kCommonPortCount; ++i) {
        TEST_ASSERT_EQUAL_UINT16(expected[i], p[i].port);
        TEST_ASSERT_TRUE(std::strlen(p[i].service) > 0);
        TEST_ASSERT_TRUE(std::strlen(p[i].description) > 0);
    }
    TEST_ASSERT_EQUAL_STRING("ipp", find_port(631)->service);
    TEST_ASSERT_EQUAL_STRING("jetdirect", find_port(9100)->service);
    TEST_ASSERT_NULL(find_port(8081));
}

void test_port_scan_pacing() {
    PortScan s;
    TEST_ASSERT_EQUAL(-1, s.next(0));  // non è partita
    s.start(1000);
    TEST_ASSERT_EQUAL(0, s.next(1000));  // la prima subito
    TEST_ASSERT_EQUAL(-1, s.next(1000));  // una sola alla volta
    TEST_ASSERT_FALSE(s.timed_out(1299));
    s.result(false);                       // chiusa in fretta (rifiutata)
    TEST_ASSERT_EQUAL(-1, s.next(1100));   // ma la seconda aspetta il suo turno: 300 ms dopo la prima
    TEST_ASSERT_EQUAL(1, s.next(1300));
    TEST_ASSERT_TRUE(s.timed_out(1600));   // nessuna risposta in 300 ms: vale chiusa
    s.result(false);
    TEST_ASSERT_EQUAL(2, s.next(1600));
    s.result(true);  // 23 aperta
    uint32_t t = 1900;
    int n = 3;
    while (!s.done()) {
        const int i = s.next(t);
        if (i >= 0) {
            TEST_ASSERT_EQUAL(n++, i);
            s.result(i == 5 || i == 14);  // 80 e 631
        }
        t += 50;
        TEST_ASSERT_TRUE(t < 20000);
    }
    TEST_ASSERT_EQUAL(20, s.tested());
    TEST_ASSERT_EQUAL(3, s.open_ports().size());
    TEST_ASSERT_EQUAL_UINT16(23, s.open_ports()[0]);
    TEST_ASSERT_EQUAL_UINT16(80, s.open_ports()[1]);
    TEST_ASSERT_EQUAL_UINT16(631, s.open_ports()[2]);
    TEST_ASSERT_TRUE(t >= 1000 + 19 * kPortSlotMs);  // almeno 300 ms per porta
}

// ---------------- mDNS ----------------

void test_mdns_query() {
    const Bytes q = mdns_query(0);
    TEST_ASSERT_TRUE(q.size() > 12);
    TEST_ASSERT_EQUAL(0, q[2]);  // domanda
    TEST_ASSERT_EQUAL(mdns_services().size(), static_cast<size_t>((q[4] << 8) | q[5]));
    // la prima domanda: _ipp._tcp.local PTR IN
    const uint8_t first[] = {4, '_', 'i', 'p', 'p', 4, '_', 't', 'c', 'p', 5, 'l', 'o', 'c', 'a', 'l', 0, 0, 12, 0, 1};
    TEST_ASSERT_EQUAL_MEMORY(first, q.data() + 12, sizeof first);
    // la domanda si rilegge come un messaggio DNS ben formato (con il bit di risposta acceso)
    Bytes r = q;
    r[2] = 0x84;
    MdnsRecords rec;
    TEST_ASSERT_TRUE(mdns_parse(r.data(), r.size(), rec));
    TEST_ASSERT_EQUAL(0, rec.ptr.size());
    TEST_ASSERT_FALSE(mdns_parse(q.data(), q.size(), rec));  // una domanda non è una risposta
}

void test_mdns_parse_printer() {
    const Bytes b = printer_reply();
    MdnsRecords r;
    TEST_ASSERT_TRUE(mdns_parse(b.data(), b.size(), r));
    TEST_ASSERT_EQUAL(1, r.ptr.size());
    TEST_ASSERT_EQUAL(4, r.ptr[0].instance.size());
    TEST_ASSERT_EQUAL_STRING("Stampante ufficio", r.ptr[0].instance[0].c_str());
    TEST_ASSERT_EQUAL_STRING("_ipp", r.ptr[0].instance[1].c_str());
    TEST_ASSERT_EQUAL(1, r.srv.size());
    TEST_ASSERT_EQUAL_UINT16(631, r.srv[0].port);
    TEST_ASSERT_EQUAL_STRING("hp-ufficio", r.srv[0].target[0].c_str());
    TEST_ASSERT_TRUE(dns_name_equal(r.srv[0].instance, r.ptr[0].instance));
    TEST_ASSERT_EQUAL(1, r.a.size());
    TEST_ASSERT_EQUAL_HEX32(ip("192.168.1.40"), r.a[0].ip);
    TEST_ASSERT_EQUAL(0, r.txt.size());  // TXT senza fn=

    DeviceList list(ip("192.168.1.23"), ip("255.255.255.0"));
    list.add_mdns(r, ip("192.168.1.40"));
    TEST_ASSERT_EQUAL(1, list.size());
    TEST_ASSERT_EQUAL_STRING("Stampante ufficio", list.devices()[0].name.c_str());
    TEST_ASSERT_EQUAL(1, list.devices()[0].services.size());
    TEST_ASSERT_EQUAL_STRING("stampante", list.devices()[0].services[0].c_str());
}

void test_mdns_parse_chromecast_friendly_name() {
    const Bytes b = chromecast_reply();
    MdnsRecords r;
    TEST_ASSERT_TRUE(mdns_parse(b.data(), b.size(), r));
    TEST_ASSERT_EQUAL(1, r.txt.size());
    TEST_ASSERT_EQUAL_STRING("TV Soggiorno", r.txt[0].friendly.c_str());
    DeviceList list(ip("192.168.1.23"), ip("255.255.255.0"));
    const uint8_t mac[6] = {0xF4, 0xF5, 0xD8, 0x01, 0x02, 0x03};
    list.add_arp(ip("192.168.1.51"), mac);
    list.add_mdns(r, ip("192.168.1.51"));
    TEST_ASSERT_EQUAL(1, list.size());
    TEST_ASSERT_EQUAL_STRING("TV Soggiorno", list.devices()[0].name.c_str());
    TEST_ASSERT_EQUAL_STRING("F4:F5:D8:01:02:03", list.devices()[0].mac.c_str());
    TEST_ASSERT_EQUAL_STRING("chromecast", list.devices()[0].services[0].c_str());
}

void test_mdns_compression_loops_and_garbage() {
    // un puntatore che punta a sé stesso: nessun giro infinito
    Bytes b;
    header(b, 0, 1);
    const size_t at = b.size();
    b.push_back(0xC0);
    b.push_back(static_cast<uint8_t>(at));
    record(b, 1, {192, 168, 1, 9});
    MdnsRecords r;
    TEST_ASSERT_FALSE(mdns_parse(b.data(), b.size(), r));
    // lunghezze che escono dal pacchetto
    Bytes c;
    header(c, 0, 1);
    c.push_back(40);
    c.push_back('x');
    TEST_ASSERT_FALSE(mdns_parse(c.data(), c.size(), r));
    TEST_ASSERT_FALSE(mdns_parse(nullptr, 0, r));
    TEST_ASSERT_FALSE(mdns_parse(c.data(), 5, r));
    // caratteri di controllo e UTF-8 rotto nelle etichette: diventano «?»
    Bytes d;
    header(d, 0, 1);
    name(d, {std::string("a\x01\xff", 3), "local"});
    record(d, 1, {192, 168, 1, 9});
    TEST_ASSERT_TRUE(mdns_parse(d.data(), d.size(), r));
    TEST_ASSERT_EQUAL_STRING("a??", r.a[0].host[0].c_str());
}

void test_mdns_raop_and_outside_addresses() {
    MdnsRecords r;
    MdnsRecords::Ptr p;
    p.service = {"_raop", "_tcp", "local"};
    p.instance = {"A1B2C3D4E5F6@Cucina", "_raop", "_tcp", "local"};
    r.ptr.push_back(p);
    MdnsRecords::A far;
    far.host = {"altrove", "local"};
    far.ip = ip("192.168.7.7");  // fuori dal /24 del Polpo: ignorato
    r.a.push_back(far);
    MdnsRecords::A pub;
    pub.host = {"pubblico", "local"};
    pub.ip = ip("8.8.8.8");
    r.a.push_back(pub);
    DeviceList list(ip("192.168.1.23"), ip("255.255.255.0"));
    list.add_mdns(r, ip("192.168.1.60"));
    TEST_ASSERT_EQUAL(1, list.size());
    TEST_ASSERT_EQUAL_HEX32(ip("192.168.1.60"), list.devices()[0].ip);
    TEST_ASSERT_EQUAL_STRING("Cucina", list.devices()[0].name.c_str());
    TEST_ASSERT_EQUAL_STRING("airplay", list.devices()[0].services[0].c_str());
    // un servizio che non è tra quelli chiesti: ignorato
    MdnsRecords other;
    MdnsRecords::Ptr q;
    q.service = {"_strano", "_tcp", "local"};
    q.instance = {"X", "_strano", "_tcp", "local"};
    other.ptr.push_back(q);
    list.add_mdns(other, ip("192.168.1.61"));
    TEST_ASSERT_EQUAL(1, list.size());
}

// ---------------- SSDP ----------------

void test_ssdp() {
    const std::string q = ssdp_query();
    TEST_ASSERT_EQUAL(0, q.find("M-SEARCH * HTTP/1.1\r\n"));
    TEST_ASSERT_NOT_EQUAL(std::string::npos, q.find("ST: ssdp:all\r\n"));
    TEST_ASSERT_NOT_EQUAL(std::string::npos, q.find("MAN: \"ssdp:discover\"\r\n"));
    TEST_ASSERT_EQUAL(q.size() - 4, q.rfind("\r\n\r\n"));

    const std::string reply =
        "HTTP/1.1 200 OK\r\nCACHE-CONTROL: max-age=1800\r\nLOCATION: http://192.168.1.1:5000/desc.xml\r\n"
        "server:   Linux/4.9 UPnP/1.0 MiniUPnPd/2.1  \r\nST: urn:schemas-upnp-org:device:InternetGatewayDevice:1\r\n"
        "USN: uuid:1234::urn:schemas-upnp-org:device:InternetGatewayDevice:1\r\n\r\nCorpo ignorato";
    SsdpReply r;
    TEST_ASSERT_TRUE(ssdp_parse(reply.data(), reply.size(), r));
    TEST_ASSERT_EQUAL_STRING("Linux/4.9 UPnP/1.0 MiniUPnPd/2.1", r.server.c_str());
    TEST_ASSERT_EQUAL_STRING("urn:schemas-upnp-org:device:InternetGatewayDevice:1", r.st.c_str());
    TEST_ASSERT_EQUAL_STRING("uuid:1234::urn:schemas-upnp-org:device:InternetGatewayDevice:1", r.usn.c_str());

    DeviceList list(ip("192.168.1.23"), ip("255.255.255.0"));
    list.add_ssdp(r, ip("192.168.1.1"));
    list.add_ssdp(r, ip("1.1.1.1"));  // fuori: ignorato
    TEST_ASSERT_EQUAL(1, list.size());
    TEST_ASSERT_EQUAL_STRING("Linux/4.9 UPnP/1.0 MiniUPnPd/2.1", list.devices()[0].name.c_str());
    TEST_ASSERT_EQUAL(2, list.devices()[0].services.size());
    TEST_ASSERT_EQUAL_STRING("router", list.devices()[0].services[1].c_str());

    const char* bad[] = {"NOTIFY * HTTP/1.1\r\nSERVER: x\r\n\r\n", "HTTP/1.1 404 Not Found\r\n\r\n", "", "HTTP"};
    for (const char* b : bad) TEST_ASSERT_FALSE_MESSAGE(ssdp_parse(b, std::strlen(b), r), b);
    // intestazioni troppo lunghe e caratteri di controllo
    std::string lungo = "HTTP/1.1 200 OK\nSERVER: " + std::string(300, 'x') + "\x01\nST: a\n";
    TEST_ASSERT_TRUE(ssdp_parse(lungo.data(), lungo.size(), r));
    TEST_ASSERT_EQUAL(96, r.server.size());
    TEST_ASSERT_EQUAL_STRING("a", r.st.c_str());
}

// ---------------- elenco ----------------

void test_device_list_order_limits_names() {
    DeviceList list(ip("10.0.0.5"), ip("255.255.255.0"));
    const uint8_t mac[6] = {0xAA, 0xBB, 0xCC, 0x00, 0x11, 0x22};
    for (int i = 254; i >= 1; --i) list.add_arp(ip("10.0.0.0") + static_cast<uint32_t>(i), mac);
    TEST_ASSERT_EQUAL(kMaxDevices, list.size());
    for (size_t i = 1; i < list.size(); ++i) TEST_ASSERT_TRUE(list.devices()[i - 1].ip < list.devices()[i].ip);
    list.add_arp(ip("10.0.0.5"), mac);  // il Polpo stesso: mai
    for (const auto& d : list.devices()) TEST_ASSERT_TRUE(d.ip != ip("10.0.0.5"));

    DeviceList l2(ip("10.0.0.5"), ip("255.255.255.0"));
    l2.add_arp(ip("10.0.0.1"), mac);
    l2.mark_gateway(ip("10.0.0.1"));
    TEST_ASSERT_EQUAL_STRING("router", l2.devices()[0].name.c_str());
    SsdpReply s;
    s.server = "FRITZ!Box UPnP/1.0";
    l2.add_ssdp(s, ip("10.0.0.1"));  // il nome dell'SSDP non vince su «router»
    TEST_ASSERT_EQUAL_STRING("router", l2.devices()[0].name.c_str());
    TEST_ASSERT_EQUAL(2, l2.devices()[0].services.size());  // router, upnp (senza doppioni)
}

void test_parsers_survive_random_bytes() {
    std::mt19937 rng(20261130);
    MdnsRecords r;
    SsdpReply s;
    DeviceList list(ip("192.168.1.23"), ip("255.255.255.0"));
    const Bytes good = chromecast_reply();
    for (int round = 0; round < 4000; ++round) {
        Bytes b;
        if (round % 2 == 0) {  // byte a caso
            b.resize(rng() % 600);
            for (auto& x : b) x = static_cast<uint8_t>(rng());
            if (b.size() > 3) b[2] |= 0x80;
        } else {  // una risposta vera con qualche byte cambiato o tagliata
            b = good;
            for (int k = 0; k < 4; ++k) b[rng() % b.size()] = static_cast<uint8_t>(rng());
            b.resize(rng() % (b.size() + 1));
        }
        if (mdns_parse(b.data(), b.size(), r)) list.add_mdns(r, ip("192.168.1.51"));
        if (ssdp_parse(reinterpret_cast<const char*>(b.data()), b.size(), s)) list.add_ssdp(s, ip("192.168.1.52"));
    }
    TEST_ASSERT_TRUE(list.size() <= kMaxDevices);
}

// ---------------- ping, Cercatore, motivi ----------------

void test_ping_stats() {
    PingStats s = ping_stats({12, 15, -1, 9, 20});
    TEST_ASSERT_EQUAL(5, s.sent);
    TEST_ASSERT_EQUAL(4, s.received);
    TEST_ASSERT_EQUAL(1, s.lost);
    TEST_ASSERT_EQUAL(9, s.min);
    TEST_ASSERT_EQUAL(14, s.avg);  // 56 / 4
    TEST_ASSERT_EQUAL(20, s.max);
    s = ping_stats({1, 2});
    TEST_ASSERT_EQUAL(2, s.avg);  // 1,5 arrotondato
    s = ping_stats({-1, -1});
    TEST_ASSERT_EQUAL(2, s.lost);
    TEST_ASSERT_EQUAL(-1, s.min);
    TEST_ASSERT_EQUAL(-1, s.avg);
    TEST_ASSERT_EQUAL(-1, s.max);
    s = ping_stats({});
    TEST_ASSERT_EQUAL(0, s.sent);
}

void test_finder_beep() {
    TEST_ASSERT_EQUAL(0, signal_percent(-100));
    TEST_ASSERT_EQUAL(100, signal_percent(-20));
    TEST_ASSERT_EQUAL(50, signal_percent(-65));
    const Beep far = finder_beep(-95), mid = finder_beep(-65), near = finder_beep(-35);
    TEST_ASSERT_EQUAL(1500, far.interval_ms);
    TEST_ASSERT_EQUAL(70, near.interval_ms);
    TEST_ASSERT_TRUE(mid.interval_ms < far.interval_ms && mid.interval_ms > near.interval_ms);
    TEST_ASSERT_TRUE(near.hz > far.hz && near.volume > far.volume);
    for (int r = -110; r <= 0; ++r) {  // più forte = mai più lento
        TEST_ASSERT_TRUE(finder_beep(r + 1).interval_ms <= finder_beep(r).interval_ms);
    }
}

void test_disconnect_reasons() {
    TEST_ASSERT_EQUAL_STRING("password sbagliata", disconnect_reason(202));
    TEST_ASSERT_EQUAL_STRING("password sbagliata", disconnect_reason(15));
    TEST_ASSERT_EQUAL_STRING("rete assente: il Polpo non la vede", disconnect_reason(201));
    TEST_ASSERT_EQUAL_STRING("collegamento non riuscito", disconnect_reason(99));
}

// ---------------- reti salvate ----------------

void test_saved_validation() {
    TEST_ASSERT_NULL(check_ssid("Casa-Bianchi"));
    TEST_ASSERT_NULL(check_ssid(std::string(32, 'a')));
    TEST_ASSERT_NULL(check_ssid("Caffè"));
    TEST_ASSERT_NOT_NULL(check_ssid(""));
    TEST_ASSERT_NOT_NULL(check_ssid(std::string(33, 'a')));
    TEST_ASSERT_NOT_NULL(check_ssid("a\nb"));
    TEST_ASSERT_NOT_NULL(check_ssid(std::string("a\0b", 3)));
    TEST_ASSERT_NOT_NULL(check_ssid("\xff\xfe"));
    TEST_ASSERT_NULL(check_password(""));
    TEST_ASSERT_NULL(check_password("12345678"));
    TEST_ASSERT_NULL(check_password(std::string(63, 'x')));
    TEST_ASSERT_NOT_NULL(check_password("1234567"));
    TEST_ASSERT_NOT_NULL(check_password(std::string(64, 'x')));
    TEST_ASSERT_NOT_NULL(check_password("passwordè"));
    TEST_ASSERT_NOT_NULL(check_password("pass\tword"));
}

void test_saved_encode_decode() {
    SavedNetwork n;
    n.ssid = "Casa;1;2";  // i separatori nel nome non confondono: conta la lunghezza
    n.password = "segreta;123";
    n.mine = true;
    const std::string e = encode_saved(n);
    TEST_ASSERT_EQUAL_STRING("1;1;8;Casa;1;2segreta;123", e.c_str());
    SavedNetwork back;
    TEST_ASSERT_TRUE(decode_saved(e, back));
    TEST_ASSERT_EQUAL_STRING(n.ssid.c_str(), back.ssid.c_str());
    TEST_ASSERT_EQUAL_STRING(n.password.c_str(), back.password.c_str());
    TEST_ASSERT_TRUE(back.mine);
    SavedNetwork open;
    open.ssid = "Bar";
    TEST_ASSERT_TRUE(decode_saved(encode_saved(open), back));
    TEST_ASSERT_TRUE(back.password.empty());
    TEST_ASSERT_FALSE(back.mine);
    const char* bad[] = {"", "2;1;3;abc", "1;x;3;abc", "1;1;0;", "1;1;33;" "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", "1;1;9;abc",
                         "1;1;3;abcshort", "1;1;;abc", "1;1;3abc"};
    for (const char* b : bad) TEST_ASSERT_FALSE_MESSAGE(decode_saved(b, back), b);
    // byte a caso: mai un crash
    std::mt19937 rng(7);
    for (int i = 0; i < 2000; ++i) {
        std::string s = "1;" + std::string(1, static_cast<char>('0' + rng() % 2)) + ";";
        const size_t n2 = rng() % 70;
        for (size_t k = 0; k < n2; ++k) s.push_back(static_cast<char>(rng()));
        decode_saved(s, back);
    }
}

void test_saved_list() {
    SavedList l;
    for (int i = 0; i < 8; ++i) {
        SavedNetwork n;
        n.ssid = "rete" + std::to_string(i);
        TEST_ASSERT_TRUE(l.put(n) == SavedList::Put::Added);
    }
    SavedNetwork extra;
    extra.ssid = "nona";
    TEST_ASSERT_TRUE(l.put(extra) == SavedList::Put::Full);
    SavedNetwork upd;
    upd.ssid = "rete3";
    upd.password = "nuovapassword";
    upd.mine = true;
    TEST_ASSERT_TRUE(l.put(upd) == SavedList::Put::Updated);
    TEST_ASSERT_TRUE(l.find("rete3")->mine);
    SavedNetwork invalid;
    invalid.ssid = "x";
    invalid.password = "corta";
    TEST_ASSERT_TRUE(l.put(invalid) == SavedList::Put::Invalid);
    TEST_ASSERT_TRUE(l.forget("rete0"));
    TEST_ASSERT_FALSE(l.forget("rete0"));
    TEST_ASSERT_NULL(l.find("rete0"));
    TEST_ASSERT_TRUE(l.put(extra) == SavedList::Put::Added);
    TEST_ASSERT_EQUAL(8, l.all().size());
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_ipv4_parse_format);
    RUN_TEST(test_private_and_masks);
    RUN_TEST(test_scan_targets_slash24);
    RUN_TEST(test_scan_targets_bigger_and_smaller_subnets);
    RUN_TEST(test_may_discover);
    RUN_TEST(test_may_scan_ports);
    RUN_TEST(test_common_ports);
    RUN_TEST(test_port_scan_pacing);
    RUN_TEST(test_mdns_query);
    RUN_TEST(test_mdns_parse_printer);
    RUN_TEST(test_mdns_parse_chromecast_friendly_name);
    RUN_TEST(test_mdns_compression_loops_and_garbage);
    RUN_TEST(test_mdns_raop_and_outside_addresses);
    RUN_TEST(test_ssdp);
    RUN_TEST(test_device_list_order_limits_names);
    RUN_TEST(test_parsers_survive_random_bytes);
    RUN_TEST(test_ping_stats);
    RUN_TEST(test_finder_beep);
    RUN_TEST(test_disconnect_reasons);
    RUN_TEST(test_saved_validation);
    RUN_TEST(test_saved_encode_decode);
    RUN_TEST(test_saved_list);
    return UNITY_END();
}
