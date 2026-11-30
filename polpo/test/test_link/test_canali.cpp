// Test di Polpo Link su due canali (cavo USB e Bluetooth): sessione unica, finestra di abbinamento, coda delle
// notifiche a pezzi.
#include <unity.h>

#include <string>

#include "polpo/link/canali.h"

using namespace polpo::link;

namespace {

std::string pre(const Session& s, const std::string& line, Channel from, bool busy = false) {
    Request r;
    return s.preprocess(line, from, busy, r);
}

const char* kPing = "{\"id\":1,\"cmd\":\"ping\"}";
const char* kHello = "{\"id\":2,\"cmd\":\"hello\",\"args\":{\"client\":\"prova\"}}";
const char* kInfo = "{\"id\":3,\"cmd\":\"info\"}";

}  // namespace

void test_channel_names() {
    TEST_ASSERT_EQUAL_STRING("usb", channel_name(Channel::Usb));
    TEST_ASSERT_EQUAL_STRING("ble", channel_name(Channel::Ble));
    TEST_ASSERT_EQUAL_STRING("", channel_name(Channel::None));
}

void test_session_without_owner() {
    Session s;
    TEST_ASSERT_FALSE(s.active());
    // senza sessione entrambi i canali possono chiedere hello; gli altri comandi non vanno
    TEST_ASSERT_EQUAL_STRING("", pre(s, kHello, Channel::Usb).c_str());
    TEST_ASSERT_EQUAL_STRING("", pre(s, kHello, Channel::Ble).c_str());
    TEST_ASSERT_EQUAL_STRING(
        "{\"id\":3,\"ok\":false,\"error\":{\"code\":\"not_connected\",\"msg\":\"collegamento non accettato sul Polpo: invia hello\"}}",
        pre(s, kInfo, Channel::Ble).c_str());
    TEST_ASSERT_EQUAL_STRING("{\"id\":1,\"ok\":true,\"data\":{\"pong\":true,\"proto\":1}}", pre(s, kPing, Channel::Ble).c_str());
}

void test_session_on_ble() {
    Session s;
    s.open(Channel::Ble);
    TEST_ASSERT_TRUE(s.owned_by(Channel::Ble));
    TEST_ASSERT_FALSE(s.owned_by(Channel::Usb));
    TEST_ASSERT_FALSE(s.owned_by(Channel::None));
    // il canale della sessione esegue tutto
    TEST_ASSERT_EQUAL_STRING("", pre(s, kInfo, Channel::Ble).c_str());
    TEST_ASSERT_EQUAL_STRING("", pre(s, kHello, Channel::Ble).c_str());
    // l'altro canale: ping sì, hello busy, il resto not_connected
    TEST_ASSERT_EQUAL_STRING("{\"id\":1,\"ok\":true,\"data\":{\"pong\":true,\"proto\":1}}", pre(s, kPing, Channel::Usb).c_str());
    TEST_ASSERT_EQUAL_STRING(
        "{\"id\":2,\"ok\":false,\"error\":{\"code\":\"busy\",\"msg\":\"il Polpo è già collegato via Bluetooth\"}}",
        pre(s, kHello, Channel::Usb).c_str());
    TEST_ASSERT_EQUAL_STRING(
        "{\"id\":3,\"ok\":false,\"error\":{\"code\":\"not_connected\",\"msg\":\"collegamento non accettato sul Polpo: invia hello\"}}",
        pre(s, kInfo, Channel::Usb).c_str());
    // una richiesta in corso (conferma sullo schermo) vale per tutti, tranne ping
    TEST_ASSERT_EQUAL_STRING(
        "{\"id\":3,\"ok\":false,\"error\":{\"code\":\"busy\",\"msg\":\"un'altra richiesta è in corso\"}}",
        pre(s, kInfo, Channel::Ble, true).c_str());
    TEST_ASSERT_EQUAL_STRING("{\"id\":1,\"ok\":true,\"data\":{\"pong\":true,\"proto\":1}}", pre(s, kPing, Channel::Usb, true).c_str());
}

