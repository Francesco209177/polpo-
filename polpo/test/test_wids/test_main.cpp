// Test della Sentinella Wi-Fi (parte pura): lettura delle trame di gestione 802.11, allarmi, JSON di Polpo Link,
// "mie reti" e registro. Le trame sono costruite a mano, byte per byte, come le vede la radio.
#include <unity.h>

#include <array>
#include <cstring>
#include <string>
#include <vector>

#include "polpo/wids/frame.h"
#include "polpo/wids/sentinella.h"

using namespace polpo::wids;

void setUp() {}
void tearDown() {}

namespace {

using Mac = std::array<uint8_t, 6>;
const Mac kAp = {0xA4, 0x91, 0xB1, 0x2C, 0x10, 0x5E};
const Mac kAp2 = {0xA4, 0x91, 0xB1, 0x2C, 0x10, 0x6E};
const Mac kEvil = {0xDE, 0xAD, 0xBE, 0xEF, 0x00, 0x01};
const Mac kPhone = {0x66, 0x55, 0x44, 0x33, 0x22, 0x11};  // il telefono di una persona: non deve finire da nessuna parte
const Mac kAll = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

enum class Sec { Open, Wep, Wpa, Wpa2, Wpa3, Transition, WpaWpa2, Enterprise, Owe };

using Bytes = std::vector<uint8_t>;

void put(Bytes& f, const Mac& m) { f.insert(f.end(), m.begin(), m.end()); }

Bytes header(uint8_t fc0, uint8_t flags, const Mac& a1, const Mac& a2, const Mac& a3) {
    Bytes f = {fc0, flags, 0x3A, 0x01};
    put(f, a1);
    put(f, a2);
    put(f, a3);
    f.push_back(0x10);
    f.push_back(0x00);
    return f;
}

void ie(Bytes& f, uint8_t id, const Bytes& body) {
    f.push_back(id);
    f.push_back(static_cast<uint8_t>(body.size()));
    f.insert(f.end(), body.begin(), body.end());
}

Bytes rsn(const Bytes& akms) {
    Bytes r = {0x01, 0x00, 0x00, 0x0F, 0xAC, 0x04, 0x01, 0x00, 0x00, 0x0F, 0xAC, 0x04};
    r.push_back(static_cast<uint8_t>(akms.size()));
    r.push_back(0x00);
    for (uint8_t a : akms) r.insert(r.end(), {0x00, 0x0F, 0xAC, a});
    r.insert(r.end(), {0x00, 0x00});
    return r;
}

// Beacon (sottotipo 8) o probe response (5). La probe response va al telefono che ha chiesto: indirizzo 1 = telefono.
Bytes beacon(const std::string& ssid, const Mac& bssid, Sec sec, uint8_t subtype = 8, uint8_t channel = 6) {
    Bytes f = header(static_cast<uint8_t>(subtype << 4), 0, subtype == 5 ? kPhone : kAll, bssid, bssid);
    f.insert(f.end(), 8, 0x00);  // marca temporale
    f.insert(f.end(), {0x64, 0x00});
    f.insert(f.end(), {static_cast<uint8_t>(sec == Sec::Open ? 0x01 : 0x11), 0x04});
    ie(f, 0, Bytes(ssid.begin(), ssid.end()));
    ie(f, 1, {0x82, 0x84, 0x8B, 0x96, 0x0C, 0x12, 0x18, 0x24});
    ie(f, 3, {channel});
    switch (sec) {
        case Sec::Wpa: ie(f, 221, {0x00, 0x50, 0xF2, 0x01, 0x01, 0x00, 0x00, 0x50, 0xF2, 0x02}); break;
        case Sec::Wpa2: ie(f, 48, rsn({2})); break;
        case Sec::Wpa3: ie(f, 48, rsn({8})); break;
        case Sec::Transition: ie(f, 48, rsn({2, 8})); break;
        case Sec::WpaWpa2:
            ie(f, 48, rsn({2}));
            ie(f, 221, {0x00, 0x50, 0xF2, 0x01, 0x01, 0x00});
            break;
        case Sec::Enterprise: ie(f, 48, rsn({1})); break;
        case Sec::Owe: ie(f, 48, rsn({18})); break;
        default: break;
    }
    ie(f, 221, {0x00, 0x50, 0xF2, 0x02, 0x01, 0x01});  // WMM: un elemento del produttore che non c'entra
    return f;
}

Bytes deauth(const Mac& bssid, bool disassoc = false, uint8_t flags = 0) {
    // Dall'"AP" (vero o falso) al telefono: indirizzo 1 = telefono, 2 e 3 = BSSID
    Bytes f = header(disassoc ? 0xA0 : 0xC0, flags, kPhone, bssid, bssid);
    f.insert(f.end(), {0x07, 0x00});
    return f;
}

Bytes probe_request(const std::string& ssid) {
    Bytes f = header(0x40, 0, kAll, kPhone, kAll);
    ie(f, 0, Bytes(ssid.begin(), ssid.end()));
    ie(f, 1, {0x82, 0x84, 0x8B, 0x96});
    return f;
}

Bytes data_frame() {
    Bytes f = header(0x08, 0x01, kAp, kPhone, kAp);  // tipo dati, verso il sistema di distribuzione
    f.insert(f.end(), {0xAA, 0xAA, 0x03, 0x00, 0x00, 0x00, 0x88, 0x8E, 0x02, 0x03});  // sembra un EAPOL
    return f;
}

MgmtFrame parse_ok(const Bytes& f) {
    MgmtFrame m;
    TEST_ASSERT_TRUE(parse_mgmt(f.data(), f.size(), m));
    return m;
}

bool contains(const void* hay, size_t n, const Mac& needle) {
    const uint8_t* h = static_cast<const uint8_t*>(hay);
    for (size_t i = 0; i + 6 <= n; ++i)
        if (std::memcmp(h + i, needle.data(), 6) == 0) return true;
    return false;
}

Bssid B(const Mac& m) { return Bssid(m); }

std::vector<Alarm> beacon_at(Sentinella& s, const std::string& ssid, const Mac& b, Sec sec, uint32_t ms, int8_t rssi = -50,
                             uint8_t ch = 6) {
    const Bytes f = beacon(ssid, b, sec, 8, ch);
    return s.feed_raw(f.data(), f.size(), rssi, ch, ms);
}

std::vector<Alarm> deauth_at(Sentinella& s, const Mac& b, uint32_t ms, bool disassoc = false) {
    const Bytes f = deauth(b, disassoc);
    return s.feed_raw(f.data(), f.size(), -40, 6, ms);
}

Mac fake(uint32_t i) { return {0x02, 0xF1, 0x00, static_cast<uint8_t>(i >> 16), static_cast<uint8_t>(i >> 8), static_cast<uint8_t>(i)}; }

std::string state_text(const Sentinella& s) {
    JsonDocument d;
    state_to_json(&s, true, 6, d);
    std::string out;
    serializeJson(d, out);
    return out;
}

}  // namespace

