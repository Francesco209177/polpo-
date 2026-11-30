# Polpo — manuale d'uso

Il Polpo è un multi-tool tascabile fai-da-te, ispirato al Flipper Zero, costruito su un **M5Stack Cardputer** con moduli a innesto. Non serve saldare.

Il firmware (il programma del dispositivo) è scritto da zero, con interfaccia in italiano.

> **Regola d'oro.** Usa il Polpo solo su dispositivi tuoi o con un permesso scritto. Copiare badge o telecomandi altrui, disturbare le frequenze o usare la tastiera USB su computer di altri è reato.

---

## 1. Cosa comprare (Amazon.it o negozio M5Stack)

| Pezzo | A cosa serve | Prezzo indicativo |
|---|---|---|
| **M5Stack Cardputer Adv** (oppure il vecchio Cardputer v1.1) | Il dispositivo: schermo, tastiera, batteria, LED infrarosso, Wi-Fi, Bluetooth, USB | 30–50 € |
| **microSD** da 4–32 GB | Salva telecomandi, segnali, script, letture | 5–8 € |
| M5Stack **Unit RFID2** (WS1850S) | NFC a 13,56 MHz | 5–10 € |
| M5Stack **Unit RF433R** e **Unit RF433T** | Ricevere e trasmettere a 433,92 MHz | 4–10 € l'uno |
| M5Stack **Unit HUB** (facoltativo) | Collegare RF433R e RF433T insieme | 3–6 € |
| M5Stack **IR Unit** (facoltativo) | *Imparare* i telecomandi a infrarossi | 4–8 € |

Ogni modulo M5Stack ha già il suo cavetto Grove a 4 fili.

Prima di comprare puoi provare il Polpo nel **simulatore** del sito: <https://francesco209177.github.io/polpo-/simulatore/>.

Nel simulatore gira **lo stesso firmware** che installi sul Cardputer: menu, schermate e file sono quelli veri.
Finti sono solo gli oggetti attorno, perché un browser non ha antenne né infrarossi:

- nei pannelli accanto allo schermo colleghi i moduli virtuali alla porta Grove, appoggi un tag NFC, premi un telecomando a infrarossi o a 433 MHz e guardi un televisore, una presa e un PC finti reagire;
- nessun segnale esce dal computer: ogni trasmissione è scritta nel registro come *simulata*;
- file, livello e impostazioni restano salvati nel browser.

Il simulatore non può dirti se sul dispositivo vero funzionano driver, tempi e memoria: quello si scopre solo
con un Cardputer in mano. La versione precedente, riscritta a mano, è ancora in `polpo/simulator/index.html`.

---

## 2. Installare il firmware (una volta sola)

Ti servono:

- un computer con **Google Chrome** o **Microsoft Edge**;
- un cavo **USB-C dati** (alcuni cavi caricano soltanto).

1. Metti il Cardputer in **modalità download**:
   - spegni il Cardputer con l'interruttore laterale;
   - tieni premuto il tasto **G0** (il tastino sul lato);
   - collega il cavo USB al computer;
   - rilascia G0.

   Lo schermo resta nero: è normale.
2. Apri la pagina **Installa** del sito del Polpo: <https://francesco209177.github.io/polpo-/installa/>.
3. Premi **Installa Polpo**, scegli la porta che compare (es. "USB JTAG/serial debug unit") e aspetta la fine (circa 1 minuto).
4. Scollega il cavo, accendi il Cardputer: compare il polpo.

**In alternativa**, senza il sito: scarica `polpo-cardputer-0.2.0.bin` dalla cartella `polpo/release/`, metti il Cardputer in modalità download, apri <https://adafruit.github.io/Adafruit_WebSerial_ESPTool/>, premi **Connect**, scegli la porta, imposta l'indirizzo **0x0** nella prima riga, scegli il file `.bin` e premi **Program**.

**Se qualcosa va storto:** ripeti dal punto 1. La modalità download con G0 funziona sempre, anche se il firmware è rovinato. Per tornare al firmware originale M5Stack usa **M5Burner** sul computer.

---

## 3. Primo avvio

1. Inserisci la microSD, formattata **FAT32**, prima di accendere.

   Il Polpo crea la cartella `/polpo` con dentro dei file di esempio:
   - un telecomando TV;
   - tre script BadUSB innocui;
   - un `LEGGIMI.txt`.
2. Sul desktop vedi il polpo: il livello cresce quando usi le funzioni. Premi **OK** (Invio) per il menu.
3. Comandi:

| Tasto | Funzione |
|---|---|
| `;` `.` | su / giù (le frecce sono stampate sui tasti) |
| `,` `/` | sinistra / destra (pagina su / giù nei menu) |
| **Invio** | apri, conferma, invia |
| `` ` `` (ESC) o **del** | indietro |
| **G0** (tasto laterale) | indietro, anche nei campi di testo |

---

## 4. Le funzioni

### Infrarossi

- **Universale: televisori / audio.** Invia lo stesso tasto (accendi, volume, muto, canali) a tutte le marche della libreria integrata:
  - TV: Samsung, LG, Sony, Philips, Panasonic, Toshiba;
  - audio: Sony, Yamaha.

  Punta il LED sul lato e premi OK appena il dispositivo reagisce.
- **I miei telecomandi.** Apre i file `.ir` in `/polpo/ir/`.
  - Il formato è lo stesso delle grandi raccolte di telecomandi della community: puoi copiare lì i file scaricati.
  - Protocolli: NEC, NECext, NEC42, Samsung32, RC5, RC5X, RC6, SIRC (12/15/20), Kaseikyo, RCA, Pioneer e RAW.
  - File al massimo di 48 KB: dividi i telecomandi molto grandi in più file. I segnali RAW possono durare al massimo 2 secondi.
- **Impara un telecomando.** Serve la **IR Unit** sulla porta Grove: il Cardputer da solo non può ricevere infrarossi.
  - Punta il telecomando originale da 5–10 cm e premi un tasto.
  - Il Polpo riconosce il protocollo o salva il segnale grezzo (RAW) in `/polpo/ir/imparati.ir`. Ogni nuovo tasto viene aggiunto in fondo al file: quelli già salvati restano.
  - Con `t` provi il tasto, con `r` ascolti di nuovo.

### Radio 433 MHz

Collega **RF433R** (ricevitore) e/o **RF433T** (trasmettitore) alla porta Grove. Con la Unit HUB possono restare collegati insieme.

- **Ricevi codici fissi.** Mostra i codici dei telecomandi a codice fisso (PT2262/EV1527, come quelli di prese radiocomandate e campanelli economici). Da qui puoi salvarli o ritrasmetterli.
- **Registra RAW.** Tieni premuto il tuo telecomando e premi OK. Vedi:
  - la forma d'onda;
  - la durata minima e massima;
  - il rapporto tra impulsi (1:3 indica un codice fisso).
- **Segnali salvati.** File `.sub` in `/polpo/rf433/`. Sono compatibili con i file "Princeton" (fino a 32 bit) e RAW di altri strumenti, a 433,92 MHz.
- **Limite di trasmissione.** Il Polpo trasmette al massimo l'8% del tempo in un'ora (la legge europea consente il 10% a 10 mW), e ogni invio dura al massimo 2 secondi. Il conteggio resta salvato anche se spegni e riaccendi.

Cosa **non** fa:

- non copia i codici variabili (*rolling code*) di cancelli, garage e auto moderni;
- non prova codici a caso;
- non disturba le frequenze.

### NFC

Collega la **Unit RFID2** (indirizzo I2C 0x28).

- **Leggi carta o tag.** Mostra:
  - UID, ATQA, SAK e famiglia di qualsiasi carta ISO 14443-A;
  - per i tag NTAG/Ultralight, anche il modello, la memoria e il contenuto NDEF (link, testo).

  Con `s` salvi la lettura in `/polpo/nfc/`.
- **Scrivi un link / un testo.**
  - Scrive un messaggio NDEF su un tag NTAG213/215/216 **tuo**.
  - Il Polpo controlla prima che il tag sia formattato, scrivibile e senza blocchi, poi rilegge per verificare.
  - Un tag NTAG213 vuoto costa pochi centesimi.

Non emula carte, non legge carte crittografate (bancomat, badge moderni) e non lavora a 125 kHz.

### BadUSB

Il Cardputer collegato via USB al **tuo** computer si comporta come una tastiera e digita gli script `.txt` che trovi in `/polpo/badusb/`.

1. Scegli il layout **IT** o **US** uguale a quello del computer (Impostazioni o menu BadUSB).
2. Scegli lo script: il Polpo mostra righe, caratteri e attese, e chiede conferma.
3. Dopo 3 secondi di conto alla rovescia parte; **qualsiasi tasto lo ferma**.

Comandi supportati:

- `REM`, `DELAY`, `DEFAULT_DELAY`;
- `STRING`, `STRINGLN`, `REPEAT`;
- tasti speciali: `ENTER`, `TAB`, `ESC`, frecce, `F1`–`F12`;
- combinazioni come `GUI r` o `CTRL ALT DELETE`.

Limiti: 32 KB, 2000 righe e 1200 azioni (una riga `STRING` o un tasto = un'azione; `REPEAT` le moltiplica).

Con il layout IT i caratteri `` ` `` e `~` non esistono: lo script viene rifiutato con il numero di riga.

