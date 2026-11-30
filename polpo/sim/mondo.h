// Polpo — simulatore: il "mondo" intorno al Polpo. Tutto ciò che sta qui è INVENTATO:
// moduli collegati alla porta Grove, un tag NFC, un telecomando, una presa a 433 MHz, un PC, reti e dispositivi vicini.
// Nessuna onda viene emessa o ricevuta davvero.
#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace sim {

enum class Modulo : uint8_t { Nessuno, Rfid2, Rf433, IrUnit };

struct Tag {
    std::string tipo = "ntag213";
    std::vector<uint8_t> uid;
    uint8_t sak = 0;
    uint16_t atqa = 0x0044;
    bool ha_versione = true;
    uint8_t versione[8] = {};
    std::vector<uint8_t> memoria;  // pagine da 4 byte (solo tag Type 2)
};

struct ReteWifi {
    std::string ssid, bssid;
    int rssi, canale, auth;
};

struct VicinoBle {
    std::string nome, indirizzo;
    int rssi;
    bool ha_produttore;
    uint16_t produttore;
    bool collegabile;
    uint8_t servizi;
};

// Un dispositivo della rete locale inventata (comando "lan"): risponde all'ARP, a mDNS e SSDP, al ping e alle porte.
struct HostLan {
    std::string ip, mac;
    std::string nome;                   // il nome dell'istanza mDNS (vuoto = non risponde a mDNS)
    std::string fn;                     // il nome dato dall'utente, nel TXT "fn=" (es. un Chromecast)
    std::vector<std::string> servizi;   // tipi mDNS: "_ipp._tcp", "_googlecast._tcp"...
    std::string server, st;             // SSDP: intestazioni SERVER e ST (SERVER vuota = non risponde all'SSDP)
    std::vector<int> porte;             // porte TCP aperte
    int ping_ms = 4;                    // tempo di risposta al ping; negativo = non risponde
    std::vector<int> perdi;             // i ping (1, 2, ...) a cui non risponde
    bool arp = true;                    // risponde alle richieste ARP
};

// La rete Wi-Fi a cui il Polpo può collegarsi (una sola), con i suoi dispositivi e un pezzo di Internet finto.
struct Lan {
    bool presente = false;
    std::string ssid, password, bssid;
    int canale = 6, rssi = -48;
    std::string ip = "192.168.1.23", maschera = "255.255.255.0", gateway = "192.168.1.1";
    std::vector<std::string> dns = {"192.168.1.1"};
    std::vector<HostLan> host;
    std::vector<std::pair<std::string, std::string>> nomi;  // DNS: nome -> indirizzo
    int internet_ms = 28;                                   // ping verso indirizzi fuori dalla rete
    std::vector<int> internet_perdi;
    bool caduta = false;                                    // il router si è spento: il collegamento cade
};

struct Mondo {
    Modulo modulo = Modulo::Nessuno;
    bool sd_presente = true;
    int batteria = 82;
    bool in_carica = false;
    bool pc_collegato = true;
    bool telefono_vicino = true;  // un telefono finto pronto ad abbinare il telecomando Bluetooth
    bool tag_vicino = false;
    Tag tag;
    std::vector<ReteWifi> reti;
    std::vector<VicinoBle> vicini;
    Lan lan;
    std::vector<std::pair<int, int>> tasti;  // (fila, colonna) dei tasti premuti
    bool g0 = false;                         // tasto laterale premuto dall'ultima lettura
    uint8_t luminosita = 0;
};

Mondo& mondo();
void mondo_inizia();                           // stato iniziale e collegamenti con il nucleo
std::string comando(const std::string& json);  // comandi dell'ospite al mondo; risponde in JSON
Tag crea_tag(const std::string& tipo);

}  // namespace sim