// ---------------- lettura delle trame ----------------

void test_beacon_security() {
    struct Case {
        Sec sec;
        Auth want;
    } cases[] = {
        {Sec::Open, Auth::Open},       {Sec::Wep, Auth::Wep},           {Sec::Wpa, Auth::Wpa},
        {Sec::Wpa2, Auth::Wpa2},       {Sec::Wpa3, Auth::Wpa3},         {Sec::Transition, Auth::Wpa2},
        {Sec::WpaWpa2, Auth::Wpa2},    {Sec::Enterprise, Auth::Wpa2},   {Sec::Owe, Auth::Wpa3},
    };
    for (const auto& c : cases) {
        const MgmtFrame m = parse_ok(beacon("Casa-Bianchi", kAp, c.sec));
        TEST_ASSERT_EQUAL(static_cast<int>(FrameKind::Beacon), static_cast<int>(m.kind));
        TEST_ASSERT_EQUAL_STRING("Casa-Bianchi", m.ssid);
        TEST_ASSERT_EQUAL_UINT8_ARRAY(kAp.data(), m.bssid, 6);
        TEST_ASSERT_EQUAL_STRING(auth_name(c.want), auth_name(m.auth));
    }
    TEST_ASSERT_EQUAL_STRING("open", auth_name(Auth::Open));
    TEST_ASSERT_EQUAL_STRING("unknown", auth_name(Auth::Unknown));
}

void test_hidden_and_odd_ssid() {
    TEST_ASSERT_EQUAL_STRING("", parse_ok(beacon("", kAp, Sec::Wpa2)).ssid);
    TEST_ASSERT_EQUAL_STRING("", parse_ok(beacon(std::string(8, '\0'), kAp, Sec::Wpa2)).ssid);  // nascosta con zeri
    TEST_ASSERT_EQUAL_STRING("Caffè ☕", parse_ok(beacon("Caffè ☕", kAp, Sec::Open)).ssid);
    // byte non UTF-8 e caratteri di controllo diventano "?"
    TEST_ASSERT_EQUAL_STRING("a?b?c?", parse_ok(beacon(std::string("a\xFF" "b\x01" "c\xC3", 6), kAp, Sec::Open)).ssid);
    TEST_ASSERT_EQUAL_STRING(std::string(32, 'x').c_str(), parse_ok(beacon(std::string(32, 'x'), kAp, Sec::Open)).ssid);
    MgmtFrame m;
    const Bytes long_ssid = beacon(std::string(33, 'x'), kAp, Sec::Open);
    TEST_ASSERT_FALSE(parse_mgmt(long_ssid.data(), long_ssid.size(), m));
}

void test_probe_response() {
    const MgmtFrame m = parse_ok(beacon("Ufficio", kAp2, Sec::Wpa3, 5));
    TEST_ASSERT_EQUAL(static_cast<int>(FrameKind::ProbeResponse), static_cast<int>(m.kind));
    TEST_ASSERT_EQUAL_STRING("Ufficio", m.ssid);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(kAp2.data(), m.bssid, 6);
    TEST_ASSERT_EQUAL_STRING("wpa3", auth_name(m.auth));
}

