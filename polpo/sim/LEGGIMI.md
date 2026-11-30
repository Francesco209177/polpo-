# Simulatore del Polpo: il firmware vero, fuori dal dispositivo

Questa cartella permette di compilare ed eseguire il **firmware vero** (`polpo/src`, senza cambiarne una riga) su un
PC e, compilato in WebAssembly, in una pagina web. Serve a due cose: provare l'interfaccia con prove automatiche
(tasti in ingresso, schermate in uscita) e far girare nel simulatore del sito il codice reale invece di una copia.

PlatformIO non compila questa cartella: il firmware per il Cardputer non ne è toccato.

## Cosa è vero e cosa è simulato

| Parte | Com'è qui |
|---|---|
| Menu, schermate, app, logica, formati dei file, Polpo Link | **codice vero** (`polpo/src`, `polpo/lib/polpo_core`) |
| Motore grafico e caratteri | **veri**: LovyanGFX dentro la libreria M5GFX, la stessa versione del dispositivo; i pixel finiscono in una tela in memoria |
| Moduli infrarossi, radio 433 MHz, NFC, tastiera USB, porta Grove (`src/hal`) | **codice vero**, compresa la libreria rc-switch; simulato è ciò che sta sotto: piedini, periferica RMT, bus I2C, porta USB, chip del lettore NFC |
| Bluetooth (`src/hal/ble.cpp`) | **simulato per intero** (`sim/hal/ble.cpp`): la pila Bluetooth vera non esiste qui. Per Polpo Link via Bluetooth c'è un telefono finto; le regole su abbinamento, sessione e notifiche sono quelle vere (`src/link/porta.cpp`, `polpo/link/canali.h`), mentre cifratura e protezione degli attributi della pila vera **non** sono provate |
| Wi-Fi | **simulato**: la scansione restituisce reti inventate. Per la Sentinella il driver vero (`src/hal/wifi_sniffer.cpp`) gira così com'è sopra una finta radio (`platform/esp_wifi.h`): modalità promiscua, canale e filtro funzionano come in ESP-IDF, le trame arrivano dal mondo (comando `aria`) |
| Tempo | **virtuale**: avanza quando il firmware aspetta. I tempi reali dei driver non sono provati |
| Memoria | quella del PC: i limiti di RAM dell'ESP32 **non** sono simulati |
| Mondo esterno (`mondo.cpp`, `hal/ble.cpp`) | **inventato**: telecomando, presa a 433 MHz, tag NFC, PC, reti e dispositivi vicini, un telefono che usa Polpo Link via Bluetooth. Nessuna onda viene emessa o ricevuta |

Quindi il simulatore dimostra che menu, logica e formati funzionano; **non** dimostra che il firmware funzioni su un
Cardputer vero, dove contano driver, tempi e memoria.

## Compilare ed eseguire le prove

```bash
pio pkg install -d polpo -e cardputer        # scarica le librerie fissate in platformio.ini
cmake -S polpo/sim -B build/sim -G Ninja     # con controlli di memoria (AddressSanitizer, UBSan)
cmake --build build/sim
ctest --test-dir build/sim --output-on-failure
```

Ogni prova è un copione di testo in `tests/` (`.copione`) con il risultato atteso accanto (`.atteso`): impronte delle
schermate, risposte del mondo simulato, eventi (trasmissioni viste dal mondo, tasti USB, suoni). Per guardare le
schermate di una prova:

```bash
python3 polpo/sim/tests/confronta.py build/sim/polpo_host polpo/sim/tests/01_avvio.copione --immagini /tmp/schermate
```

Dopo una modifica voluta all'interfaccia si controllano le immagini e poi si rigenera il risultato atteso con
`--aggiorna`.

Le righe di un copione (l'elenco completo è in testa a `host/polpo_host.cpp`; `tests/esegui_wasm.mjs` le esegue
allo stesso modo sul modulo WebAssembly):

| Riga | Cosa fa |
|---|---|
| `attendi <ms>`, `tasto <nome>`, `tieni <nome> <ms>`, `scrivi <testo>` | tempo e tastiera |
| `mondo <json>`, `script <json>` | comandi al mondo simulato e ai programmi PolpoScript |
| `seriale <riga>` | una riga di Polpo Link sul cavo USB; stampa le risposte (`< …`) |
| `ble-collega` / `ble-collega abbinato` | il telefono finto si collega via Bluetooth (con `abbinato` crede di avere già un legame) |
| `ble-abbina <codice>` | il telefono finto scrive il codice di 6 cifre: il Polpo lo mostra (ed esce come evento `ble.codice`) solo con *Abbina un dispositivo* aperta; nel simulatore la sequenza dei codici è sempre la stessa |
| `ble <riga>` | una riga di Polpo Link via Bluetooth, a pezzi di MTU − 3 byte; stampa le risposte (`ble< …`) o `ble rifiutato` se il collegamento non è abbinato |
| `ble-stato` | acceso, collegato, cifrato, legame, MTU e, dall'ultima volta, scritture, notifiche e pezzo più lungo |
| `ble-scollega` | il telefono finto chiude il collegamento (per il Polpo è un Bluetooth caduto) |
| `schermo <nome>`, `eventi`, `conta` | impronta dello schermo, eventi del mondo |
| `stato <file>`, `carica <file>`, `avvia`, `ripeti <n> <riga>` | stato permanente, accensione, ripetizioni |

