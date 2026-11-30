// Polpo — punti di ingresso delle app (ognuna apre la propria schermata).
#pragma once

void open_desktop();  // schermata iniziale con la mascotte
void open_main_menu();

void open_ir_app();
void open_rf_app();
void open_nfc_app();
void open_badusb_app();
void open_ble_app();
void open_wifi_app();
void open_wids_app();  // Wi-Fi › Sentinella: solo ascolto delle trame di gestione
void open_gpio_app();
void open_script_app();  // mini-app scritte in PolpoScript
void open_files_app();
void open_settings_app();
void open_about_app();
void open_diag_app();
void open_prova_app();  // prova guidata sul Cardputer vero, con rapporto sulla microSD