void test_deauth_and_disassoc() {
    MgmtFrame m = parse_ok(deauth(kAp));
    TEST_ASSERT_EQUAL(static_cast<int>(FrameKind::Deauth), static_cast<int>(m.kind));
    TEST_ASSERT_EQUAL_UINT8_ARRAY(kAp.data(), m.bssid, 6);
    TEST_ASSERT_EQUAL_STRING("", m.ssid);
    m = parse_ok(deauth(kAp, true));
    TEST_ASSERT_EQUAL(static_cast<int>(FrameKind::Disassoc), static_cast<int>(m.kind));
    m = parse_ok(deauth(kAp, false, 0x40));  // protetta (802.11w): si conta lo stesso
    TEST_ASSERT_EQUAL(static_cast<int>(FrameKind::Deauth), static_cast<int>(m.kind));
    Bytes no_reason = deauth(kAp);
    no_reason.resize(24);
    TEST_ASSERT_EQUAL(static_cast<int>(FrameKind::Deauth), static_cast<int>(parse_ok(no_reason).kind));
}

void test_ignored_frames() {
    MgmtFrame m;
    const Bytes probe = probe_request("Casa-Bianchi");
    TEST_ASSERT_FALSE(wanted(probe.data(), probe.size()));
    TEST_ASSERT_FALSE(parse_mgmt(probe.data(), probe.size(), m));
    const Bytes data = data_frame();
    TEST_ASSERT_FALSE(wanted(data.data(), data.size()));
    TEST_ASSERT_FALSE(parse_mgmt(data.data(), data.size(), m));
    // associazione, autenticazione, azioni, trame di controllo: niente
    for (uint8_t fc0 : {0x00, 0x10, 0x20, 0x30, 0x90, 0xB0, 0xD0, 0xE0, 0xB4, 0xC4, 0xD4}) {
        Bytes f = header(fc0, 0, kAp, kPhone, kAp);
        f.insert(f.end(), 20, 0x00);
        TEST_ASSERT_FALSE_MESSAGE(parse_mgmt(f.data(), f.size(), m), "sottotipo che va ignorato");
    }
    Bytes v1 = beacon("x", kAp, Sec::Open);
    v1[0] |= 0x01;  // versione del protocollo diversa da 0
    TEST_ASSERT_FALSE(parse_mgmt(v1.data(), v1.size(), m));
    Bytes ds = beacon("x", kAp, Sec::Open);
    ds[1] = 0x02;  // "dal sistema di distribuzione": non è una trama di gestione vera
    TEST_ASSERT_FALSE(parse_mgmt(ds.data(), ds.size(), m));
    TEST_ASSERT_FALSE(parse_mgmt(nullptr, 0, m));
}

void test_short_and_garbled() {
    MgmtFrame m;
    const Bytes b = beacon("Casa", kAp, Sec::Wpa2);
    for (size_t n = 0; n < 36; ++n) TEST_ASSERT_FALSE(parse_mgmt(b.data(), n, m));  // fino ai campi fissi compresi
    // nome troncato: scartata
    Bytes cut = header(0x80, 0, kAll, kAp, kAp);
    cut.insert(cut.end(), 12, 0x00);
    cut.insert(cut.end(), {0x00, 0x10, 'C', 'a'});
    TEST_ASSERT_FALSE(parse_mgmt(cut.data(), cut.size(), m));
    // RSN rovinato (versione 2): sicurezza sconosciuta
    Bytes bad_rsn = beacon("Casa", kAp, Sec::Open);
    bad_rsn[34] = 0x11;
    ie(bad_rsn, 48, {0x02, 0x00, 0x00, 0x0F, 0xAC, 0x04});
    TEST_ASSERT_EQUAL_STRING("unknown", auth_name(parse_ok(bad_rsn).auth));
    // RSN con l'elenco delle AKM più corto di quanto dichiarato
    Bytes short_rsn = beacon("Casa", kAp, Sec::Open);
    short_rsn[34] = 0x11;
    ie(short_rsn, 48, {0x01, 0x00, 0x00, 0x0F, 0xAC, 0x04, 0x01, 0x00, 0x00, 0x0F, 0xAC, 0x04, 0x05, 0x00, 0x00, 0x0F});
    TEST_ASSERT_EQUAL_STRING("unknown", auth_name(parse_ok(short_rsn).auth));
    // l'ultimo elemento è troncato e la rete dice di essere protetta: non si può dire come
    Bytes tail = beacon("Casa", kAp, Sec::Wep);
    tail.insert(tail.end(), {48, 20, 0x01, 0x00});
    TEST_ASSERT_EQUAL_STRING("unknown", auth_name(parse_ok(tail).auth));
    // RSN con solo la versione: valori predefiniti (WPA2)
    Bytes only_version = beacon("Casa", kAp, Sec::Wep);
    ie(only_version, 48, {0x01, 0x00});
    TEST_ASSERT_EQUAL_STRING("wpa2", auth_name(parse_ok(only_version).auth));
}

