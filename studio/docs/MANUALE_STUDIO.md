# Polpo Studio — manuale

Polpo Studio è il programma per PC che accompagna il **Polpo** (M5Stack Cardputer con il firmware Polpo).
Comanda il Polpo con il cavo USB o via Bluetooth, usa i lettori esterni economici e conserva tutto in una cassaforte
cifrata.

## 1. Installazione

| Sistema | Come |
|---|---|
| **Windows 10/11** | Scarica `PolpoStudio-<versione>-Windows-setup.exe` dagli artefatti della build e avvialo. In alternativa lo zip: estrai e avvia `PolpoStudio.exe`. |
| **Linux** (Ubuntu 22.04 o più recente) | Estrai `PolpoStudio-linux-x64.tar.gz` e lancia `./installa.sh`: copia il programma in `~/.local` e, se vuoi, installa la regola udev per le porte seriali. |
| **macOS** | Per ora solo da sorgente (vedi sotto): senza firma Apple il sistema bloccherebbe il programma e richiederebbe il permesso Bluetooth a ogni aggiornamento. |

**Da sorgente** (qualsiasi sistema con Python 3.11 o più recente):

```bash
cd studio
python -m venv .venv && . .venv/bin/activate      # Windows: .venv\Scripts\activate
pip install -e ".[dev]"
python -m polpo_studio
```

Opzioni utili: `--virtuale` (parte con il Polpo virtuale), `--lingua en`, `--dati CARTELLA`, `--self-test`
(autodiagnosi senza hardware: deve dire "Tutto a posto.").

## 2. Prima apertura: la cassaforte

Alla prima apertura scegli una **frase di accesso** (almeno 12 caratteri; meglio quattro parole a caso) e
ricevi una **chiave di recupero** di 32 caratteri. **Scrivila su carta**: se dimentichi la frase è l'unico modo
per recuperare i dati. Poi puoi impostare un **PIN** per sbloccare velocemente lo schermo.
Dettagli in [SICUREZZA.md](SICUREZZA.md).

## 3. Gli stati delle funzioni

Ogni funzione di ogni modulo mostra uno stato calcolato dal vivo, sempre scritto a parole:

| Stato | Significato | Cosa fare |
|---|---|---|
| **Disponibile** | L'hardware è collegato e rilevato (o dichiarato da te), oppure non serve hardware | Usala |
| **Richiede hardware esterno** | Manca un componente, oppure non si può rilevare da solo | Guarda "Cosa serve" in fondo alla pagina del modulo |
| **Simulato** | Funziona col Polpo virtuale: dati inventati | Nulla: è una prova. Questi dati non vanno mai al Polpo vero |
| **Sperimentale** | Funziona ma non è stato provato a fondo sull'hardware vero | Usala con attenzione |
| **Non disponibile** | Esclusa per sicurezza o impossibile con questo hardware | — |

Alcuni componenti (unità RF433, IR Unit, lettore RFID USB "tipo tastiera", RDM6300, sonda 1-Wire) **non si possono
rilevare automaticamente**: se li hai collegati, dichiaralo in **Impostazioni › Hardware**.

## 4. Collegare il Polpo

1. Sul Cardputer deve esserci il firmware Polpo (versione con Polpo Link).
2. Collegalo con un cavo USB **dati** e premi **Home › Collega via USB…**, scegli la porta.
3. Sul Polpo compare **"Collegare al PC?"**: premi Sì. Il Polpo mostra "Collegato al PC" e chiude le altre app
   (la porta Grove è condivisa). Premendo Indietro sul Polpo il collegamento si chiude.

Senza hardware puoi usare **Home › Usa il Polpo virtuale**: tutto ciò che produce è segnato **SIMULATO**.

### Via Bluetooth (firmware 0.6.0 o più recente) — *Sperimentale*

Lo stesso collegamento, senza cavo: gli stessi comandi, le stesse conferme sullo schermo del Polpo. Serve un
computer con il Bluetooth Low Energy: l'abbinamento usa le *LE Secure Connections*, quindi un adattatore Bluetooth
4.2 o più recente (su Linux con BlueZ attivo). Il collegamento è cifrato e il Polpo accetta solo i computer
**abbinati**, perciò la prima volta si abbina.