void test_session_on_usb_and_loss() {
    Session s;
    s.open(Channel::Usb);
    TEST_ASSERT_EQUAL_STRING(
        "{\"id\":2,\"ok\":false,\"error\":{\"code\":\"busy\",\"msg\":\"il Polpo è già collegato via USB\"}}",
        pre(s, kHello, Channel::Ble).c_str());
    // il Bluetooth che cade non tocca la sessione sul cavo
    TEST_ASSERT_FALSE(s.channel_lost(Channel::Ble));
    TEST_ASSERT_TRUE(s.owned_by(Channel::Usb));
    s.close();
    s.open(Channel::Ble);
    TEST_ASSERT_TRUE(s.channel_lost(Channel::Ble));
    TEST_ASSERT_FALSE(s.active());
    TEST_ASSERT_EQUAL_STRING("", pre(s, kHello, Channel::Usb).c_str());
}

void test_pairing_window_timing() {
    PairingWindow w;
    TEST_ASSERT_FALSE(w.accepts(0));
    TEST_ASSERT_EQUAL(PairingWindow::State::Closed, w.state());
    w.open(1000);
    TEST_ASSERT_TRUE(w.accepts(1000));
    TEST_ASSERT_EQUAL_UINT32(60, w.seconds_left(1000));
    TEST_ASSERT_EQUAL_UINT32(1, w.seconds_left(60999));
    TEST_ASSERT_TRUE(w.accepts(60999));
    TEST_ASSERT_FALSE(w.accepts(61000));
    w.tick(61000);
    TEST_ASSERT_EQUAL(PairingWindow::State::Expired, w.state());
    TEST_ASSERT_EQUAL_UINT32(0, w.seconds_left(61000));
    // un codice chiesto fuori dalla finestra non si mostra
    w.code_shown(123456, 61000);
    TEST_ASSERT_EQUAL(PairingWindow::State::Expired, w.state());
    TEST_ASSERT_EQUAL_UINT32(0, w.code());
}

void test_pairing_window_code_extends() {
    PairingWindow w;
    w.open(0);
    w.code_shown(42, 50000);  // a 10 s dalla fine: la finestra resta aperta 30 s per scrivere il codice
    TEST_ASSERT_EQUAL(PairingWindow::State::Code, w.state());
    TEST_ASSERT_EQUAL_UINT32(42, w.code());
    TEST_ASSERT_TRUE(w.accepts(79999));
    TEST_ASSERT_FALSE(w.accepts(80000));
    // un codice chiesto presto non accorcia la finestra
    w.open(0);
    w.code_shown(7, 1000);
    TEST_ASSERT_TRUE(w.accepts(59999));
    TEST_ASSERT_FALSE(w.accepts(60000));
}

void test_pairing_window_results() {
    PairingWindow w;
    w.open(0);
    w.code_shown(111111, 5000);
    w.finished(false, 9000);  // codice sbagliato: si può riprovare finché la finestra è aperta
    TEST_ASSERT_EQUAL(PairingWindow::State::Failed, w.state());
    TEST_ASSERT_EQUAL_UINT32(0, w.code());
    TEST_ASSERT_TRUE(w.accepts(9000));
    w.code_shown(222222, 20000);
    w.finished(true, 25000);
    TEST_ASSERT_EQUAL(PairingWindow::State::Paired, w.state());
    TEST_ASSERT_FALSE(w.accepts(25000));  // un abbinamento per finestra
    w.tick(200000);
    TEST_ASSERT_EQUAL(PairingWindow::State::Paired, w.state());
    // lasciare la schermata chiude tutto
    w.open(0);
    w.close();
    TEST_ASSERT_FALSE(w.accepts(1));
    w.finished(true, 2);
    TEST_ASSERT_EQUAL(PairingWindow::State::Closed, w.state());
    // l'orologio che gira oltre 2^32 ms non confonde la scadenza
    w.open(0xFFFFF000u);
    TEST_ASSERT_TRUE(w.accepts(0x00001000u));
    TEST_ASSERT_FALSE(w.accepts(0xFFFFF000u + PairingWindow::kOpenMs));
}