void test_fuzz_never_crashes() {
    uint32_t seed = 12345;
    auto rnd = [&seed] {
        seed = seed * 1664525u + 1013904223u;
        return seed >> 8;
    };
    Sentinella s;
    s.reset(0);
    MgmtFrame m;
    Bytes buf;
    // byte a caso (con il controllo della trama spesso "giusto", per arrivare in fondo alla lettura)
    for (int i = 0; i < 20000; ++i) {
        buf.resize(rnd() % 400);
        for (auto& x : buf) x = static_cast<uint8_t>(rnd());
        if (!buf.empty() && (i % 2)) buf[0] = i % 4 == 1 ? 0x80 : 0x50;  // beacon o probe response
        if (buf.size() > 1 && (i % 2)) buf[1] = 0;
        if (parse_mgmt(buf.data(), buf.size(), m)) {
            TEST_ASSERT_TRUE(std::strlen(m.ssid) <= kMaxSsid);
            s.feed(m, -60, static_cast<uint8_t>(rnd() % 16), static_cast<uint32_t>(i) * 7u);
        }
    }
    // trame vere con byte cambiati e tagliate a caso
    const Bytes good[] = {beacon("Casa-Bianchi", kAp, Sec::Transition), beacon("Bar", kAp2, Sec::WpaWpa2, 5),
                          deauth(kAp), probe_request("Casa")};
    for (int i = 0; i < 20000; ++i) {
        buf = good[i % 4];
        for (int k = rnd() % 6; k > 0; --k) buf[rnd() % buf.size()] = static_cast<uint8_t>(rnd());
        buf.resize(rnd() % (buf.size() + 1));
        if (parse_mgmt(buf.data(), buf.size(), m)) s.feed(m, -60, 6, 200000u + static_cast<uint32_t>(i));
    }
    TEST_ASSERT_TRUE(s.networks().size() <= kMaxNetworks);
    TEST_ASSERT_TRUE(s.alarms().size() <= kMaxAlarms);
    std::string state = state_text(s);  // e il JSON si costruisce senza problemi
    TEST_ASSERT_TRUE(state.size() > 10);
}

// ---------------- riservatezza ----------------

void test_privacy_no_client_address() {
    // La struttura letta ha solo tipo, BSSID, nome e sicurezza: nessun posto per altri indirizzi.
    TEST_ASSERT_TRUE(sizeof(MgmtFrame) <= 1 + 6 + kMaxSsid + 1 + 1 + 3);
    // Probe response (indirizzo 1 = il telefono), deauth e disassoc (indirizzo 1 = il telefono): l'indirizzo del
    // telefono non finisce nella struttura.
    for (const Bytes& f : {beacon("Bar", kAp, Sec::Wpa2, 5), deauth(kAp), deauth(kAp, true)}) {
        MgmtFrame m = parse_ok(f);
        TEST_ASSERT_FALSE(contains(&m, sizeof m, kPhone));
    }
    // Una deauth "dal telefono" (indirizzo 2 = telefono): si legge solo l'indirizzo 3.
    Bytes from_phone = header(0xC0, 0, kAp, kPhone, kAp);
    from_phone.insert(from_phone.end(), {0x03, 0x00});
    MgmtFrame m = parse_ok(from_phone);
    TEST_ASSERT_FALSE(contains(&m, sizeof m, kPhone));
    // Né nella Sentinella né nel JSON di wids.state, anche dopo un allarme di disconnessioni.
    Sentinella s;
    s.reset(0);
    beacon_at(s, "Bar", kAp, Sec::Wpa2, 10);
    const Bytes pr = beacon("Bar", kAp, Sec::Wpa2, 5);
    s.feed_raw(pr.data(), pr.size(), -50, 6, 20);
    const Bytes probe = probe_request("Rete-di-casa-di-Marta");
    TEST_ASSERT_TRUE(s.feed_raw(probe.data(), probe.size(), -50, 6, 30).empty());
    for (uint32_t i = 0; i < 12; ++i) deauth_at(s, kAp, 100 + i * 10, i % 2);
    s.feed_raw(from_phone.data(), from_phone.size(), -50, 6, 400);
    TEST_ASSERT_EQUAL(1, s.alarms().size());
    const std::string state = state_text(s);
    TEST_ASSERT_TRUE(state.find("66:55:44:33:22:11") == std::string::npos);
    TEST_ASSERT_TRUE(state.find("Rete-di-casa-di-Marta") == std::string::npos);  // ciò che cerca un telefono
    TEST_ASSERT_TRUE(state.find("A4:91:B1:2C:10:5E") != std::string::npos);
    for (const auto& n : s.networks()) TEST_ASSERT_FALSE(contains(&n.bssid, 6, kPhone));
    TEST_ASSERT_EQUAL(1, s.networks().size());  // le richieste di probe non creano reti
    TEST_ASSERT_EQUAL(2 + 12 + 1, s.frames());    // e non si contano
}

// ---------------- allarmi ----------------

