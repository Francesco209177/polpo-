// Polpo Link — i canali da cui arrivano le righe: la porta seriale USB e il Bluetooth LE (dalla 0.6.0).
// Stessi comandi e stessa sessione su entrambi; chi decide chi ha la sessione è link.cpp con polpo/link/canali.h.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

#include "polpo/link/canali.h"

namespace pclink {

class Port {
public:
    virtual ~Port() = default;
    virtual polpo::link::Channel channel() const = 0;
    const char* name() const { return polpo::link::channel_name(channel()); }  // "usb" o "ble"
    // C'è qualcuno dall'altra parte con cui parlare. USB: sempre (come prima della 0.6.0). Bluetooth: collegato,
    // cifrato, autenticato e con legame salvato.
    virtual bool connected() const = 0;
    // Cambia a ogni nuovo collegamento (USB: sempre lo stesso). Serve a capire se il Bluetooth è caduto e tornato.
    virtual uint32_t connection() const = 0;
    virtual size_t read(uint8_t* out, size_t max) = 0;      // byte arrivati
    virtual bool write_line(const std::string& line) = 0;  // una riga senza \n; false se è andata persa
    virtual void poll(uint32_t /*now_ms*/) {}              // lavoro di fondo (invio delle notifiche)
};

Port& usb_port();
Port& ble_port();

// Il Link via Bluetooth: acceso e spento dalle Impostazioni (settings::get().ble_link).
bool ble_start();
void ble_stop();
// La finestra di abbinamento: la apre la schermata «Abbina un dispositivo».
polpo::link::PairingWindow& pairing_window();

}  // namespace pclink