Nota: il computer vede sempre una "tastiera" quando colleghi il Polpo. Su macOS può comparire l'assistente tastiera: chiudilo.

### Bluetooth

- **Scansione dispositivi.** Elenca i dispositivi Bluetooth LE vicini con:
  - nome, segnale (dBm), produttore e indirizzo.

  Con `s` salvi un file CSV in `/polpo/logs/`.
- **Telecomando multimediale.** Abbina "Polpo Remote" al tuo telefono o PC. Poi:
  - `;` `.` regolano il volume;
  - `,` `/` cambiano brano;
  - OK fa play/pausa;
  - `m` toglie l'audio.

  Il telecomando non si può usare mentre **Polpo via Bluetooth** è acceso (vedi sotto): spegnilo prima in
  Impostazioni.

### Wi-Fi

- **Scansione reti.** Mostra nome, canale, segnale e sicurezza; le reti aperte o WEP sono evidenziate.
  - `c` apre il grafico dei canali, con il canale consigliato per il **tuo** router;
  - `s` salva un CSV.

#### Sentinella — dalla versione 0.7.0

Un sensore **solo in ascolto** che ti avvisa se intorno a te c'è un attacco Wi-Fi. Si accende aprendo
*Wi-Fi › Sentinella* e si spegne uscendo: non resta niente acceso di nascosto.

- **Cosa riconosce** (ogni allarme suona, con i suoni accesi, e compare in un riquadro rosso; al massimo uno ogni
  30 secondi per rete e tipo):
  - **Disconnessioni forzate**: almeno 10 trame di disconnessione (deauthentication o disassociation) per la stessa
    rete in 2 secondi. È il modo per staccare telefoni e computer dal Wi-Fi, a volte per spingerli su una rete falsa.
  - **Rete gemella**: una rete con lo stesso nome di un'altra ma un router diverso **e** meno protetta (per esempio
    aperta invece che WPA2). Le reti con più router o ripetitori e la stessa sicurezza sono normali e non suonano.
  - **Impostore**: una delle **tue reti** trasmessa da un router che non è nel tuo elenco.
  - **Pioggia di reti finte**: almeno 30 reti mai viste prima in 60 secondi. I primi 20 secondi dopo l'accensione (e
    dopo ogni cambio di canale) la Sentinella impara le reti che ci sono già, così in un condominio con 40 reti non
    suona appena accesa.
- **Il quadro** mostra il canale in ascolto, le trame al secondo, le reti sentite e l'ultimo allarme.
  - `,` `/` scelgono il canale: **tutti** (salta da 1 a 13, 250 ms ciascuno) oppure uno **fisso**. Per sorvegliare
    la tua rete scegli il suo canale: saltando, la Sentinella resta su ogni canale solo un tredicesimo del tempo e un
    attacco breve può sfuggire.
  - **OK** apre il menu: *Allarmi* (con la spiegazione di ognuno), *Canali* (grafico delle reti e delle trame per
    canale), *Reti viste*, *Le mie reti*, *Salva gli allarmi*, *Cosa fa*. Scorciatoie: `a` allarmi, `g` canali,
    `r` reti, `m` mie reti, `s` salva.
- **Le mie reti.** In *Reti viste* scegli la tua rete (nome e router) e **Aggiungi alle mie reti**; se hai più router o
  ripetitori aggiungili tutti (fino a 8 reti con 4 router ciascuna). Si salvano in `/polpo/wifi/mie_reti.json`
  (`[{"ssid": "Casa", "bssids": ["AA:BB:CC:DD:EE:FF"]}]`, si può correggere anche a mano). Senza microSD restano
  solo finché il Polpo è acceso.
- **Salva gli allarmi** aggiunge in fondo a `/polpo/logs/sentinella.csv` gli allarmi di quell'ascolto, e solo
  quelli: secondi dall'accensione della Sentinella, tipo, nome della rete, router (BSSID), canale, trame. Vale finché
  non esci dalla Sentinella.