void test_deauth_alarm() {
    Sentinella s;
    s.reset(1000);
    beacon_at(s, "Casa-Bianchi", kAp, Sec::Wpa2, 1000);
    // 10 trame in 2,25 s: non bastano
    for (uint32_t i = 0; i < 10; ++i) TEST_ASSERT_TRUE(deauth_at(s, kAp, 2000 + i * 250).empty());
    // 10 in meno di 2 s (deauth e disassoc insieme): allarme alla decima
    for (uint32_t i = 0; i < 9; ++i) TEST_ASSERT_TRUE(deauth_at(s, kEvil, 10000 + i * 100, i % 2).empty());
    std::vector<Alarm> a = deauth_at(s, kEvil, 10900);
    TEST_ASSERT_EQUAL(1, a.size());
    TEST_ASSERT_EQUAL_STRING("deauth", alarm_type_name(a[0].type));
    TEST_ASSERT_EQUAL(10, a[0].count);
    TEST_ASSERT_EQUAL_STRING("", a[0].ssid.c_str());  // BSSID mai visto con un beacon
    TEST_ASSERT_EQUAL(9, a[0].t_ms / 1000);
    // per la rete conosciuta il nome c'è; l'attacco continua ma per 30 s non si risuona
    std::vector<Alarm> got;
    for (uint32_t i = 0; i < 300; ++i) {
        auto x = deauth_at(s, kAp, 20000 + i * 50);
        got.insert(got.end(), x.begin(), x.end());
    }
    TEST_ASSERT_EQUAL(1, got.size());
    TEST_ASSERT_EQUAL_STRING("Casa-Bianchi", got[0].ssid.c_str());
    for (uint32_t i = 0; i < 20; ++i) {
        auto x = deauth_at(s, kAp, 50000 + i * 50);
        got.insert(got.end(), x.begin(), x.end());
    }
    TEST_ASSERT_EQUAL(2, got.size());  // dopo 30 s: di nuovo
    TEST_ASSERT_TRUE(got[1].count >= kDeauthThreshold && got[1].count <= 16);
}

void test_twin_alarm() {
    Sentinella s;
    s.reset(0);
    TEST_ASSERT_TRUE(beacon_at(s, "Casa-Bianchi", kAp, Sec::Wpa2, 100).empty());
    TEST_ASSERT_TRUE(beacon_at(s, "Casa-Bianchi", kAp2, Sec::Wpa2, 200, -70, 11).empty());  // più router: normale
    std::vector<Alarm> a = beacon_at(s, "Casa-Bianchi", kEvil, Sec::Open, 300, -45, 6);
    TEST_ASSERT_EQUAL(1, a.size());
    TEST_ASSERT_EQUAL_STRING("twin", alarm_type_name(a[0].type));
    TEST_ASSERT_EQUAL_STRING("DE:AD:BE:EF:00:01", bssid_text(a[0].bssid).c_str());
    TEST_ASSERT_EQUAL(-45, a[0].rssi);
    // la gemella continua a trasmettere: un allarme ogni 30 s al massimo
    size_t more = 0;
    for (uint32_t t = 400; t < 30000; t += 100) more += beacon_at(s, "Casa-Bianchi", kEvil, Sec::Open, t, -45).size();
    TEST_ASSERT_EQUAL(0, more);
    TEST_ASSERT_EQUAL(1, beacon_at(s, "Casa-Bianchi", kEvil, Sec::Open, 30300, -45).size());

    // al contrario: prima la gemella aperta, poi la rete vera; l'allarme è comunque per la più debole
    Sentinella r;
    r.reset(0);
    TEST_ASSERT_TRUE(beacon_at(r, "Bar", kEvil, Sec::Open, 100, -60, 1).empty());
    a = beacon_at(r, "Bar", kAp, Sec::Wpa3, 200, -50, 6);
    TEST_ASSERT_EQUAL(1, a.size());
    TEST_ASSERT_EQUAL_STRING("DE:AD:BE:EF:00:01", bssid_text(a[0].bssid).c_str());
    TEST_ASSERT_EQUAL(1, a[0].channel);

    // reti nascoste e sicurezza sconosciuta non suonano; WPA3 contro transizione WPA2/WPA3 sì (WPA2 è più debole)
    Sentinella q;
    q.reset(0);
    TEST_ASSERT_TRUE(beacon_at(q, "", kAp, Sec::Wpa2, 100).empty());
    TEST_ASSERT_TRUE(beacon_at(q, "", kEvil, Sec::Open, 200).empty());
    TEST_ASSERT_TRUE(beacon_at(q, "Ufficio", kAp, Sec::Wpa3, 300).empty());  // stesso BSSID, ora con un nome
    TEST_ASSERT_EQUAL(1, beacon_at(q, "Ufficio", kAp2, Sec::Transition, 400).size());
    TEST_ASSERT_TRUE(beacon_at(q, "Mesh", fake(1), Sec::WpaWpa2, 500).empty());
    TEST_ASSERT_TRUE(beacon_at(q, "Mesh", fake(2), Sec::Wpa2, 600).empty());  // WPA/WPA2 misto vale WPA2
}