void test_passkey_and_grace() {
    TEST_ASSERT_EQUAL_STRING("000042", format_passkey(42).c_str());
    TEST_ASSERT_EQUAL_STRING("999999", format_passkey(999999).c_str());
    TEST_ASSERT_TRUE(keep_unsecured(1000, 1000 + kUnsecuredGraceMs - 1, false));
    TEST_ASSERT_FALSE(keep_unsecured(1000, 1000 + kUnsecuredGraceMs, false));
    TEST_ASSERT_TRUE(keep_unsecured(1000, 1000 + 5 * kUnsecuredGraceMs, true));
}

void test_chunk_queue() {
    TEST_ASSERT_EQUAL(20u, chunk_size(23));
    TEST_ASSERT_EQUAL(20u, chunk_size(0));  // sotto il minimo vale il minimo del Bluetooth
    TEST_ASSERT_EQUAL(244u, chunk_size(kWantedMtu));
    ChunkQueue q(600);
    TEST_ASSERT_TRUE(q.empty());
    const std::string long_line(500, 'x');
    TEST_ASSERT_TRUE(q.push_line(long_line));
    TEST_ASSERT_TRUE(q.push_line("{\"ok\":1}"));
    TEST_ASSERT_EQUAL(501u + 9u, q.size());
    // a pezzi da 244 byte: 244 + 244 + 13 (la fine della prima riga e la seconda intera)
    std::string out;
    size_t pieces = 0, biggest = 0;
    const uint8_t* p = nullptr;
    for (size_t n; (n = q.peek(kWantedMtu, &p)) > 0; q.pop(n)) {
        out.append(reinterpret_cast<const char*>(p), n);
        ++pieces;
        biggest = n > biggest ? n : biggest;
    }
    TEST_ASSERT_EQUAL(3u, pieces);
    TEST_ASSERT_EQUAL(244u, biggest);
    TEST_ASSERT_EQUAL_STRING((long_line + "\n{\"ok\":1}\n").c_str(), out.c_str());
    TEST_ASSERT_TRUE(q.empty());
}

void test_chunk_queue_limit_and_retry() {
    ChunkQueue q(100);
    TEST_ASSERT_TRUE(q.push_line(std::string(60, 'a')));
    TEST_ASSERT_FALSE(q.push_line(std::string(39, 'b')));  // 61 + 40 > 100: non entra niente
    TEST_ASSERT_EQUAL(61u, q.size());
    // un pezzo non partito (la pila Bluetooth non ha memoria) resta in testa e si riprova
    const uint8_t* p = nullptr;
    TEST_ASSERT_EQUAL(20u, q.peek(23, &p));
    TEST_ASSERT_EQUAL('a', p[0]);
    q.pop(20);
    TEST_ASSERT_EQUAL(41u, q.size());
    // lo spazio già spedito si recupera
    TEST_ASSERT_TRUE(q.push_line(std::string(58, 'c')));
    TEST_ASSERT_EQUAL(100u, q.size());
    q.clear();
    TEST_ASSERT_TRUE(q.empty());
    TEST_ASSERT_EQUAL(0u, q.peek(247, &p));
}

void run_canali_tests() {
    RUN_TEST(test_channel_names);
    RUN_TEST(test_session_without_owner);
    RUN_TEST(test_session_on_ble);
    RUN_TEST(test_session_on_usb_and_loss);
    RUN_TEST(test_pairing_window_timing);
    RUN_TEST(test_pairing_window_code_extends);
    RUN_TEST(test_pairing_window_results);
    RUN_TEST(test_passkey_and_grace);
    RUN_TEST(test_chunk_queue);
    RUN_TEST(test_chunk_queue_limit_and_retry);
}
