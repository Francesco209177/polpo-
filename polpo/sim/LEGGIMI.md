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
| Wi-Fi | **simulato**: la scansione restituisce reti inventate (anche di un solo canale e di un solo router, per il Cercatore di segnale). Per la Sentinella il driver vero (`src/hal/wifi_sniffer.cpp`) gira così com'è sopra una finta radio (`platform/esp_wifi.h`): modalità promiscua, canale e filtro funzionano come in ESP-IDF, le trame arrivano dal mondo (comando `aria`) |
| Rete (Wi-Fi in stazione, lwIP: `src/hal/net.cpp`) | **simulata per intero** (`sim/hal/net.cpp`) sopra una rete locale inventata (comando `lan`). Regole, ritmo delle porte, lettura delle risposte mDNS e SSDP, reti salvate e app sono il codice vero (`polpo/rete`, `apps/rete_runner.cpp`, `apps/rete_app.cpp`); i socket, l'ARP, il ping e il DNS veri **non** sono provati |
| Sonno e riavvio (`src/hal/power.cpp`) | **simulati** (`sim/hal/power.cpp`): niente si spegne, il simulatore racconta `polpo.sonno` / `polpo.risveglio` / `polpo.riavvio`; il G0 simulato sveglia. Il sonno profondo qui finisce come un risveglio, senza ripartire da capo |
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
| `attendi <ms>`, `tasto <nome>`, `tieni <nome> <ms>`, `scrivi <testo>` | tempo e tastiera; `tasto fn+<nome>` tiene premuto anche Fn (es. `tasto fn+tab`, `tasto fn+indietro`) |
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

## La rete locale inventata (Rete, dalla 0.8.0)

Il Polpo si collega a **una** rete Wi-Fi del mondo simulato, con i suoi dispositivi e un pezzo di Internet finto.
All'accensione c'è la rete di casa di sempre: `Casa-Bianchi` (password `tartaruga42`, la stessa rete della
scansione), il Polpo a `192.168.1.23/24`, e cinque dispositivi: il router `192.168.1.1` (risponde all'SSDP come
FRITZ!Box, porte 53, 80, 443), la stampante `192.168.1.40` («Stampante ufficio», mDNS `_ipp._tcp` e `_printer._tcp`,
porte 80, 443, 515, 631, 9100), un Chromecast `192.168.1.51` («TV Soggiorno» nel TXT `fn=`, porta 8443), un NAS
`192.168.1.60` (condivisioni e pagina web, porte 22, 80, 139, 443, 445, 548) e un telefono `192.168.1.77` che
risponde solo all'ARP e al ping. Il DNS conosce `www.esempio.it` e `posta.esempio.it`.

Il comando `{"cmd":"lan", …}` cambia solo i campi che ci sono:

| Campo | Cosa fa |
|---|---|
| `ssid`, `password`, `bssid`, `canale`, `rssi` | la rete (un `ssid` nuovo la «accende»: chi era collegato alla vecchia la perde) |
| `ip`, `maschera`, `gateway`, `dns: [...]` | gli indirizzi che il Polpo riceve collegandosi (anche pubblici, per provare i rifiuti) |
| `host: [{ip, mac, nome, fn, servizi: ["_ipp._tcp"], server, st, porte: [80], ping_ms, perdi: [3], arp}]` | i dispositivi (sostituiscono quelli di prima): `nome` e `servizi` per mDNS, `server` e `st` per l'SSDP, le porte TCP aperte, il tempo di ping e i ping a cui non rispondono (1, 2, …); `arp: false` = non risponde all'ARP |
| `nomi: {"www.esempio.it": "93.184.216.34"}` | il DNS (sostituisce quello di prima) |
| `internet: {ping_ms, perdi: [4]}` | il ping verso gli indirizzi fuori dalla rete |
| `caduta: true` / `spegni: true` | il router smette di rispondere (il collegamento cade) / la rete sparisce |

Le risposte mDNS e SSDP sono costruite byte per byte come quelle vere e lette dalle funzioni vere del firmware. I tempi
seguono quelli del Cardputer nell'orologio virtuale: collegamento 1,2 s (2,5 s per una password sbagliata, 3 s se la
rete non c'è), scoperta circa 8 s (ARP a gruppi di 8 ogni 150 ms, poi 1,5 s di mDNS e 1,5 s di SSDP), una porta ogni
300 ms, un ping al secondo. Eventi per chi ospita (la password non c'è mai):

- `{"tipo":"rete.collegamento","ssid":…,"esito":"collegato"|<motivo>}`;
- `{"tipo":"rete.scoperta","arp":253,"primo":…,"ultimo":…,"mdns":11,"ssdp":1}`: quanti indirizzi riceverebbero la
  richiesta ARP (mai più del /24 del Polpo) e quante domande mDNS;
- `{"tipo":"rete.porta","ip":…,"porta":…,"ms":…}` per ogni collegamento a una porta (si vede il passo di 300 ms);
- `{"tipo":"rete.ping","ip":…,"richieste":…}` e `{"tipo":"rete.dns","nome":…}`.

Le reti salvate stanno nelle impostazioni (spazio `polpo_reti`, chiavi di testo): lo stato salvato con
`sim_stato_esporta` le contiene, **password comprese**, come la memoria del Cardputer vero. Il formato resta
`POLPOSIM1`: le chiavi di testo sono una parte in più in fondo, e gli stati salvati prima si leggono ancora.

## Sonno e risveglio (menu di accensione, dalla 0.8.0)

Con **Fn + `** il firmware apre il menu di accensione. Nel simulatore *Spegni lo schermo* porta la luminosità a 0
(evento `luminosita`), *Sospendi* e *Spegni* raccontano `{"tipo":"polpo.sonno","modo":"leggero"|"profondo"}` e
lasciano lo schermo nero finché non arriva il G0 simulato (`sim_g0`, `tasto g0` nei copioni), che dà
`{"tipo":"polpo.risveglio"}`; gli altri tasti non lo svegliano. *Riavvia* dà `{"tipo":"polpo.riavvio"}` e torna alla
scrivania senza ripartire da capo.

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
- `hal/net.cpp`: il Wi-Fi in stazione e gli strumenti di rete sopra la rete locale inventata; `hal/power.cpp`: sonno e
  riavvio come eventi.
- `host/sim.h`: le ventitré funzioni con cui pagina web, prove e Polpo Studio comandano il simulatore (dalla 0.6.0
  anche le sei `sim_ble_*` del telefono finto di Polpo Link via Bluetooth).
- `host/polpo_host.cpp`: esegue un copione sul PC.
- `scripts/`: `compila_web.sh` (tutto il necessario per il browser), `emscripten.sh` (scarica il compilatore e ne
  controlla l'impronta), `librerie.py` (scarica solo le tre librerie che servono), `incorpora.py` (file d'esempio).
- `../../site/assets/js/simulatore/firmware.js`: carica il modulo in JavaScript; `tests/esegui_wasm.mjs` lo usa per
  le prove, `site/assets/js/simulatore/pagina.js` per la pagina del sito.