void test_impostor_alarm() {
    Sentinella s;
    s.reset(0);
    s.set_mine({{"Casa-Bianchi", {B(kAp), B(kAp2)}}, {"Senza-BSSID", {}}});
    TEST_ASSERT_TRUE(beacon_at(s, "Casa-Bianchi", kAp, Sec::Wpa2, 100).empty());
    TEST_ASSERT_TRUE(beacon_at(s, "Casa-Bianchi", kAp2, Sec::Wpa2, 200).empty());
    TEST_ASSERT_TRUE(beacon_at(s, "Senza-BSSID", fake(9), Sec::Wpa2, 250).empty());
    std::vector<Alarm> a = beacon_at(s, "Casa-Bianchi", kEvil, Sec::Wpa2, 300, -55, 6);  // stessa sicurezza
    TEST_ASSERT_EQUAL(1, a.size());
    TEST_ASSERT_EQUAL_STRING("impostor", alarm_type_name(a[0].type));
    TEST_ASSERT_EQUAL_STRING("Casa-Bianchi", a[0].ssid.c_str());
    TEST_ASSERT_EQUAL_STRING("DE:AD:BE:EF:00:01", bssid_text(a[0].bssid).c_str());
    TEST_ASSERT_EQUAL(1, a[0].count);
    // un impostore aperto: due allarmi insieme (gemella e impostore)
    a = beacon_at(s, "Casa-Bianchi", fake(7), Sec::Open, 400);
    TEST_ASSERT_EQUAL(2, a.size());
    TEST_ASSERT_EQUAL_STRING("twin", alarm_type_name(a[0].type));
    TEST_ASSERT_EQUAL_STRING("impostor", alarm_type_name(a[1].type));
    // nello stato le mie reti sono segnate
    JsonDocument d;
    state_to_json(&s, true, 6, d);
    int mine = 0;
    for (JsonObjectConst n : d["networks"].as<JsonArrayConst>()) mine += n["mine"].as<bool>() ? 1 : 0;
    TEST_ASSERT_EQUAL(2, mine);
}

void test_beacon_flood_alarm() {
    Sentinella s;
    s.reset(0);
    // apprendimento: 40 reti nei primi 20 s (un condominio) non suonano
    for (uint32_t i = 0; i < 40; ++i) TEST_ASSERT_TRUE(beacon_at(s, "Vicino " + std::to_string(i), fake(i), Sec::Wpa2, 1000 + i * 100).empty());
    // dopo: 29 reti nuove in un minuto non bastano...
    for (uint32_t i = 0; i < 29; ++i) TEST_ASSERT_TRUE(beacon_at(s, "Gratis", fake(1000 + i), Sec::Open, 25000 + i * 2000).empty());
    // ...le stesse più altre sentite di nuovo, nemmeno (non sono nuove)
    for (uint32_t i = 0; i < 40; ++i) beacon_at(s, "Vicino " + std::to_string(i), fake(i), Sec::Wpa2, 84000 + i);
    // ...la trentesima entro 60 s sì
    std::vector<Alarm> a = beacon_at(s, "Gratis", fake(2000), Sec::Open, 84100);
    TEST_ASSERT_EQUAL(1, a.size());
    TEST_ASSERT_EQUAL_STRING("beacon_flood", alarm_type_name(a[0].type));
    TEST_ASSERT_EQUAL(30, a[0].count);
    TEST_ASSERT_TRUE(s.networks().size() <= kMaxNetworks);
    // la pioggia continua: un allarme ogni 30 s
    size_t more = 0;
    for (uint32_t i = 0; i < 200; ++i) more += beacon_at(s, "Gratis", fake(3000 + i), Sec::Open, 84200 + i * 100).size();
    TEST_ASSERT_EQUAL(0, more);
    TEST_ASSERT_EQUAL(1, beacon_at(s, "Gratis", fake(9999), Sec::Open, 114200).size());
    TEST_ASSERT_EQUAL(kMaxNetworks, s.networks().size());
}

void test_busy_place_no_false_flood() {
    // 90 reti vere (più delle 64 che si tengono): continuano a essere dimenticate e risentite, senza allarmi
    Sentinella s;
    s.reset(0);
    size_t alarms = 0;
    for (uint32_t round = 0; round < 30; ++round)
        for (uint32_t i = 0; i < 90; ++i)
            alarms += beacon_at(s, "Rete " + std::to_string(i), fake(i), Sec::Wpa2, 1000 + round * 3250 + i * 30,
                                static_cast<int8_t>(-40 - static_cast<int>(i % 50)), static_cast<uint8_t>(1 + i % 13)).size();
    TEST_ASSERT_EQUAL(0, alarms);
    TEST_ASSERT_EQUAL(kMaxNetworks, s.networks().size());
    // cambio di canale: le reti nuove dei 20 s seguenti si imparano
    s.relearn(200000);
    for (uint32_t i = 0; i < 40; ++i) alarms += beacon_at(s, "Altro " + std::to_string(i), fake(500 + i), Sec::Wpa2, 200000 + i * 100).size();
    TEST_ASSERT_EQUAL(0, alarms);
}

