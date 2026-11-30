# PolpoNativo: cosa può chiedere la pagina all'app

Le pagine dell'app (WebView) parlano con il telefono solo attraverso l'oggetto JavaScript `PolpoNativo`
(`MainActivity.kt`). I metodi **sincroni** restituiscono una stringa (spesso JSON) o un booleano. Le operazioni
**lente** rispondono con eventi: l'app chiama `window.__polpoNativo({tipo, ...})` (in JavaScript:
`ascoltaNativo(fn)` in `site/assets/js/studio/link/trasporti.js`). I byte viaggiano in **base64**.

Regole che valgono per tutto il ponte:

- ogni accesso all'hardware chiede prima il permesso di Android, al momento, con una spiegazione;
- niente rete, niente emulazione di carte, niente annunci Bluetooth, niente invio di tasti come una tastiera: il ponte
  non ha metodi per farlo;
- niente scritture Bluetooth, tranne le righe di **Polpo Link verso il Polpo**: solo sulla caratteristica RX del
  servizio del Polpo (`506f6c70-6f4c-696e-6b00-000000000002`), controllata dall'app prima di ogni scrittura; ai
  dispositivi Bluetooth generici il ponte non sa scrivere;
- l'abbinamento Bluetooth l'app lo avvia **solo per il Polpo**, con la finestra di Android in cui la persona scrive il
  codice mostrato sullo schermo del Polpo (che lo permette solo quando lì si apre «Abbina un dispositivo»);
- ciò che trasmette o scrive (infrarossi, scrittura NFC, aggiornamento del firmware) lo chiede la pagina solo dopo la
  modalità laboratorio e una conferma; l'app controlla comunque i limiti scritti qui sotto.

## Generali

| Metodo | Risultato |
|---|---|
| `versione()` | versione dell'app, es. `"0.5.0"` |
| `telefono()` | JSON `{nfc, bluetooth, ir, usbHost}`: `nfc` e `bluetooth` valgono `"assente"`, `"spento"` o `"pronto"`; `ir` e `usbHost` sono booleani |
| `risorsaBase64(percorso)` | il contenuto di un file del sito incluso nell'app (percorso dalla radice, es. `"installa/polpo-cardputer-0.5.0-app.bin"`), in base64; `""` se non c'è |
| `salvaFile(nome, base64)`, `salvaRisorsa(percorso, nome)` | salvataggio con il selettore di Android |

## USB (cavo OTG)

| Metodo | Risultato |
|---|---|
| `usbElenco()` | JSON `[{id, nome, produttore, vid, pid, classi:[int], seriale, polpo, permesso}]`: tutti i dispositivi USB collegati; `seriale` = c'è un driver per usarlo come porta seriale; `polpo` = Espressif (VID 0x303A) |
| `serialeElenco()` | come sopra, solo quelli con `seriale: true` |
| `serialeApri(id, opzioni)` | `opzioni` JSON facoltativo `{baud: 115200, dtr: true, rts: false}`. 1200 baud è rifiutato. Chiede il permesso di Android se serve. Eventi: `seriale.aperta {nome}` oppure `seriale.errore {messaggio}` |
| `serialeScrivi(base64)` | `true` se scritto |
| `serialeLinee(dtr, rts)` | imposta le linee DTR e RTS; `true` se riuscito |
| `serialeBaud(baud)` | cambia velocità (1200 rifiutato); `true` se riuscito |
| `serialeToccoBootloader(id)` | apre e chiude il dispositivo a 1200 baud (DTR basso): l'ESP32-S3 con USB nativa riparte nel bootloader. Solo per l'aggiornamento del firmware. Evento `seriale.tocco {ok, messaggio}` |
| `serialeChiudi()` | chiude la porta aperta |

Eventi: `seriale.dati {dati}`, `seriale.chiusa {motivo: "scollegato" \| "porta chiusa"}`, `usb.cambiati` (dispositivo
collegato o staccato). Una porta seriale per volta.

## NFC del telefono

Solo lettura dei tag e scrittura NDEF (link o testo) su tag **propri**. Nessuna emulazione di carte (niente HCE),
nessun recupero di chiavi, nessuna scrittura di blocchi di protezione.

