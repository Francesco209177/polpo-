// Polpo Link — collegamento con Polpo Studio sulla porta seriale USB e, se acceso nelle Impostazioni, via Bluetooth.
// I comandi girano solo dopo che l'utente ha accettato il collegamento sullo schermo del Polpo,
// mentre è aperta la schermata "Collegato al PC". Le operazioni sensibili chiedono conferma ogni volta.
// Una sola sessione alla volta, sul canale che l'ha aperta (vedi polpo/link/canali.h).
#pragma once

#include <cstdint>

namespace pclink {

void begin();               // in setup(), dopo l'avvio di USB e microSD e dopo settings::load()
void poll(uint32_t now_ms); // a ogni giro del loop, prima del ridisegno
bool session_active();
void on_link_screen_closed();  // chiamato dalla schermata quando l'utente scollega

// Polpo via Bluetooth (Impostazioni).
bool set_ble(bool on);      // accende o spegne subito servizio e annunci; false se il Bluetooth non parte
void open_ble_pairing();    // la schermata «Abbina un dispositivo» (finestra di 60 s, codice di 6 cifre)
bool forget_ble_devices();  // «Dimentica gli abbinati»: cancella i legami e scollega chi è collegato

}  // namespace pclink