**La prima volta: abbinare il computer al Polpo** (l'abbinamento lo fa il sistema operativo, non Polpo Studio)

1. Sul Polpo apri **Impostazioni › Polpo via Bluetooth** e accendi il Link via Bluetooth (di serie è spento; spento,
   il Polpo non si fa vedere).
2. Sempre lì scegli **Abbina un dispositivo**: per **60 secondi** il Polpo accetta un nuovo abbinamento. Fuori da
   quella finestra scollega subito chi non è abbinato.
3. Sul computer apri le impostazioni Bluetooth e scegli **Polpo-XXXX** (le ultime 4 cifre del suo indirizzo):
   - **Windows 10/11**: *Impostazioni › Bluetooth e dispositivi › Aggiungi dispositivo › Bluetooth*;
   - **Linux**: le impostazioni Bluetooth del desktop (GNOME, KDE…), oppure dal terminale
     `bluetoothctl`, poi `scan on`, `pair XX:XX:XX:XX:XX:XX` (l'indirizzo del Polpo-XXXX) e `scan off`;
   - **macOS** (solo da sorgente): *Impostazioni di Sistema › Bluetooth*.
4. Il Polpo mostra un **codice di 6 cifre**: scrivilo sul computer quando te lo chiede.

**Poi, ogni volta**

1. In Polpo Studio premi **Home › Collega via Bluetooth…** (o *Polpo › Collega via Bluetooth…*): si apre la scheda
   **Bluetooth** della finestra «Collega il Polpo».
2. Premi **Cerca i Polpo vicini** (5 secondi), scegli il tuo Polpo e premi **Collega**. La volta dopo Polpo Studio
   propone già l'ultimo Polpo usato.
3. Sullo schermo del Polpo accetta il collegamento («… via Bluetooth. Accetti?»).

La barra di stato e la Home dicono **Collegato via Bluetooth**. Una sola sessione alla volta: se il Polpo è già
collegato con il cavo USB a un altro programma, il collegamento via Bluetooth riceve «occupato» (e viceversa).
Se il Bluetooth cade (Polpo troppo lontano o spento), la sessione finisce come quando si scollega il cavo.

Limiti:

- **Non ancora provato con un Polpo vero**: solo con test automatici e un Bluetooth finto. Il firmware 0.6.0 e il
  collegamento sono nuovi: segnala i problemi.
- È più lento del cavo (ogni riga va in pezzi da 244 byte, uno alla volta con conferma; con alcune versioni vecchie
  di BlueZ i pezzi sono da 20 byte): trasferire file grandi richiede più tempo.
- L'**aggiornamento del firmware** si fa solo con il cavo USB.
- Mentre il Link via Bluetooth è acceso, il telecomando multimediale Bluetooth del Polpo non si può usare.
- Il modulo **Bluetooth** di Polpo Studio (scansione, servizi GATT dei tuoi dispositivi) è un'altra cosa: usa lo stesso
  adattatore del PC, ma non serve per collegare il Polpo.

## 5. I moduli

| Modulo | Cosa fa | Serve |
|---|---|---|
| **Polpo** | Informazioni, diagnostica (microSD, I2C), file della microSD (sfoglia, scarica, carica, backup .zip), reti Wi-Fi e Bluetooth vicine (non salvate), aggiornamento firmware (Sperimentale), profilo della Home (firmware 0.8.0) | Polpo |
| **Radio 433 MHz** | Ricezione di codici fissi, cattura RAW con grafico e analisi degli impulsi, archivio legato ai **tuoi** dispositivi, editor `.sub`, bande supportate, trasmissione (modalità laboratorio + doppia conferma), report | Polpo + RF433R/RF433T |
| **NFC** | Lettura di NTAG/Ultralight con analisi (UID, blocchi, CC, NDEF), analizzatore NDEF, scrittura su tag tuoi, archivio, report; lettore PC/SC Sperimentale | Polpo + RFID2, oppure lettore PC/SC |
| **RFID 125 kHz** | Lettura con lettore USB "tipo tastiera" (controlla la velocità di scrittura) o RDM6300, formati EM4100 / decimale / Wiegand 26, archivio | Lettore USB o RDM6300 |
| **Infrarossi** | Libreria di codici pubblici, telecomandi personali, import `.ir`, telecomando grafico, apprendimento | Polpo (+ IR Unit per imparare) |
| **GPIO ed elettronica** | Pin Grove e I2C del Polpo, console seriale, schede riconosciute, programmazione ESP32 (esptool), calcolatori, Polpo Bridge | PC, Polpo, schede Arduino/ESP32 |
| **Bluetooth** | Scansione, dispositivi autorizzati, servizi GATT, letture, notifiche | Adattatore Bluetooth del PC |
| **Sentinella Wi-Fi** | Il Polpo ascolta l'aria e avvisa degli attacchi Wi-Fi intorno a te: allarmi dal vivo, reti viste, mappa dei canali, «Le mie reti», rapporto. Solo ascolto | Polpo (firmware 0.7.0 o più recente) |
| **Rete** | Il Polpo si collega alle tue reti Wi-Fi: reti salvate, informazioni, dispositivi e porte comuni della **tua** rete, ping con grafico, DNS, rapporto | Polpo (firmware 0.8.0 o più recente) |
| **USB** | Periferiche, porte seriali (con avviso sui driver mancanti), HID (solo elenco), tester tastiera/mouse, editor DuckyScript | PC |
| **iButton** | Ricerca ROM, famiglia, CRC8, archivio (Sperimentale) | Polpo Bridge + sonda 1-Wire |
| **Archivio file** | Tutti i file della cassaforte: categorie, ricerca, note, import/export, verifica | — |
| **App** | App integrate e app di terze parti (solo in modalità laboratorio) | — |
| **Script** | Mini-app in PolpoScript: editor, controllo degli errori, esecuzione e passo passo con le variabili; con il Polpo virtuale anche lo schermo da comandare con la tastiera del PC | Polpo (vero o virtuale) |

### Script

Il modulo **Script** serve a scrivere mini-app in **PolpoScript**, il linguaggio in italiano del Polpo
(manuale del linguaggio: `polpo/docs/POLPOSCRIPT.md`, anche nella Documentazione del sito).

1. Scrivi il programma nell'editor, oppure aprilo da un file `.polpo` del PC o dalla microSD del Polpo
   (**Aggiorna elenco**, scegli, **Apri**). La bozza resta salvata quando chiudi il programma.
2. **Controlla**: il programma viene copiato nella cartella `/polpo/script` del Polpo, che lo controlla con lo stesso
   linguaggio che userà per eseguirlo. Se c'è un errore la riga si colora e il messaggio la indica.
3. **Esegui**: il Polpo chiede conferma sul suo schermo. Ciò che il programma scrive compare in **Che cosa fa**.
4. **Una riga alla volta**: il programma si ferma su ogni riga, la riga si colora e la tabella mostra le variabili.
   **Riga successiva** avanza, **Riprendi** lo lascia andare, **Ferma** lo chiude (come il tasto G0 sul Polpo).

Con il **Polpo virtuale** a eseguire il programma è il firmware vero, compilato per il PC: nel riquadro
**Schermo del Polpo virtuale** vedi ciò che disegna; clicca sullo schermo e usa frecce, Invio (OK), Esc (indietro),
lettere e numeri. Tutto è segnato SIMULATO.

Uno script disegna, suona, legge i tasti e salva piccoli file nella sua cartella: **non può trasmettere** (radio,
infrarossi, NFC), né scrivere come una tastiera USB, né usare Bluetooth e Wi-Fi. Per questo non serve la modalità
laboratorio.

### Sentinella Wi-Fi

La **Sentinella Wi-Fi** (dal firmware 0.7.0) trasforma il Polpo in un sensore che **ascolta soltanto** e ti avvisa
degli attacchi Wi-Fi intorno a te. Si accende dal modulo (oppure sul Polpo, *Wi-Fi › Sentinella*): su **tutti i
canali** da 1 a 13, uno dopo l'altro, oppure su **un canale solo** (quello della tua rete: così non perde niente).

Che cosa riconosce:

| Allarme | Che cosa vuol dire |
|---|---|
| **Qualcuno sta buttando giù la rete «X»** | Almeno 10 trame di disconnessione forzata (deauthentication o disassociation) per la stessa rete in 2 secondi: chi è collegato continua a perdere la rete. |
| **Rete gemella di «X» con sicurezza più debole** | Una rete con lo stesso nome ma un altro router e meno protezione (per esempio aperta invece di WPA2): una possibile trappola per rubare password. Più router con lo stesso nome e la stessa protezione sono normali e non fanno scattare niente. |
| **Qualcuno imita la tua rete «X»** | Una delle **tue reti** trasmessa da un router (BSSID) che non è tuo. |
| **Centinaia di reti finte** | Almeno 30 reti mai viste comparse in un minuto: qualcuno ne annuncia tante tutte insieme. |

Per ogni rete e tipo arriva al massimo un allarme ogni 30 secondi. Ogni allarme compare nell'elenco (con
**Che cosa fare**), nel registro attività e nelle notifiche. Nella scheda **Reti viste** ci sono le reti sentite
(con la protezione); **Canali** mostra quante reti e trame ci sono su ogni canale e il canale più libero per la tua
rete, tra 1, 6 e 11.

**Le mie reti**: il nome delle tue reti e i BSSID dei tuoi router (fino a 8 reti e 4 BSSID per rete). Si
leggono e si salvano sul Polpo, in `/polpo/wifi/mie_reti.json`; in **Reti viste** il pulsante «È mia» aggiunge una
rete con il suo router. Se aggiungi un ripetitore, aggiungi anche il suo BSSID, altrimenti la Sentinella lo
scambia per un impostore.

**Rapporto**: testo o CSV con gli allarmi, da salvare nella cassaforte (categoria *diagnostica*) o in un file.
Nel CSV i nomi delle reti che iniziano con `=`, `+`, `-` o `@` hanno davanti un apostrofo, perché un foglio di
calcolo non li prenda per formule.

**Che cosa non fa, mai**: non trasmette niente (il firmware non ha nemmeno la funzione per inviare trame Wi-Fi
fatte a mano), non disconnette, non crea reti finte, non cattura handshake o PMKID, non legge i contenuti (le trame
di dati non arrivano nemmeno al firmware). **Privacy**: dalle trame di gestione legge solo il tipo, il BSSID della
rete (l'indirizzo del router, pubblico), il nome della rete e la protezione; gli indirizzi dei **dispositivi delle
persone** non si leggono né si conservano, le richieste di probe sono ignorate, le reti viste non si salvano.

Con il **Polpo virtuale** il riquadro **Prova la Sentinella (aria simulata)** fa succedere un attacco attorno a lui
(disconnessioni forzate, una rete gemella aperta, una tua rete imitata, una valanga di reti finte) per vedere
l'allarme che arriva. Tutto è segnato SIMULATO.

### Rete

Dal firmware 0.8.0 il Polpo si collega alle reti Wi-Fi **come un telefono** e offre alcuni strumenti per capire la
tua rete. Il modulo **Rete** ha cinque schede.

**Reti salvate** (fino a 8, stanno sul Polpo). *Aggiungi una rete*: il nome (SSID, al massimo 32 byte), la password
(da 8 a 63 caratteri, oppure vuota per una rete aperta; *Mostra* la fa vedere mentre la scrivi) e la casella **«È una
rete mia»**. *Salva sul Polpo* fa comparire sullo schermo del Polpo «Salvare la rete …?»: con *Sì* la rete è salvata.
Polpo Studio controlla nome e password prima di inviarli (lunghezza, niente caratteri di controllo) e non li manda se
sono sbagliati. **La password va al Polpo una volta sola e non torna mai indietro**: il campo si svuota appena la
richiesta parte, e Polpo Studio non la scrive da nessuna parte (né nelle impostazioni, né nel registro, né nei
rapporti). Sul Polpo resta nella sua memoria interna, **non cifrata**. Poi *Collega*, *Scollega* e *Dimentica* (che
cancella dal Polpo anche la password).

**Informazioni**: rete, se è tua, router (BSSID), canale, segnale (con una parola: ottimo, buono, discreto, debole),
indirizzo del Polpo, maschera e sottorete, router (gateway), DNS e indirizzo MAC del Polpo. Sotto c'è scritto se si
possono cercare dispositivi e porte, e se no perché.

**Dispositivi** (solo sulla **tua** rete): il Polpo chiede chi c'è agli indirizzi del /24 in cui sta (per esempio da
192.168.1.1 a 192.168.1.254) e ascolta i nomi annunciati (mDNS: stampanti, Chromecast, AirPlay, condivisioni; SSDP:
solo l'intestazione SERVER). La tabella mostra indirizzo, nome, servizi in parole («Stampa (IPP)», «Chromecast»…) e
MAC; il router e le stampanti sono riconosciuti. **Porte comuni**: per un dispositivo alla volta il Polpo prova a
collegarsi a 20 porte fisse (21, 22, 23, 25, 53, 80, 110, 139, 143, 443, 445, 515, 548, 554, 631, 1883, 3389, 8080,
8443, 9100) e guarda solo se rispondono: nessun dato inviato, nessuna prova di password. Ogni porta aperta è spiegata
(«stampa via rete», «condivisione di file»…), con un consiglio per quelle senza cifratura (Telnet, FTP) o da tenere
spente se non servono (desktop remoto).

Le regole le applica **il Polpo**: dispositivi e porte solo se la rete a cui è collegato è salvata come tua, privata
(10.x, 172.16–31.x, 192.168.x) e dentro il suo /24. Altrimenti risponde «rifiutato» e il modulo spiega il motivo
(per esempio «la rete «Bar» non è salvata come tua: … dimenticala e salvala di nuovo con «È una rete mia»»).

**Ping e DNS** (verso qualsiasi indirizzo, per capire se la connessione va): il ping da 1 a 10 volte disegna un
grafico dei tempi (una × per le risposte perse) con minimo, medio, massimo e percentuale di perse, e una riga di
barrette come «▂▃×▁█» che finisce anche nel rapporto; il DNS dà gli indirizzi di un nome.

**Rapporto**: rete (senza password), dispositivi, porte controllate e l'ultimo ping, da salvare nella cassaforte
(categoria *diagnostica*) o in un file di testo.

Sul Polpo ci sono anche l'app *Rete* e il **Cercatore di segnale** (*Wi-Fi › Cercatore di segnale*): suona più in
fretta man mano che ti avvicini al router scelto; si usa con il Polpo in mano. **La Sentinella Wi-Fi e il collegamento
a una rete non vanno insieme**: se la Sentinella è accesa il modulo lo dice subito e chiede di spegnerla.

**Che cosa non fa, mai**: niente prove di password, ricerca di vulnerabilità, scansione di reti altrui o di
internet (nel catalogo è «Non disponibile», esclusa per scelta).

Con il **Polpo virtuale** c'è una piccola rete simulata: «Rete simulata - casa» (password `polpo-simulato`; salvala
come tua per trovare router, stampante, TV e NAS), «Rete simulata - bar» (aperta e non tua: la ricerca dei
dispositivi viene rifiutata), e per il ping `esempio.it` o `polpo.example` (una risposta su dieci si perde). Tutto è
segnato SIMULATO.

### Profilo della Home del Polpo

Nel modulo **Polpo**, scheda **Home del Polpo** (firmware 0.8.0): la Home del Polpo può mostrare **Tutto** (tutte le
app), **Radio** (Infrarossi, Radio 433 MHz, NFC, GPIO e I2C, Script), **Rete** (Wi-Fi, Bluetooth, Rete, BadUSB) o
**Casa** (Infrarossi, Radio 433 MHz, Rete, Script). File, Diagnostica, Impostazioni e Info ci sono sempre. *Leggi il
profilo in uso* lo mostra, *Usa questo profilo* lo cambia. Sul Polpo si sceglie anche in *Impostazioni ›
Profilo*; lì ci sono anche **Fn + Tab** (torna all'app di prima) e **Fn + `** (menu di accensione).

## 6. Modalità laboratorio

Trasmettere a 433 MHz, scrivere tag NFC, programmare schede, pilotare uscite GPIO e usare app di terze parti
richiede la **modalità laboratorio** (Sicurezza › Modalità laboratorio): si accettano le regole d'uso, si conferma
con PIN o frase, e si spegne da sola dopo il tempo scelto, quando blocchi lo schermo e alla chiusura del programma.

## 7. Personalizzazione

In **Impostazioni**: lingua (italiano/inglese), tema scuro/chiaro/alto contrasto, colore principale, dimensione
del testo, stile delle icone, densità, barra laterale compatta, ordine e visibilità dei moduli, scorciatoie da
tastiera, schede della Home, notifiche, hardware dichiarato. In ogni modulo la stella ☆ lo aggiunge ai preferiti.

## 8. Problemi frequenti

| Problema | Soluzione |
|---|---|
| Nessuna porta seriale | Cavo solo di ricarica: usane uno dati. Su Linux installa la regola udev o entra nel gruppo `dialout`. |
| "La porta è già usata" | Chiudi il monitor seriale di Arduino IDE/PlatformIO o un altro Polpo Studio. |
| "Nessuna risposta: su questa porta non c'è un Polpo" | Porta sbagliata, oppure firmware senza Polpo Link: aggiornalo dalla pagina web del flasher. |
| "Rifiutato sullo schermo del Polpo" | Hai premuto No sul Polpo, o sono passati 20 secondi. |
| Bluetooth "Richiede hardware esterno" | Adattatore assente o spento; su Linux serve BlueZ attivo. |
| Polpo via Bluetooth: «non è abbinato» o il collegamento si chiude subito | Il computer non è abbinato (o il legame è stato cancellato con *Dimentica gli abbinati*): sul Polpo *Impostazioni › Polpo via Bluetooth › Abbina un dispositivo*, poi abbinalo dalle impostazioni Bluetooth del computer con il codice di 6 cifre. Se il computer lo ricorda ancora, prima rimuovilo («Rimuovi dispositivo» / `bluetoothctl remove`). |
| Polpo via Bluetooth: «Polpo non trovato» o la ricerca non lo trova | Link via Bluetooth spento sul Polpo, Polpo lontano, oppure già collegato a un telefono o a un altro computer. Se il sistema lo tiene collegato dopo l'abbinamento, scollegalo (senza dimenticarlo) dalle impostazioni Bluetooth e cerca di nuovo. |
| Polpo via Bluetooth: «il Bluetooth del computer è spento» | Accendilo nelle impostazioni del sistema; su Linux controlla `systemctl status bluetooth` e `rfkill`. |
| Funzione "Non verificabile" | Dichiara il componente in Impostazioni › Hardware. |
| Script: "comando sconosciuto" con il Polpo vero | Il firmware è più vecchio della 0.2.0: aggiornalo. |
| Sentinella Wi-Fi: "comando sconosciuto" | Il firmware è più vecchio della 0.7.0: aggiornalo. |
| Sentinella Wi-Fi: "Qualcuno imita la tua rete" per un router tuo | È un ripetitore o un secondo router non ancora in «Le mie reti»: aggiungi il suo BSSID e salva. |
| Sentinella Wi-Fi: le mie reti non si salvano | Manca la cartella `/polpo/wifi` sulla microSD: la crea il firmware 0.7.0 all'avvio. |
| Rete: «Questo Polpo non ha gli strumenti di rete» | Il firmware è più vecchio della 0.8.0: aggiornalo. |
| Rete: «Il Polpo non lo fa: la rete … non è salvata come tua» | Dispositivi e porte si cercano solo sulla tua rete: se è tua, dimenticala e salvala di nuovo con «È una rete mia». |
| Rete: «Collegamento non riuscito: password sbagliata» | Dimentica la rete e salvala di nuovo con la password giusta (Polpo Studio non la conosce: non può mostrartela). |
| Rete: «Il Polpo è occupato … spegni la Sentinella» | La Sentinella Wi-Fi è accesa: spegnila (modulo Sentinella Wi-Fi o sul Polpo) e riprova. |
| Script: "il Polpo virtuale non può eseguire gli script" | Manca il firmware simulato (`polpo-sim.wasm`): succede solo avviando Polpo Studio dal codice sorgente senza averlo costruito. |

## 9. Polpo Studio nel telefono (app per Android)

Dalla versione 0.4 l'**app Polpo per Android** contiene una versione di Polpo Studio pensata per il telefono (voce
«Polpo Studio» del menu dell'app). È la stessa logica del programma per PC, riscritta in JavaScript e controllata
con migliaia di casi di prova generati dal codice Python: i file `.ir` e `.sub`, le analisi e i controlli prima di
trasmettere danno gli stessi risultati.

- **Collegamento**: il Polpo vero con un cavo **USB OTG** (Android chiede il permesso la prima volta; poi accetta il
  collegamento sullo schermo del Polpo, come con il PC), oppure il **Polpo virtuale**: il firmware vero eseguito nel
  telefono, con il suo schermo e i suoi tasti per le conferme e un piccolo mondo simulato (modulo Grove, telecomandi,
  tag). Tutto ciò che viene dal Polpo virtuale è segnato **Simulato** e non si invia mai al Polpo vero.
- **Moduli**: Polpo (informazioni, diagnostica, profilo della Home, microSD, reti Wi-Fi e Bluetooth vicine), Script, Infrarossi
  (libreria, telecomandi personali, apprendimento), Radio 433 (ricezione, RAW e analisi, archivio con i tuoi
  dispositivi, editor, report, trasmissione), NFC (lettura e analisi, analizzatore NDEF, archivio, scrittura su tag
  tuoi), Bluetooth, Sentinella Wi-Fi (dalla 0.7: allarmi, reti viste, canali, le mie reti, rapporto), Rete (dalla
  0.8: reti salvate, informazioni, dispositivi e porte della tua rete, ping con grafico, DNS, rapporto; la password
  si scrive in un campo nascosto e non resta nel telefono), RFID 125 kHz, iButton, USB (dispositivi collegati, tester di tastiera e mouse, editor
  DuckyScript), GPIO (pin e bus I2C della porta Grove, console seriale, schede collegate, Polpo Bridge, calcolatori),
  App (strumenti integrati), Archivio, Sicurezza, Registro, Impostazioni e l'elenco di tutte le funzioni con il loro
  stato nel telefono.
- **Il telefono da solo** (dalla versione 0.5), senza Cardputer:
  - **NFC del telefono**: legge i tag (con la stessa analisi del Polpo) e scrive un link o un testo NDEF su tag tuoi,
    già formattati e non bloccati, con modalità laboratorio e conferma; poi rilegge per verificare. Niente emulazione
    di carte e niente formattazione o blocco dei tag.
  - **Bluetooth del telefono**: ricerca passiva dei dispositivi vicini; collegamento, servizi, letture e notifiche
    solo con i dispositivi che hai autorizzato (registro nella cassaforte, compatibile con il PC). Niente scritture,
    abbinamenti o annunci.
  - **Infrarossi del telefono**: se il telefono ha l'emettitore, «Invia con il telefono» nel modulo Infrarossi.
  - **Cavo OTG** (hardware esterno): lettori RFID 125 kHz «a tastiera» e RDM6300, console seriale (mai 1200 baud),
    schede collegate, **Polpo Bridge** con pin, ADC, I2C e chiavi **iButton** (solo il codice ROM). Le uscite del
    Bridge chiedono la modalità laboratorio.
  - **Aggiornamento del firmware** (*Sperimentale*, modulo Polpo): scrive con il cavo il firmware incluso nell'app,
    solo l'applicazione a 0x10000 e solo se l'impronta SHA-256 è quella fissata; modalità laboratorio e conferma.
    Usa esptool-js 0.7.1 (Apache-2.0), copiato nell'app con la sua impronta.
  - **DuckyScript**: l'editor controlla lo script e lo copia sul Polpo con la conferma sul suo schermo; dal telefono
    non parte mai.
- **Sicurezza**: la stessa cassaforte cifrata del PC (frase di accesso, chiave di recupero, PIN e blocco
  automatico, registro attività con catena HMAC). I backup **`.polpobak` si scambiano tra telefono e PC** in entrambe
  le direzioni. Trasmettere e scrivere richiedono la **modalità laboratorio**, con le stesse regole.
- **Non nel telefono**: le app di terze parti (sono programmi Python), i lettori NFC PC/SC (c'è l'NFC del telefono),
  la programmazione di altre schede ESP32 e la sincronizzazione con la microSD. Nell'elenco delle funzioni sono
  segnate «Non disponibile», con il motivo.
- **Polpo via Bluetooth** (dalla 0.6, *Sperimentale*): nella barra di collegamento «Il Polpo vero, via Bluetooth».
  La prima volta Android chiede il codice di 6 cifre mostrato sul Polpo (*Impostazioni › Polpo via Bluetooth ›
  Abbina un dispositivo*); poi si accetta il collegamento sullo schermo del Polpo, come con il cavo.

Il codice è in `site/assets/js/studio/` e `site/app/studio.html`; l'app in `android/` (vedi `android/LEGGIMI.md`).

## 10. Limiti onesti

Polpo Studio è stato provato con test automatici, il Polpo virtuale e porte seriali simulate (pty), non con un
Polpo, adattatori Bluetooth, lettori NFC/125 kHz o schede Arduino veri. Il **Polpo via Bluetooth** è provato con un
client Bluetooth finto (pezzi da MTU − 3, notifiche spezzate, cadute del collegamento), non con un Polpo e un
adattatore veri: l'abbinamento con il codice di 6 cifre, in particolare, dipende dal sistema operativo. La versione nel telefono è provata nel
browser con lo schermo di un telefono e su un telefono Android emulato, non su un telefono vero con il cavo OTG, l'NFC, il Bluetooth o l'infrarosso veri. Le parti segnate **Sperimentali**
(aggiornamento firmware, Polpo via Bluetooth, lettore PC/SC, Polpo Bridge, iButton, app di terze parti) vanno
provate con attenzione.
