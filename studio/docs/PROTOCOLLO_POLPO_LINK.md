# Polpo Link — protocollo tra Polpo e PC

Righe JSON in UTF-8 sulla porta seriale USB (CDC) del Polpo, terminate da `\n` (`\r` ignorato).
Implementazione: firmware `polpo/src/link/` e `polpo/lib/polpo_core/src/polpo/link/`; PC
`studio/polpo_studio/protocols/link.py` e `devices/link_client.py`. Entrambe sono verificate con
`polpo/test/golden/link_pure.jsonl`.

## Forma dei messaggi

```text
richiesta  {"id":7,"cmd":"ir.send","args":{...}}
risposta   {"id":7,"ok":true,"data":{...}}
errore     {"id":7,"ok":false,"error":{"code":"denied","msg":"rifiutato sul Polpo"}}
evento     {"ev":"rf.code","data":{...}}
```

* `id`: intero 0…4294967295 scelto dal PC; la risposta lo ripete. Gli errori di formato hanno `id` 0.
* Righe inviate al Polpo: **al massimo 2048 byte**; annidamento JSON massimo 6. Le risposte possono essere più lunghe.
* **Una richiesta alla volta**: mentre il Polpo aspetta una conferma o una scansione risponde `busy`
  (tranne a `ping`). Il client di Studio mette in coda e riprova.

## Apertura della porta

DTR attivo e RTS basso **prima** dell'apertura (alcune combinazioni riavviano l'ESP32-S3), accesso esclusivo,
**mai 1200 baud** (è il segnale per entrare nel bootloader; si usa solo di proposito per aggiornare il firmware).

## Sessione

1. `ping` funziona sempre: `{"pong":true,"proto":1}`. Serve a capire se sulla porta c'è un Polpo.
2. `hello {"client":"Polpo Studio"}` fa comparire **"Collegare al PC?"** sullo schermo. Con Sì la risposta
   contiene le stesse informazioni di `info`; con No o dopo 20 s: errore `denied`.
3. Tutti gli altri comandi richiedono la sessione (`not_connected` altrimenti).
4. Il PC invia `ping` ogni 10 s: dopo **120 s** di silenzio il Polpo chiude la sessione.
5. La sessione finisce con `bye`, con Indietro sulla schermata "Collegato al PC" o per inattività:
   il Polpo invia l'evento `link.closed {"reason":"closed_on_device"}`.

## Comandi

