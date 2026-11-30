// Polpo — punti di ingresso delle app (ognuna apre la propria schermata).
#pragma once

#include "core/input.h"

void open_desktop();  // schermata iniziale con la mascotte
void open_main_menu();  // la Home: le app del profilo scelto (Impostazioni › Profilo della Home)

void open_ir_app();
void open_rf_app();
void open_nfc_app();
void open_badusb_app();
void open_ble_app();
void open_wifi_app();
void open_wids_app();  // Wi-Fi › Sentinella: solo ascolto delle trame di gestione
void open_signal_finder();  // Wi-Fi › Cercatore di segnale: suona più in fretta avvicinandosi al router scelto
void open_net_app();  // Rete: reti salvate, collegamento, informazioni, dispositivi e porte (solo sulla tua rete), ping, DNS
void open_gpio_app();
void open_script_app();  // mini-app scritte in PolpoScript
void open_files_app();
void open_settings_app();
void open_about_app();
void open_diag_app();
void open_prova_app();  // prova guidata sul Cardputer vero, con rapporto sulla microSD

// Scorciatoie di tutto il Polpo (main.cpp le passa alla pila delle schermate): Fn + Tab torna all'ultima app usata,
// Fn + ` apre il menu di accensione. true = tasto usato.
bool on_global_key(const InputEvent& ev);
void open_power_menu();  // Spegni lo schermo, Sospendi, Spegni, Chiudi l'app, Riavvia
