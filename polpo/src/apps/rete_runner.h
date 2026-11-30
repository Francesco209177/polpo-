// Polpo — la Rete in funzione: le reti salvate (memoria interna, al massimo 8), il collegamento e i lavori lunghi
// (dispositivi, porte, ping, DNS) con le regole «solo sulla tua rete» (polpo/rete/indirizzi.h). La usano l'app «Rete»
// e Polpo Link (comandi net.*). Un lavoro alla volta; chi lo avvia lo ferma quando non serve più (uscita dall'app, fine
// della sessione).
//
// Le password stanno solo nella memoria interna del Polpo (spazio NVS "polpo_reti", NON cifrate): non vengono mai
// mostrate, mai scritte nei registri e mai inviate con Polpo Link. Il Wi-Fi in stazione e la Sentinella Wi-Fi non
// possono essere accesi insieme.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "polpo/rete/indirizzi.h"
#include "polpo/rete/scoperta.h"
#include "polpo/rete/strumenti.h"

namespace rete_runner {

void begin();             // in setup(): prepara il Wi-Fi e carica le reti salvate
void poll(uint32_t now);  // nel ciclo principale: collegamento e lavori in corso

// ---- reti salvate ----
const std::vector<polpo::rete::SavedNetwork>& saved();
const polpo::rete::SavedNetwork* find(const std::string& ssid);
// Aggiunge o aggiorna (stesso nome). Restituisce l'esito; `why` dice il motivo se non è stata salvata.
polpo::rete::SavedList::Put save(const polpo::rete::SavedNetwork& n, std::string& why);
bool forget(const std::string& ssid);  // se è la rete collegata, il Polpo si scollega

// ---- collegamento ----
enum class Refusal : uint8_t { None, NotSaved, Sentinella, Radio };
Refusal connect(const std::string& ssid);  // solo una rete salvata; poi net::state() dice com'è andata
void disconnect();
std::string ssid();                // la rete collegata o in collegamento ("" se nessuna)
polpo::rete::NetState state();     // per le regole: collegato, tua, indirizzo, maschera
const char* refusal_text(Refusal r);

// ---- lavori lunghi ----
enum class Job : uint8_t { None, Discover, Ports, Ping, Dns };
Job job();        // quello in corso (None = nessuno: i risultati dell'ultimo sono pronti)
void stop_job();  // ferma quello in corso (i risultati restano a metà)

polpo::rete::Verdict discover_start();
uint8_t discover_percent();
const polpo::rete::DeviceList& devices();

polpo::rete::Verdict ports_start(uint32_t ip);
uint32_t ports_target();
size_t ports_tested();
int ports_current();  // la porta in prova adesso, o la prossima (0 = nessuna)
const std::vector<uint16_t>& open_ports();

// host: un indirizzo o un nome (prima si cerca con il DNS). count 1-10. false = non partito, `why` dice perché.
bool ping_start(const std::string& host, uint8_t count, std::string& why);
bool ping_resolving();  // si sta ancora cercando il nome
uint32_t ping_ip();     // 0 se il nome non è stato trovato
uint8_t ping_count();
const std::vector<int32_t>& ping_ms();  // le richieste finite (-1 = nessuna risposta)
const std::string& ping_error();         // "" se è andato (anche senza risposte)

bool dns_start(const std::string& name, std::string& why);
const std::vector<uint32_t>& dns_addresses();

}  // namespace rete_runner