- **Cosa non fa, mai.** Non trasmette niente: il firmware non ha nemmeno la funzione per inviare trame Wi-Fi fatte a
  mano (niente disconnessioni, reti finte o gemelle: lo controlla la CI). Ascolta solo le **trame di gestione**: le
  trame di dati, cioè il traffico delle reti, sono scartate dalla radio prima ancora di arrivare al firmware, quindi
  niente password, handshake o PMKID. Dei beacon legge solo nome della rete, router (BSSID, l'indirizzo pubblico del
  router), sicurezza e canale.
- **Riservatezza.** Gli indirizzi dei **dispositivi delle persone** (telefoni, computer) non vengono letti né
  conservati, e le richieste dei telefoni che cercano le loro reti (probe request) sono ignorate. Reti e allarmi
  stanno in memoria solo finché la Sentinella è accesa.
- **Falsi allarmi possibili.** Un router riconfigurato con una sicurezza diversa, una rete ospiti aperta con lo
  stesso nome di quella di casa, oppure camminare in centro con molte reti nuove intorno (pioggia di reti finte).
- Mentre la Sentinella ascolta, la *Scansione reti* non si può usare (la radio è occupata); da Polpo Studio la
  Sentinella si accende con i comandi `wids.*` di Polpo Link.

### GPIO e I2C

- **Scanner I2C.** Elenca i moduli I2C collegati alla porta Grove e ne suggerisce il nome.
- **Monitor pin G1 / G2.** Mostra il livello dei due pin di segnale e quante volte cambia.

### Script (mini-app) — dalla versione 0.2.0