void test_alarm_list_and_channels() {
    Sentinella s;
    s.reset(0);
    for (uint32_t i = 0; i < 25; ++i) {  // 25 gemelle con nomi diversi: si tengono le ultime 20
        beacon_at(s, "N" + std::to_string(i), fake(100 + i), Sec::Wpa2, i * 10);
        beacon_at(s, "N" + std::to_string(i), fake(200 + i), Sec::Open, i * 10 + 5);
    }
    TEST_ASSERT_EQUAL(kMaxAlarms, s.alarms().size());
    TEST_ASSERT_EQUAL(25, s.alarms_total());
    TEST_ASSERT_EQUAL(6, s.alarms().front().seq);
    TEST_ASSERT_EQUAL(25, s.alarms().back().seq);
    JsonDocument d;
    state_to_json(&s, true, 6, d);
    TEST_ASSERT_EQUAL(kStateNetworks, d["networks"].size());
    TEST_ASSERT_EQUAL(13, d["channels"].size());
    TEST_ASSERT_EQUAL(20, d["alarms"].size());
    TEST_ASSERT_EQUAL(50, d["frames"].as<int>());
    TEST_ASSERT_EQUAL(50, d["channels"][5]["frames"].as<int>());  // tutto sul canale 6
    TEST_ASSERT_EQUAL(6, d["channels"][5]["channel"].as<int>());
    // spenta: elenchi vuoti, 13 canali a zero
    JsonDocument off;
    state_to_json(nullptr, false, 0, off);
    std::string out;
    serializeJson(off, out);
    const std::string head = "{\"active\":false,\"channel\":0,\"frames\":0,\"networks\":[],\"channels\":[{\"channel\":1,\"networks\":0,\"frames\":0},";
    TEST_ASSERT_TRUE(out.compare(0, head.size(), head) == 0);
    TEST_ASSERT_TRUE(out.size() > 12 && out.compare(out.size() - 12, 12, "\"alarms\":[]}") == 0);
    TEST_ASSERT_EQUAL(13, off["channels"].size());
    JsonDocument st;
    stats_to_json(s, 11, st);
    out.clear();
    serializeJson(st, out);
    TEST_ASSERT_EQUAL_STRING("{\"frames\":50,\"networks\":50,\"channel\":11}", out.c_str());
}

void test_alarm_json() {
    Alarm a;
    a.type = AlarmType::BeaconFlood;
    a.ssid = "Rete \"gratis\"";
    a.bssid = B(kEvil);
    a.channel = 6;
    a.count = 31;
    a.rssi = -61;
    a.t_ms = 75999;
    JsonDocument d;
    alarm_to_json(a, d.to<JsonObject>());
    std::string out;
    serializeJson(d, out);
    TEST_ASSERT_EQUAL_STRING(
        "{\"type\":\"beacon_flood\",\"ssid\":\"Rete \\\"gratis\\\"\",\"bssid\":\"DE:AD:BE:EF:00:01\",\"channel\":6,"
        "\"count\":31,\"rssi\":-61,\"t_s\":75}",
        out.c_str());
}

void test_channel_from_strongest() {
    Sentinella s;
    s.reset(0);
    beacon_at(s, "Casa", kAp, Sec::Wpa2, 100, -50, 6);
    beacon_at(s, "Casa", kAp, Sec::Wpa2, 200, -62, 7);  // lo stesso router sentito sul canale vicino, più debole
    TEST_ASSERT_EQUAL(6, s.networks()[0].channel);
    beacon_at(s, "Casa", kAp, Sec::Wpa2, 300, -51, 6);
    beacon_at(s, "Casa", kAp, Sec::Wpa2, 400, -45, 11);  // più forte altrove: ha cambiato canale
    TEST_ASSERT_EQUAL(11, s.networks()[0].channel);
    beacon_at(s, "Casa", kAp, Sec::Wpa2, 20000, -80, 1);  // nessuna conferma da 10 s: vale il nuovo
    TEST_ASSERT_EQUAL(1, s.networks()[0].channel);
    TEST_ASSERT_EQUAL(5, s.networks()[0].frames);
}

// ---------------- mie reti, registro ----------------