| Comando | Argomenti | Risposta / note |
|---|---|---|
| `ping` | — | `pong`, `proto` |
| `hello` | `client` | come `info`; conferma sul Polpo |
| `info` | — | `firmware`, `board`, `battery`, `charging`, `heap_free`, `uptime_s`, `sd{ok,total,used}`, `modules{ir_tx,wifi,ble,usb_hid,rfid2,rf433,ir_unit}` (`available`/`missing`/`unverifiable`), `rf_budget{used_ms,limit_ms}`, `level`, `layout` |
| `diag` | — | `info` + `sd_test`, `i2c` (indirizzi) |
| `bye` | — | chiude la sessione |
| `fs.list` | `path` | `entries[{name,dir,size}]` |
| `fs.read` | `path`, `offset`, `len` (≤768) | `size`, `offset`, `data` (base64), `crc32`, `eof` |
| `fs.write` | `path`, `offset`, `data` (base64, ≤768 byte), `crc32`, `final` | scrive in `path.part`, rinomina con `final`; `offset` deve essere uguale a quanto già scritto; file ≤256 KB; in `/polpo/badusb/` conferma sul Polpo |
| `fs.delete` | `path` | — |
| `ir.send` | `file`+`name`, oppure `raw`+`frequency`+`duty`+`timings`, oppure `protocol`+`address`+`command` | — |
| `ir.learn.start` / `stop` | — | eventi `ir.learned` |
| `rf.rx.start` / `stop` | — | eventi `rf.code {protocol,bits,value,pulse_us}` |
| `rf.raw.start` / `snapshot` / `stop` | — | `snapshot`: `count`, `timings` (≤300), `stats` |
| `rf.tx` | `file` (un `.sub` sulla microSD) | **conferma sul Polpo**; solo 433,05–434,79 MHz; errore `budget` oltre il limite orario |
| `nfc.read` | — | `present`, `uid`, `atqa`, `sak`, `family`, `model`, `version`, `pages` |
| `nfc.write_ndef` | `kind` (`uri`/`text`), `value` (≤400 byte), `lang` | **conferma sul Polpo**, poi 15 s per appoggiare il tag; scrittura verificata |
| `wifi.scan` | — | `networks[{ssid,bssid,rssi,channel,auth}]` (≤30) |
| `ble.scan` | `ms` (≤10000) | `devices[{name,addr,rssi,mfr_id,connectable}]` (≤40) |
| `wids.start` | `channel` (0 = salta i canali 1–13 ogni 250 ms, oppure 1–13 fisso), `mine` (facoltativo: `[{ssid, bssids[]}]`, ≤ 8 reti × 4 BSSID) | `channel`; la Sentinella Wi-Fi ascolta (vedi sotto); `busy` se è già accesa |
| `wids.stop` | — | spegne la Sentinella |
| `net.saved` | — | `networks[{ssid, mine}]`: le reti salvate sul Polpo (≤ 8). **Le password non escono mai dal Polpo** |
| `net.save` | `ssid` (≤ 32 byte), `password` (8–63 caratteri, oppure vuota per una rete aperta), `mine` (vero se è una rete tua) | **conferma sul Polpo** («Salvare la rete …?»); la password resta nella memoria del Polpo (NVS, non cifrata) |
| `net.forget` | `ssid` | dimentica la rete e la sua password |
| `net.connect` | `ssid` (una rete salvata) | come `net.info`; errore `io_error` con il motivo (password sbagliata, rete assente) |
| `net.disconnect` | — | — |
| `net.info` | — | `connected`, `ssid`, `bssid`, `channel`, `rssi`, `ip`, `mask`, `gateway`, `dns[]`, `mac`, `mine` |
| `net.discover` | — | `devices[{ip, mac, name, services[]}]` (≤ 64): i dispositivi della **tua** rete (vedi sotto) |
| `net.ports` | `ip` | `open[{port, service}]`: le porte comuni aperte di un dispositivo della **tua** rete (vedi sotto) |
| `net.ping` | `host` (IP o nome), `count` (1–10) | `ip`, `replies[{seq, ms}]` (`ms` = null se non risponde), `lost`, `min`, `avg`, `max` |
| `net.dns` | `name` | `addresses[]` |
| `ui.profile` | `profile` (facoltativo: `tutto`, `radio`, `rete`, `casa`) | `profile`, `profiles[]`: il profilo della Home (vedi sotto); senza argomenti lo legge |
| `wids.state` | — | `active`, `channel`, `frames` (trame di gestione viste), `networks[{ssid,bssid,channel,auth,rssi,mine}]` (≤ 40), `channels[{channel,networks,frames}]` (13), `alarms[…]` (gli ultimi ≤ 20, come l'evento) |
| `gpio.i2c_scan` | — | `devices[{addr,name}]` |
| `gpio.pins` | — | `g1`, `g2` |
| `script.check` | `file` (un `.polpo` dentro `/polpo/script`) | `valid`, `line`, `message`: controlla il programma senza eseguirlo |
| `script.run` | `file`, `paused` (facoltativo: si ferma sulla prima riga) | **conferma sul Polpo**; `busy` se un altro programma sta girando |
| `script.stop` / `pause` / `resume` | — | fermare, mettere in pausa (alla riga successiva), riprendere |
| `script.step` | `mode`: `into`, `over`, `out` | un passo: entra nelle funzioni, le scavalca, esce da quella in corso |
| `script.breakpoints` | `lines` (≤ 32 numeri di riga) | punti di sosta |
| `script.state` | `vars` (facoltativo) | `state` (`none`, `running`, `waiting`, `paused`, `done`, `failed`), `line`, `file`, `error`; con `vars` e in pausa anche `vars[{name,value,local}]` (≤ 48) e `stack[{function,line}]` |

Percorsi: solo dentro `/polpo`, senza `..` né `//`, caratteri `A-Z a-z 0-9 _ - . /`, 6–96 caratteri.

Non esiste un comando per **eseguire** script BadUSB dal PC: gli script si copiano e partono solo dal Polpo.

### Programmi PolpoScript

I comandi `script.*` riguardano le mini-app in PolpoScript (`polpo/docs/POLPOSCRIPT.md`), che sono un'altra cosa
rispetto agli script BadUSB: un programma PolpoScript può solo disegnare, suonare, leggere i tasti e i file dei
propri dati; non ha funzioni per trasmettere né per scrivere come una tastiera. Il PC copia il file con `fs.write`
in `/polpo/script`, lo fa controllare con `script.check` e chiede di avviarlo con `script.run`, che **mostra una
conferma sul Polpo**. Eventi inviati mentre il programma gira:

```text
{"ev":"script.print","data":{"text":"giro 1 2"}}        una riga scritta con scrivi(); al massimo 40 al secondo,
                                                         le altre sono contate in "dropped" nella riga successiva
{"ev":"script.paused","data":{"line":7}}                 fermo su una riga (passo passo o punto di sosta)
{"ev":"script.end","data":{"line":5,"error":""}}         finito; con un errore, "error" lo spiega;
                                                         con "stopped":true è stato fermato (G0, script.stop, bye)
```

Chiudere il collegamento (`bye`, o «scollega» sul Polpo) chiude anche il programma in corso.

## Codici di errore

`bad_json`, `bad_request`, `line_too_long`, `unknown_cmd`, `not_connected`, `busy`, `bad_args`, `io_error`,
`no_hardware`, `too_large`, `denied`, `timeout`, `unsupported`, `budget`.

## Sentinella Wi-Fi (dalla 0.7.0)

Un sensore **solo in ascolto** che segnala gli attacchi Wi-Fi intorno a te. Il Polpo mette la radio in modalità
promiscua con il filtro **solo trame di gestione**: le trame di dati (i contenuti) non arrivano nemmeno al firmware.
Il firmware **non può trasmettere** trame Wi-Fi fatte a mano: la funzione non c'è (lo controlla la CI).

- Dalle trame legge solo: tipo e sottotipo, il BSSID della rete (l'indirizzo del router, pubblico), dai beacon e dalle
  probe response il nome della rete e la sicurezza. Gli indirizzi dei **dispositivi delle persone** non si leggono né
  si conservano; le richieste di probe sono ignorate; niente EAPOL, handshake o PMKID.
- Eventi `wids.alarm {type, ssid, bssid, channel, count, rssi, t_s}` (al massimo uno ogni 30 s per rete e tipo):
  - `deauth`: almeno 10 trame di disconnessione (deauthentication o disassociation) per la stessa rete in 2 s;
  - `twin`: «rete gemella», una rete con lo stesso nome di un'altra ma BSSID diverso **e** sicurezza più debole
    (per esempio aperta invece di WPA2): le reti con più router e la stessa sicurezza sono normali e non suonano;
  - `impostor`: una delle **tue reti** (`mine`) trasmessa da un BSSID che non è suo;
  - `beacon_flood`: almeno 30 BSSID mai visti prima in 60 s (molte reti finte che compaiono insieme). Nei primi
    20 s dopo l'accensione e dopo ogni cambio di canale la Sentinella impara le reti che ci sono già: lì i BSSID
    nuovi non contano, così un palazzo con molte reti non fa scattare l'allarme.
  `count` è il numero di trame che hanno fatto scattare l'allarme; `t_s` i secondi dall'accensione della Sentinella.
- Evento `wids.stats {frames, networks, channel}` ogni 2 s mentre è accesa.
- `wids.start` senza `mine` usa le reti salvate sul Polpo (`/polpo/wifi/mie_reti.json`). Mentre la Sentinella è
  accesa `wifi.scan` risponde `busy`. Si spegne con `wids.stop`, alla fine della sessione o con `bye`.
- `auth`: `open`, `wep`, `wpa`, `wpa2`, `wpa3`, `unknown`.
- Sul Polpo è anche un'app (*Wi-Fi › Sentinella*) con le stesse regole; le «mie reti» stanno in
  `/polpo/wifi/mie_reti.json` (`[{"ssid": "…", "bssids": ["AA:BB:CC:DD:EE:FF"]}]`).

## Rete e strumenti di rete (dalla 0.8.0)

Il Polpo si collega come un telefono alle reti Wi-Fi **salvate** (fino a 8), con la password data da te sul Polpo o
da Polpo Studio (con conferma sullo schermo). Collegato, offre alcuni strumenti di rete. Regole:

- **Solo sulla tua rete.** `net.discover` e `net.ports` funzionano solo se la rete a cui il Polpo è collegato è
  salvata come **tua** (`mine`), solo dentro la sua sottorete **privata** (10.x, 172.16–31.x, 192.168.x) e al massimo
  sui 254 indirizzi del /24 in cui sta il Polpo. Altrimenti errore `denied` con il motivo. Niente indirizzi pubblici.
- `net.discover`: richieste ARP alla sottorete, poi i nomi da mDNS (servizi comuni: stampanti, Chromecast, AirPlay,
  condivisioni) e da SSDP (solo l'intestazione SERVER, nessuna pagina scaricata).
- `net.ports`: un solo dispositivo per volta, solo connessioni TCP a un elenco fisso di 20 porte comuni (21, 22, 23,
  25, 53, 80, 110, 139, 143, 443, 445, 515, 548, 554, 631, 1883, 3389, 8080, 8443, 9100), una alla volta, 300 ms
  ciascuna. Si guarda solo se la porta accetta il collegamento: nessun dato inviato, nessuna prova di password,
  nessuna ricerca di vulnerabilità.
- `net.ping` e `net.dns` funzionano verso qualsiasi indirizzo (servono a capire se la connessione va).
- Mentre il Polpo è collegato a una rete la Sentinella Wi-Fi non si accende (`busy`) e viceversa.
- Sul Polpo: *Rete* nel menu (reti salvate, collega, informazioni, dispositivi, porte, ping con grafico, DNS) e
  *Wi-Fi › Cercatore di segnale* (suona più in fretta avvicinandosi al router scelto).

### Profili, ultima app e menu di accensione (sul Polpo)

- **Profili della Home** (*Impostazioni › Profilo* o `ui.profile`): `tutto` (tutte le app), `radio` (Infrarossi,
  Radio 433 MHz, NFC, GPIO e I2C, Script), `rete` (Wi-Fi, Bluetooth, Rete, BadUSB), `casa` (Infrarossi, Radio
  433 MHz, Rete, Script). File, Diagnostica, Impostazioni e Info ci sono sempre.
- **Fn + Tab** torna all'ultima app usata prima di quella aperta (come «alt-tab»).
- **Fn + `** apre il menu di accensione: *Spegni lo schermo* (si riaccende con un tasto), *Sospendi* (si riprende
  con il tasto laterale G0), *Spegni* (sonno profondo, si riaccende con G0; per spegnere del tutto c'è
  l'interruttore), *Chiudi l'app*, *Riavvia*.

## Polpo Link via Bluetooth (dalla 0.6.0)

Le stesse righe JSON, gli stessi comandi e la stessa sessione passano anche su **Bluetooth Low Energy**. Il cavo USB
resta com'è; il Bluetooth si aggiunge.

**Spento di serie.** Si accende sul Polpo in *Impostazioni › Polpo via Bluetooth*. Spento, il Polpo non annuncia
niente e non accetta collegamenti per il Link.

**Servizio GATT** (UUID a 128 bit propri del Polpo):

| Cosa | UUID | Proprietà |
|---|---|---|
| Servizio «Polpo Link» | `506f6c70-6f4c-696e-6b00-000000000001` | annunciato quando il Link via Bluetooth è acceso |
| RX (client → Polpo) | `506f6c70-6f4c-696e-6b00-000000000002` | scrittura con risposta; cifrata e autenticata |
| TX (Polpo → client) | `506f6c70-6f4c-696e-6b00-000000000003` | notifiche; cifrata e autenticata |

- Nome annunciato: `Polpo-XXXX` (ultime 4 cifre esadecimali dell'indirizzo Bluetooth).
- **Righe**: i byte delle righe, ciascuna terminata da `\n`, spezzati in pezzi lunghi al massimo MTU − 3 byte; chi
  riceve li riunisce fino a `\n`. Stessi limiti del cavo (righe verso il Polpo al massimo 2048 byte). Il Polpo chiede
  MTU 247. Il client scrive un pezzo alla volta e aspetta la risposta prima del successivo.
- **Abbinamento** (LE Secure Connections, protezione MITM, legame salvato): il Polpo mostra sul suo schermo un
  **codice di 6 cifre** da inserire sul telefono o sul computer. L'abbinamento è possibile solo nei 60 secondi dopo
  *Impostazioni › Polpo via Bluetooth › Abbina un dispositivo*; fuori da quella finestra un dispositivo non abbinato
  viene scollegato. *Dimentica gli abbinati* cancella tutti i legami.
- **Sessione**: come sul cavo. `hello` chiede conferma sullo schermo («… via Bluetooth. Accetti?»). C'è **una sola
  sessione** alla volta: `ping` risponde su entrambi i canali, ma un `hello` dall'altro canale mentre una sessione è
  aperta riceve `busy`. Le risposte tornano sul canale che ha fatto la richiesta; gli eventi vanno su quello della
  sessione. Se il collegamento Bluetooth cade, la sessione finisce come con `bye` (evento `link.closed` perso).
- `info` (e quindi la risposta a `hello`) ha in più `"via": "usb"` oppure `"via": "ble"`.
- Il Bluetooth non ha la regola dei 1200 baud né le linee DTR/RTS.
- Il telecomando multimediale Bluetooth del Polpo (HID) non si può usare mentre il Link via Bluetooth è acceso.

## Polpo Bridge

Lo sketch `studio/bridge/polpo_bridge` usa lo stesso formato a 115200 baud, senza sessione né conferme:
`ping`, `hello`, `pin.mode`, `pin.read`, `pin.write`, `adc.read`, `i2c.scan`, `ow.reset`, `ow.search`.