> La puoi provare anche nel [simulatore del sito](https://francesco209177.github.io/polpo-/simulatore/), che ha un
> riquadro per scrivere i programmi e seguirli una riga alla volta; dal PC c'è il modulo Script di Polpo Studio.

Piccoli programmi scritti in **PolpoScript**, un linguaggio in italiano (`se … allora`, `ripeti 3 volte`, `fine`):
giochi, dadi, cronometri. Il manuale del linguaggio è in [POLPOSCRIPT.md](POLPOSCRIPT.md).

- **Script** mostra i file `.polpo` della cartella `/polpo/script` della microSD; **OK** li esegue.
- Al primo avvio trovi quattro esempi: `pallina`, `indovina`, `dado`, `serpente`. Aprili con un editor di testo sul
  computer per vedere come sono fatti e per scriverne di tuoi.
- Il tasto laterale **G0** ferma sempre il programma. A programma finito, un tasto qualsiasi torna all'elenco.
- Se il programma contiene un errore, lo schermo dice quale e a che riga.
- Un programma può disegnare, leggere i tasti, suonare e salvare piccoli file in `/polpo/script/dati`.
  **Non può** trasmettere via radio, infrarossi o NFC, né scrivere come una tastiera USB, né usare Bluetooth e
  Wi-Fi: il linguaggio non ha funzioni per farlo.

### File, Diagnostica, Impostazioni, Info

- **File.** Sfoglia `/polpo`, mostra i file di testo, elimina.
- **Diagnostica.** Usala la prima volta e quando qualcosa non va. Contiene:
  - test della tastiera;
  - test della microSD;
  - scansione I2C;
  - test del LED infrarosso (il LED si vede viola con la fotocamera del telefono);
  - contatore di segnali del ricevitore 433;
  - riepilogo.
- **Impostazioni.** Luminosità, suoni, layout BadUSB, ripetizioni IR e 433, Polpo via Bluetooth, ricrea cartelle SD.

### Polpo via Bluetooth — dalla versione 0.6.0

Polpo Studio (sul PC o sul telefono) può controllare il Polpo anche **senza cavo**, via Bluetooth Low Energy: stessi
comandi e stesse conferme sullo schermo del cavo USB.

- **Spento di serie.** Si accende in *Impostazioni › Polpo via Bluetooth* (`acceso` / `spento`, vale subito e resta
  dopo lo spegnimento). Spento, il Polpo non si fa vedere da nessuno.
- **Abbinare un telefono o un PC** (una volta sola per dispositivo):
  1. *Impostazioni › Abbina un dispositivo* (la voce c'è quando Polpo via Bluetooth è acceso): lo schermo mostra il
     nome del Polpo, per esempio `Polpo-A13E` (le ultime cifre cambiano da un Polpo all'altro), e un conto alla
     rovescia di **60 secondi**.
  2. Da Polpo Studio, sul telefono o sul PC, scegli quel nome tra i dispositivi Bluetooth.
  3. Il Polpo mostra un **codice di 6 cifre**: scrivilo sul telefono o sul PC. Il codice cambia ogni volta.
  4. "Abbinato!": da ora quel dispositivo si collega senza codice.

  Fuori da quei 60 secondi nessuno si può abbinare: un dispositivo sconosciuto che prova a collegarsi viene
  scollegato. Se sbagli il codice puoi riprovare finché il conto alla rovescia non finisce.
- **Collegarsi.** Come con il cavo, il Polpo chiede *"… chiede di controllare il Polpo via Bluetooth. Accetti?"*; la
  schermata diventa **Collegato via Bluetooth** e `` ` `` scollega. Se il telefono si allontana o spegne il
  Bluetooth, il collegamento si chiude da solo e il Polpo smette quello che stava facendo per lui.
- **Un collegamento alla volta.** Mentre Polpo Studio è collegato via Bluetooth, il cavo USB non può aprirne un altro
  (e viceversa): chiudi prima quello aperto.
- **Dimentica gli abbinati** cancella tutti i dispositivi abbinati, compreso il telecomando multimediale: per usarli
  di nuovo vanno riabbinati.
- Con Polpo via Bluetooth acceso il **telecomando multimediale** non si può usare; la scansione Bluetooth e quella
  Wi-Fi funzionano.

---

## 5. Collegamenti della porta Grove

| Filo | Segnale | Usato da |
|---|---|---|
| Nero | GND | tutti |
| Rosso | 5 V | tutti |
| Giallo | G2 | SDA (RFID2), trasmettitore RF433T |
| Bianco | G1 | SCL (RFID2), ricevitore RF433R, ricevitore IR Unit |

- La porta è una sola: i moduli I2C (RFID2) e quelli a 433 MHz si alternano. Il ricevitore IR e l'RF433R usano lo stesso filo.
- Sul **Cardputer Adv** sposta l'interruttore vicino alla porta su **uscita 5 V**, altrimenti i moduli restano spenti.
- Collega e scollega i moduli a dispositivo spento.

---

## 6. Limiti noti (da leggere prima di usarlo)

Il firmware è stato **compilato e testato in automatico sul computer**, ma non è stato provato su un Cardputer reale. La schermata **Diagnostica** serve proprio a verificare tutto la prima volta.

Possibili problemi conosciuti:

- **Portata del trasmettitore 433 MHz.** Il modulo RF433T si aspetta un segnale a 5 V e il Cardputer ne dà 3,3. In genere funziona (lo usa anche l'esempio ufficiale M5Stack), ma la portata può essere ridotta: avvicinati al ricevitore.
- **Segnali IR molto lunghi** (alcuni condizionatori) possono essere troncati in apprendimento.
- I protocolli **Kaseikyo** (Panasonic) e **NEC42** sono implementati dalle specifiche pubbliche e verificati con un codice noto, ma non con un telecomando vero.
- La batteria del v1.1 è piccola: per i moduli usa preferibilmente il cavo USB collegato.
- **Polpo via Bluetooth** è provato nel simulatore con un telefono finto, non ancora con telefoni e PC veri: la
  sicurezza dell'abbinamento, la velocità e il Bluetooth acceso insieme alla scansione Wi-Fi vanno verificati su un
  Cardputer.
- La **Sentinella Wi-Fi** è provata nel simulatore con trame inventate: quante trame la radio dell'ESP32-S3 riesce
  davvero a sentire (anche con Polpo via Bluetooth acceso, che si divide la radio con il Wi-Fi), il salto di canale
  ogni 250 ms e i falsi allarmi in posti molto affollati vanno verificati su un Cardputer.

Se trovi un problema, annota il **Riepilogo** della diagnostica e cosa stavi facendo.

---

## 7. Per chi vuole modificarlo

```
cd polpo
pip install platformio
pio test -e native        # test della logica (IR, DuckyScript, NDEF, .sub...) sul computer
pio run -e cardputer      # compila e crea release/polpo-cardputer-<versione>.bin
pio run -e cardputer -t upload   # carica via USB (Cardputer collegato)
```

Struttura:

| Cartella | Contenuto |
|---|---|
| `lib/polpo_core` | logica pura testabile |
| `src/hal` | driver hardware |
| `src/core` | interfaccia |
| `src/apps` | app |
| `sd_template` | file di esempio della microSD |
| `sim` | il firmware vero eseguito su PC e nel browser, con le prove dell'interfaccia |
| `simulator` | simulatore precedente, riscritto a mano |

**Licenze.**

- Codice Polpo: MIT.
- Librerie usate (rc-switch e altre): ognuna con la sua licenza.
- I formati dei file `.ir` e `.sub` sono implementati dalle specifiche pubbliche; nessun codice del firmware Flipper è stato copiato.