## Il Wi-Fi nell'aria (Sentinella Wi-Fi, dalla 0.7.0)

Due comandi del mondo (righe `mondo <json>` dei copioni, `sim_mondo` per chi ospita) mettono nell'aria trame Wi-Fi
802.11 costruite byte per byte come quelle vere. Arrivano al firmware solo come farebbe con la radio vera: Wi-Fi
acceso, modalità promiscua attiva, radio sintonizzata su quel canale, e solo se il filtro del firmware lascia passare
quel tipo di trama (la Sentinella chiede solo le trame di gestione: le trame di dati vengono scartate dalla finta
radio, come da quella vera). Quando parte l'ultima trama di una raffica, l'evento
`{"tipo":"wifi.aria","trama":…,"inviate":N,"ricevute":K}` dice quante sono arrivate al firmware.

| Comando | Cosa fa |
|---|---|
| `{"cmd":"aria","tipo":"beacon"}` | senza `bssid`: ogni rete della scansione (`reti`) trasmette i suoi beacon sul suo canale, con la sua sicurezza e il suo segnale |
| `{"cmd":"aria","tipo":"beacon","ssid","bssid","canale","sicurezza","rssi"}` | i beacon di una rete; `probe_resp` uguale, ma come probe response indirizzate a un telefono finto |
| `{"cmd":"aria","tipo":"deauth"\|"disassoc","bssid","canale"}` | trame di disconnessione a nome del router `bssid`, verso il telefono finto |
| `{"cmd":"aria","tipo":"probe_req","ssid","canale"}` | il telefono finto cerca una rete (il firmware deve ignorarle) |
| `{"cmd":"aria","tipo":"dati","bssid","canale"}` | traffico di una rete, simile a un EAPOL (la radio non lo deve far arrivare) |
| `{"cmd":"aria","tipo":"flood","ssid","canale","sicurezza"}` | tante reti finte, ognuna con un BSSID nuovo (`02:F1:00:00:…`) e il nome «`ssid` N» |
| `{"cmd":"reti"}` con `reti: [...]`, `aggiungi: {...}` o `togli: "<bssid>"` | cambia le reti della scansione (e dei beacon senza `bssid`): ogni rete ha `ssid`, `bssid`, `canale`, `rssi`, `sicurezza` |

Per tutti: `quante` trame (1, al massimo 2000) una ogni `ogni_ms` millisecondi (100), `canale` 1-14 (6), `rssi` in
dBm (-50). `sicurezza`: `aperta`, `wep`, `wpa`, `wpa2` (predefinita), `wpa/wpa2`, `enterprise`, `wpa3`, `wpa2/wpa3`.
L'indirizzo del telefono finto (`66:55:44:33:22:11`) compare nelle trame ma non deve mai uscire dal firmware: in
`tests/15_sentinella.atteso` non c'è.

## Per il browser

```bash
polpo/sim/scripts/compila_web.sh build/web          # scarica librerie ed Emscripten (versione fissata), compila
for c in polpo/sim/tests/*.copione; do              # le stesse prove, sul modulo WebAssembly
  python3 polpo/sim/tests/confronta.py "node polpo/sim/tests/esegui_wasm.mjs build/web/polpo-sim.wasm" "$c"
done
python site/build.py --out site/_site --check --firmware-web build/web    # il sito con il simulatore vero
```

Il risultato è `polpo-sim.wasm`: un modulo WebAssembly "nudo" (circa 870 KB), senza codice JavaScript generato e
senza funzioni di sistema importate, quindi non può toccare file, rete o orologio del computer che lo esegue.
Espone solo le funzioni di `host/sim.h`. Due compilazioni dagli stessi sorgenti danno lo stesso file, byte per byte.
Le prove per PC e quelle sul modulo usano lo stesso risultato atteso: schermate identiche punto per punto.

## Com'è fatto

- `platform/`: finte intestazioni (`Arduino.h`, `M5Cardputer.h`, `SD.h`, `WiFi.h`, `Preferences.h`, `Wire.h`, `USB.h`,
  `MFRC522_I2C.h`…) e la loro realizzazione in `piattaforma.cpp`: orologio virtuale con eventi programmati, piedini
  con interrupt, RMT, seriale, microSD e impostazioni in memoria.
- `lgfx/lgfx_tutto.cpp`: include i sorgenti del motore grafico così come sono.
- `mondo.cpp`: gli oggetti inventati e i comandi JSON per muoverli; decodifica e racconta ciò che il firmware trasmette.
- `hal/ble.cpp`: il Bluetooth simulato, con il telefono finto di Polpo Link (`hal/ble_finto.h`).
- `host/sim.h`: le ventitré funzioni con cui pagina web, prove e Polpo Studio comandano il simulatore (dalla 0.6.0
  anche le sei `sim_ble_*` del telefono finto di Polpo Link via Bluetooth).
- `host/polpo_host.cpp`: esegue un copione sul PC.
- `scripts/`: `compila_web.sh` (tutto il necessario per il browser), `emscripten.sh` (scarica il compilatore e ne
  controlla l'impronta), `librerie.py` (scarica solo le tre librerie che servono), `incorpora.py` (file d'esempio).
- `../../site/assets/js/simulatore/firmware.js`: carica il modulo in JavaScript; `tests/esegui_wasm.mjs` lo usa per
  le prove, `site/assets/js/simulatore/pagina.js` per la pagina del sito.