| Metodo | Risultato |
|---|---|
| `nfcAvvia()` | `true` se la lettura è partita (modalità lettore, finché la pagina non chiama `nfcFerma()` o l'app va in pausa) |
| `nfcFerma()` | ferma la lettura |
| `nfcScrivi(json)` | `{kind: "uri" \| "text", value, lang}` (`value` al massimo 400 byte): scrive sul prossimo tag appoggiato entro 20 s, solo se è già formattato NDEF, scrivibile e c'è spazio; poi rilegge per verificare |

Eventi:

- `nfc.tag {carta}`: `carta` ha la stessa forma della risposta `nfc.read` del Polpo, così l'analisi è la stessa:
  `{present: true, uid, atqa, sak, family, model?, version?, pages?, read_error?, tecnologie: [..]}` (`uid`,
  `version` e `pages` in esadecimale maiuscolo senza spazi; `pages` = memoria dalla pagina 0 per i tag NTAG/Ultralight)
- `nfc.scritto {bytes, model, uid}`, `nfc.errore {messaggio}`, `nfc.stato {stato: "pronto" \| "spento" \| "assente"}`

## Bluetooth LE del telefono

Scansione passiva e, per un dispositivo scelto, solo **lettura** delle caratteristiche e **notifiche**.

| Metodo | Risultato |
|---|---|
| `bleScansiona(ms)` | `ms` ≤ 10000. Evento `ble.risultato {devices: [{name, addr, rssi, mfr_id, connectable}]}` (la stessa forma della risposta `ble.scan` del Polpo) oppure `ble.errore {messaggio}` |
| `bleCollega(addr)` | evento `ble.collegato {addr, servizi: [{uuid, caratteristiche: [{uuid, proprieta: ["read", "notify", "indicate", "write", ...]}]}]}` oppure `ble.errore` |
| `bleLeggi(servizio, caratteristica)` | evento `ble.letto {servizio, caratteristica, dati}` |
| `bleNotifiche(servizio, caratteristica, attive)` | eventi `ble.notifica {servizio, caratteristica, dati}` |
| `bleScollega()` | evento `ble.scollegato {addr, motivo}` |

## Polpo via Bluetooth (dalla 0.6)

Polpo Link sul Bluetooth LE: le stesse righe JSON del cavo USB, sul servizio GATT del Polpo
(`studio/docs/PROTOCOLLO_POLPO_LINK.md`, «Polpo Link via Bluetooth»). Lo usa `TrasportoAndroidBle` in
`site/assets/js/studio/link/trasporti.js`; la sessione è quella del cavo (ping, poi `hello` con la conferma sullo
schermo del Polpo). Codice: `LinkBle.kt` (Android) e `LinkBleDati.kt` (UUID, controllo delle scritture, pezzi, eventi).

| Metodo | Risultato |
|---|---|
| `linkBleCerca(ms)` | `ms` tra 500 e 10 000. Cerca solo gli annunci con il servizio Polpo Link (`506f6c70-6f4c-696e-6b00-000000000001`). Evento `linkble.trovati {dispositivi: [{nome, addr, rssi, abbinato}]}` (al massimo 20, i più vicini per primi; `nome` è quello annunciato, `Polpo-XXXX`, o `""`; `abbinato` = il telefono ha già il legame) oppure `linkble.errore {messaggio}` |
| `linkBleApri(addr)` | collegamento LE, MTU 247, servizi; se il telefono non è abbinato avvia l'abbinamento (finestra di Android con il codice di 6 cifre del Polpo) e ne aspetta l'esito; poi accende le notifiche di TX. Evento `link.aperto {nome, mtu}` oppure `link.errore {messaggio}` |
| `linkBleScrivi(base64)` | mette in coda i byte di **una riga** (con il suo `\n`); `true` se accettati, `false` se il collegamento non è aperto, se non è base64 o se la coda supererebbe 64 KB. L'app la manda in pezzi di al massimo MTU − 3 byte, uno alla volta, con risposta (il successivo parte quando il Polpo ha risposto) |
| `linkBleChiudi()` | chiude il collegamento: evento `link.chiuso {motivo: "porta chiusa"}`. Durante l'apertura la annulla **senza eventi** |

Eventi: `link.dati {dati}` (base64, i pezzi delle righe del Polpo nell'ordine: la pagina li riunisce fino a `\n`),
`link.chiuso {motivo: "scollegato" | "porta chiusa"}` (`scollegato`: il Polpo si è spento o allontanato, il Bluetooth
è stato spento o una scrittura non è riuscita). Un collegamento per volta: `linkBleApri` chiude (o annulla) quello di
prima.

## Infrarossi del telefono

Solo se il telefono ha un emettitore infrarosso (pochi modelli).

| Metodo | Risultato |
|---|---|
| `irTrasmetti(frequenza, tempi)` | `tempi` = JSON di durate in µs, impulso e pausa alternati, primo = impulso. Rifiutato se il telefono non ha l'emettitore, oltre 1024 durate, oltre 2 s in tutto o con frequenza fuori da 20–60 kHz. `true` se trasmesso |

## Dettagli dell'app (versione 0.5, Polpo via Bluetooth dalla 0.6)

Comportamenti precisi dell'app per Android, da tenere presenti nelle pagine:

- **Esiti come eventi.** Anche un rifiuto immediato arriva come evento: `nfcAvvia()` e `nfcScrivi()` restituiscono
  `false` e mandano `nfc.errore {messaggio}` con il motivo vero (NFC spento, contenuto non valido, scrittura già in
  attesa). I metodi Bluetooth non restituiscono niente: errori con `ble.errore`.
- **USB.**
  - L'`id` è il numero che Android dà al dispositivo e **cambia quando il dispositivo si ricollega** (per esempio
    dopo il tocco a 1200 baud il Polpo ricompare nel bootloader con un `id` nuovo, annunciato da `usb.cambiati`).
  - `serialeApri(id)` funziona anche con un solo argomento; opzioni vuote valgono `{baud: 115200, dtr: true, rts: false}`.
    Aprire una porta chiude quella aperta prima.
  - `serialeScrivi` e `serialeLinee` sono sincroni e in ordine (almeno 4 KB per scrittura); `serialeLinee` cambia solo
    le linee diverse, prima DTR. `serialeBaud` accetta da 300 a 4 000 000 baud, mai 1200.
  - `seriale.dati` porta i byte in ordine, senza perdite. Staccando il dispositivo arriva prima `usb.cambiati`, poi
    `seriale.chiusa {motivo: "scollegato"}`.
  - `serialeToccoBootloader(id)` non restituisce niente: l'esito è l'evento `seriale.tocco`.
- **NFC.**
  - La lettura si ferma quando l'app va in secondo piano e riparte da sola al ritorno, se la pagina non ha chiamato
    `nfcFerma()`. Con una scrittura in attesa, il tag appoggiato è usato per la scrittura (niente `nfc.tag`).
  - I tag che non sono ISO 14443-A hanno `atqa: -1` e `sak: -1` e una famiglia come «FeliCa (NFC-F)».
  - `nfc.scritto.bytes` conta i byte che il messaggio occupa sul tag, come il firmware.
- **Bluetooth LE.**
  - `mfr_id` vale `-1` quando l'annuncio non ha dati del produttore (il firmware del Polpo manda 0).
  - `bleScansiona(ms)` porta `ms` tra 500 e 10 000; dopo 5 ricerche in 30 s Android smette di rispondere, quindi
    l'app rifiuta la sesta con un `ble.errore` chiaro.
  - Un collegamento può metterci fino a 15 s prima di «il dispositivo non risponde». `bleScollega()` manda sempre
    `ble.scollegato`. Gli UUID negli eventi sono completi e minuscoli; i metodi accettano anche le forme brevi
    (`"180F"`, `"0x2A19"`).
  - Leggere una caratteristica cifrata di un dispositivo generico può far proporre ad Android l'abbinamento: per quei
    dispositivi l'app non lo avvia mai e la persona può rifiutarlo.
  - Le ricerche (`bleScansiona` e `linkBleCerca`) contano insieme per il limite di 5 ogni 30 s.
- **Polpo via Bluetooth.**
  - Stessi permessi e stesso dialogo di spiegazione del Bluetooth LE («Dispositivi nelle vicinanze», o la posizione
    fino ad Android 11 per la ricerca). Permesso negato, Bluetooth assente o spento: `linkble.errore` o `link.errore`
    con lo stesso messaggio di `ble.errore`.
  - L'abbinamento parte sul collegamento LE già aperto (così Android non prova il Bluetooth classico, che il Polpo non
    ha), dopo la lettura dei servizi. Android mostra la sua finestra; la persona scrive il codice di 6 cifre che compare
    sul Polpo, che lo accetta solo nei 60 s dopo *Impostazioni › Polpo via Bluetooth › Abbina un dispositivo*. Fino a
    90 s di attesa. Codice sbagliato, finestra chiusa o Polpo non pronto: `link.errore` che lo spiega.
  - Tempi: 15 s per ogni passo dell'apertura (un errore 133 al primo collegamento si riprova da solo una volta), 5 s
    per la MTU (poi si va avanti con 23), 10 s per la risposta a ogni pezzo scritto (poi `link.chiuso` «scollegato»).
  - Se il Polpo ha dimenticato il legame («Dimentica gli abbinati») e il telefono no, l'app non può cancellarlo:
    `link.errore` chiede di togliere il Polpo dai dispositivi Bluetooth del telefono e abbinarlo di nuovo.
  - In pausa la ricerca finisce (con i Polpo trovati fin lì); il collegamento resta finché l'app non si chiude.
- **Infrarossi.** Oltre ai limiti scritti sopra valgono le frequenze dichiarate dal telefono, se le dichiara.
  `irTrasmetti` blocca la pagina per tutta la trasmissione (al massimo 2 s).
- **Schermo.** Durante l'aggiornamento del firmware la pagina chiede di tenere lo schermo acceso (Wake Lock, dove la
  WebView lo permette) e lo scrive nella conferma.