void test_mine_json() {
    JsonDocument d;
    deserializeJson(d, "[{\"ssid\":\"Casa\",\"bssids\":[\"a4:91:b1:2c:10:5e\",\"A4:91:B1:2C:10:6E\"]},{\"ssid\":\"Casa\",\"bssids\":[\"DE:AD:BE:EF:00:01\"]}]");
    std::vector<MyNetwork> m;
    std::string err;
    TEST_ASSERT_TRUE(mine_from_json(d.as<JsonVariantConst>(), true, m, err));
    TEST_ASSERT_EQUAL(1, m.size());  // stesso nome: una rete sola
    TEST_ASSERT_EQUAL(3, m[0].bssids.size());
    TEST_ASSERT_EQUAL_STRING("A4:91:B1:2C:10:5E", bssid_text(m[0].bssids[0]).c_str());

    const char* bad[] = {
        "{\"ssid\":\"Casa\"}",
        "[{\"ssid\":\"\",\"bssids\":[\"A4:91:B1:2C:10:5E\"]}]",
        "[{\"ssid\":\"Casa\",\"bssids\":[]}]",
        "[{\"ssid\":\"Casa\",\"bssids\":[\"A4-91-B1-2C-10-5E\"]}]",
        "[{\"ssid\":\"Casa\",\"bssids\":[\"A4:91:B1:2C:10\"]}]",
        "[{\"ssid\":\"Casa\",\"bssids\":[\"00:00:00:00:00:01\",\"00:00:00:00:00:02\",\"00:00:00:00:00:03\",\"00:00:00:00:00:04\",\"00:00:00:00:00:05\"]}]",
        "[{\"ssid\":\"123456789012345678901234567890123\",\"bssids\":[\"A4:91:B1:2C:10:5E\"]}]",
        "[1,2,3,4,5,6,7,8,9]",
    };
    for (const char* b : bad) {
        JsonDocument x;
        deserializeJson(x, b);
        err.clear();
        TEST_ASSERT_FALSE_MESSAGE(mine_from_json(x.as<JsonVariantConst>(), true, m, err), b);
        TEST_ASSERT_FALSE(err.empty());
    }
    // il file (magari scritto a mano): le voci buone si tengono
    TEST_ASSERT_TRUE(mine_from_text("[{\"ssid\":\"Casa\",\"bssids\":[\"A4:91:B1:2C:10:5E\",\"rotto\"]},{\"ssid\":\"\"},"
                                    "{\"ssid\":\"Ufficio\",\"bssids\":[\"00:11:22:33:44:55\"]}]",
                                    m));
    TEST_ASSERT_EQUAL(2, m.size());
    TEST_ASSERT_EQUAL(1, m[0].bssids.size());
    TEST_ASSERT_FALSE(mine_from_text("non è JSON", m));
    TEST_ASSERT_FALSE(mine_from_text("{\"ssid\":\"Casa\"}", m));
    // andata e ritorno
    std::vector<MyNetwork> back;
    const std::vector<MyNetwork> orig = {{"Casa-Bianchi", {B(kAp), B(kAp2)}}, {"Caffè", {B(kEvil)}}};
    const std::string text = mine_to_text(orig);
    TEST_ASSERT_EQUAL_STRING("[\n  {\"ssid\": \"Casa-Bianchi\", \"bssids\": [\"A4:91:B1:2C:10:5E\", \"A4:91:B1:2C:10:6E\"]},\n"
                             "  {\"ssid\": \"Caffè\", \"bssids\": [\"DE:AD:BE:EF:00:01\"]}\n]\n",
                             text.c_str());
    TEST_ASSERT_EQUAL_STRING("[]\n", mine_to_text({}).c_str());
    TEST_ASSERT_TRUE(mine_from_text(text, back));
    TEST_ASSERT_EQUAL(2, back.size());
    TEST_ASSERT_EQUAL_STRING("Caffè", back[1].ssid.c_str());
    TEST_ASSERT_TRUE(back[0].bssids == orig[0].bssids);
    Bssid x;
    TEST_ASSERT_FALSE(parse_bssid("A4:91:B1:2C:10:5G", x));
    TEST_ASSERT_FALSE(parse_bssid("A4:91:B1:2C:10:5E:", x));
}

void test_alarm_csv() {
    TEST_ASSERT_EQUAL_STRING("t_s,tipo,ssid,bssid,canale,trame\n", kAlarmCsvHeader);
    Alarm a;
    a.type = AlarmType::Twin;
    a.ssid = "Bar \"Sport\", centro";
    a.bssid = B(kEvil);
    a.channel = 11;
    a.count = 4;
    a.t_ms = 12500;
    TEST_ASSERT_EQUAL_STRING("12,twin,\"Bar \"\"Sport\"\", centro\",DE:AD:BE:EF:00:01,11,4\n", alarm_csv(a).c_str());
    a.ssid = "=HYPERLINK(\"x\")";  // un nome scelto per ingannare un foglio di calcolo
    a.type = AlarmType::Impostor;
    TEST_ASSERT_EQUAL_STRING("12,impostor,\"'=HYPERLINK(\"\"x\"\")\",DE:AD:BE:EF:00:01,11,4\n", alarm_csv(a).c_str());
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_beacon_security);
    RUN_TEST(test_hidden_and_odd_ssid);
    RUN_TEST(test_probe_response);
    RUN_TEST(test_deauth_and_disassoc);
    RUN_TEST(test_ignored_frames);
    RUN_TEST(test_short_and_garbled);
    RUN_TEST(test_fuzz_never_crashes);
    RUN_TEST(test_privacy_no_client_address);
    RUN_TEST(test_deauth_alarm);
    RUN_TEST(test_twin_alarm);
    RUN_TEST(test_impostor_alarm);
    RUN_TEST(test_beacon_flood_alarm);
    RUN_TEST(test_busy_place_no_false_flood);
    RUN_TEST(test_alarm_list_and_channels);
    RUN_TEST(test_alarm_json);
    RUN_TEST(test_channel_from_strongest);
    RUN_TEST(test_mine_json);
    RUN_TEST(test_alarm_csv);
    return UNITY_END();
}
