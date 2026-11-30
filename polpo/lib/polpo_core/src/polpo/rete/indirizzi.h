// Polpo — Rete: indirizzi IPv4, le porte comuni e le regole su che cosa il Polpo può guardare nella rete a cui è
// collegato (studio/docs/PROTOCOLLO_POLPO_LINK.md, «Rete e strumenti di rete»):
//
// - dispositivi e porte solo se la rete collegata è salvata come TUA;
// - solo se il Polpo ha un indirizzo PRIVATO (10.x, 172.16–31.x, 192.168.x) e solo verso indirizzi privati;
// - al massimo i 254 indirizzi del /24 in cui sta il Polpo, anche se la sottorete è più grande;
// - mai l'indirizzo di rete, quello di broadcast e il Polpo stesso;
// - le porte: un elenco fisso di 20 porte TCP comuni, una alla volta, 300 ms ciascuna, solo il collegamento
//   (nessun dato inviato, nessuna prova di password).
//
// Gli indirizzi sono numeri a 32 bit «come si leggono»: 192.168.1.10 = 0xC0A8010A.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace polpo {
namespace rete {

// "192.168.1.10": quattro numeri 0-255 separati da punti, senza spazi, segni o zeri iniziali (niente "010").
bool parse_ipv4(const std::string& text, uint32_t& out);
std::string format_ipv4(uint32_t ip);
bool is_private(uint32_t ip);    // 10/8, 172.16/12, 192.168/16
// Un nome da cercare con il DNS: 1-253 caratteri, etichette di lettere, cifre e trattini separate da punti.
bool valid_hostname(const std::string& name);
bool valid_mask(uint32_t mask);  // uni contigui da sinistra, da /1 a /32
int prefix_length(uint32_t mask);  // -1 se la maschera non è valida

// Gli indirizzi da guardare: il /24 del Polpo dentro la sua sottorete, senza .0 e .255 del /24, senza indirizzo di
// rete e broadcast della sottorete (se più piccola di un /24) e senza il Polpo. Al massimo 253, in ordine.
// Vuoto se l'indirizzo non è privato o la maschera non è valida.
std::vector<uint32_t> scan_targets(uint32_t self, uint32_t mask);
bool is_scan_target(uint32_t self, uint32_t mask, uint32_t target);

// Lo stato della rete collegata, quanto basta per decidere.
struct NetState {
    bool connected = false;
    bool mine = false;  // la rete collegata è salvata come tua
    std::string ssid;
    uint32_t ip = 0, mask = 0;
};

struct Verdict {
    bool ok = false;
    std::string reason;  // perché no, in italiano (vuoto se ok)
};

Verdict may_discover(const NetState& net);
Verdict may_scan_ports(const NetState& net, uint32_t target);

// ---------------- porte comuni ----------------

struct CommonPort {
    uint16_t port;
    const char* service;      // nome breve, come nel protocollo: "http", "ssh"...
    const char* description;  // per lo schermo del Polpo
};

constexpr size_t kCommonPortCount = 20;
constexpr uint32_t kPortSlotMs = 300;  // il tempo di ogni porta: una alla volta, mai più di una ogni 300 ms

const CommonPort* common_ports();          // le 20 porte, in ordine crescente
const CommonPort* find_port(uint16_t port);  // nullptr se non è nell'elenco

// Il ritmo della prova delle porte di UN dispositivo: una porta alla volta; la successiva parte solo quando la
// precedente ha avuto una risposta e non prima di 300 ms dall'inizio della precedente. Una porta che non risponde
// entro i suoi 300 ms vale chiusa. Solo la tabella di marcia: il collegamento vero lo fa chi la usa.
class PortScan {
public:
    void start(uint32_t now_ms);
    // L'indice (0-19) della porta da provare adesso, oppure -1: niente da fare (una prova è in corso, non è ancora
    // il suo turno, o è finito). Restituito una volta sola per porta.
    int next(uint32_t now_ms);
    int current() const { return current_; }  // la porta in prova (-1 = nessuna)
    bool timed_out(uint32_t now_ms) const;     // la porta in prova ha finito il suo tempo senza risposta
    void result(bool open);                    // l'esito della porta in prova (anche dopo timed_out: false)
    bool done() const { return started_ && current_ < 0 && index_ >= kCommonPortCount; }
    size_t tested() const { return tested_; }
    const std::vector<uint16_t>& open_ports() const { return open_; }

private:
    bool started_ = false;
    size_t index_ = 0;  // la prossima da provare
    int current_ = -1;
    uint32_t slot_start_ = 0;
    size_t tested_ = 0;
    std::vector<uint16_t> open_;
};

}  // namespace rete
}  // namespace polpo
