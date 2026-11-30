# Polpo Studio — sicurezza

## Principi

* **Solo dispositivi tuoi o autorizzati.** Il programma non contiene funzioni per entrare in cancelli,
  veicoli, allarmi o sistemi di altre persone: niente disturbo radio, prove a forza bruta, rolling code,
  copie di badge o chiavi, emulazione di carte, attacchi Wi-Fi/Bluetooth, avvio dal PC degli script BadUSB
  (quelli che scrivono come una tastiera).
  Queste funzioni compaiono nei moduli come **Non disponibile**, con il motivo.
* **Mai fingere hardware assente.** Lo stato di ogni funzione dipende da cosa è davvero collegato; il Polpo
  virtuale è sempre segnato **SIMULATO** e i suoi dati non si inviano al Polpo vero (anche un telecomando
  personale diventa SIMULATO se gli si aggiunge un tasto imparato dal Polpo virtuale).
* **Doppia conferma** per ciò che cambia il mondo reale: modalità laboratorio + conferma sul PC, e per
  trasmissioni, scritture di tag e script anche la conferma sullo schermo del Polpo (predefinito No, 20 s).

## Cassaforte cifrata

| Elemento | Come |
|---|---|
| Chiave dati | 256 bit casuali; cifra file e indice con **AES-256-GCM** (libreria `cryptography`) |
| Frase di accesso e chiave di recupero | Ognuna "avvolge" la chiave dati con una chiave ricavata con **scrypt** (N = 2^17, r = 8, p = 1, sale casuale) |
| File e indice | Dati aggiuntivi autenticati con id e versione: un file scambiato o riportato a una versione vecchia non passa la verifica |
| Integrità | *Verifica integrità* decifra tutto e confronta le impronte SHA-256; segnala file mancanti, alterati o estranei |
| PIN | Solo blocco rapido mentre il programma è aperto: senza la chiave dati in memoria non apre nulla. Dopo 5 errori la chiave viene tolta dalla memoria |
| Blocco automatico | Dopo un tempo di inattività (predefinito 10 minuti) |
| "Ricorda su questo computer" | Facoltativo: chiave dati nel portachiavi del sistema. Comodo ma meno sicuro: chi usa il tuo account del computer può aprire la cassaforte |

Limiti: Python non garantisce di cancellare ogni copia della chiave dalla memoria; i file **esportati** e i
**report** non sono cifrati (il programma lo ricorda ogni volta).

## Registro attività

Ogni voce è cifrata e porta l'HMAC-SHA256 della voce precedente (catena). Un file di "testa" cifrato ricorda
l'ultima voce: *Verifica integrità* scopre voci cambiate, tolte, riordinate o tagliate in fondo.

## Copie di sicurezza `.polpobak`

Tutto il contenuto della cassaforte in un file cifrato (AES-256-GCM) con una **password a parte**
(scrypt), così si ripristina anche su un altro computer. Il ripristino controlla le impronte e salta i
file già presenti.

## Nel telefono (app per Android)

Polpo Studio nell'app per Android usa **la stessa cassaforte**, con gli stessi formati: le chiavi vengono da
WebCrypto (AES-256-GCM, HKDF, HMAC-SHA256, SHA-256) e da scrypt della libreria
[@noble/hashes](https://www.npmjs.com/package/@noble/hashes) 2.4.0 (copiata nell'app con l'impronta di ogni file).
I dati stanno nella memoria dell'app (IndexedDB), che Android esclude dai backup sul cloud. Le prove automatiche
aprono nel telefono cassaforti, registri e backup creati dal programma per PC e viceversa, e controllano che le
manomissioni siano segnalate allo stesso modo. «Ricorda su questo computer» non c'è ancora nel telefono: serve
sempre la frase (o il PIN per il blocco rapido). Anche nel telefono i file esportati e i report non sono cifrati.

## Funzioni escluse per scelta

Compaiono nei moduli come **Non disponibile**, con il motivo: disturbo radio (jamming) e prove a forza bruta, rolling
code, recupero di chiavi MIFARE Classic e copie di badge, emulazione di carte e chiavi iButton, scrittura di T5577,
annunci Bluetooth falsi, avvio dal PC degli script BadUSB, trasmissioni dagli script PolpoScript, **attacchi Wi-Fi**:
deauth (disconnessioni forzate), reti finte, evil twin, cattura di handshake o PMKID, e negli strumenti di rete
**prove di password, ricerca di vulnerabilità, scansione di reti altrui o di internet**.

## Sentinella Wi-Fi

La Sentinella Wi-Fi (dalla 0.7.0) è **difensiva e passiva**: il Polpo ascolta in modalità promiscua con il filtro
*solo trame di gestione*, quindi le trame di dati (i contenuti) non arrivano nemmeno al firmware, e il firmware non ha
una funzione per trasmettere trame Wi-Fi fatte a mano (lo controlla la CI; Polpo Link non ha un comando per farlo).
Dalle trame si leggono solo tipo, BSSID della rete (l'indirizzo pubblico del router), nome della rete e protezione:
gli indirizzi dei dispositivi delle persone non si leggono né si conservano, le richieste di probe sono ignorate,
niente EAPOL, handshake o PMKID. Polpo Studio non salva le reti viste; il rapporto degli allarmi contiene solo i BSSID
dei router e si salva solo se lo chiedi. Con il Polpo virtuale l'«aria» e gli attacchi sono inventati e segnati
SIMULATO.

## Rete e strumenti di rete

Dalla 0.8.0 il Polpo si collega alle reti Wi-Fi salvate e offre alcuni strumenti di rete. Le regole sono nel firmware,
non solo in Polpo Studio:

- **Password delle reti.** Vanno dal PC (o dal telefono) al Polpo **una volta sola**, con `net.save`, e solo dopo la
  conferma sullo schermo del Polpo («Salvare la rete …?»). **Non tornano mai indietro**: `net.saved` e `net.info`
  danno solo nomi, «tua sì/no» e indirizzi. Polpo Studio controlla la password prima di inviarla, svuota il campo
  appena la richiesta parte e **non la conserva**: né nelle impostazioni, né nel registro attività, né nei log, né nei
  rapporti, né nella memoria del browser nel telefono. Sul Polpo la password resta nella sua memoria interna (NVS),
  **non cifrata**: chi ha il Polpo in mano può usare le reti salvate e chi legge la sua memoria con strumenti di
  sviluppo può leggerle. Per toglierla: *Dimentica* nel modulo Rete (o sul Polpo).
- **Solo sulla tua rete.** La scoperta dei dispositivi (`net.discover`) e il controllo delle porte (`net.ports`)
  funzionano solo se la rete è salvata come **tua**, solo dentro una rete **privata** (10.x, 172.16–31.x, 192.168.x)
  e solo nei 254 indirizzi del /24 del Polpo; altrimenti il Polpo risponde `denied` e Studio spiega perché. Niente
  indirizzi pubblici. «Tua» lo dichiari tu: usala solo per le reti di cui sei responsabile.
- **Delicati per costruzione.** La scoperta usa richieste ARP e ascolta mDNS e SSDP (solo l'intestazione SERVER,
  nessuna pagina scaricata). Le porte sono un elenco fisso di 20, un dispositivo per volta, un tentativo di
  collegamento TCP per porta (300 ms): nessun dato inviato, nessuna prova di password, nessuna ricerca di
  vulnerabilità. Ping e DNS funzionano verso qualsiasi indirizzo: servono solo a capire se la connessione va.
- **Sentinella e collegamento** non vanno insieme (il Polpo risponde `busy`): la radio fa una cosa alla volta.
- Il **rapporto** della rete contiene nomi, indirizzi e MAC dei dispositivi della tua rete (non password) e si salva
  solo se lo chiedi: nella cassaforte è cifrato, come file di testo no.
- Con il Polpo virtuale la rete, i dispositivi e la password di prova (`polpo-simulato`) sono inventati e segnati
  SIMULATO.

## Modalità laboratorio

Serve per: trasmettere a 433 MHz, scrivere tag NFC, aggiornare il firmware del Polpo, programmare schede ESP32,
pilotare uscite GPIO, usare app di terze parti. Si attiva accettando le regole e confermando con PIN o frase;
si spegne da sola (predefinito 30 minuti), al blocco dello schermo e alla chiusura del programma.

## Programmi PolpoScript

Le mini-app in PolpoScript (modulo Script) non sono script BadUSB: il linguaggio ha solo funzioni per disegnare,
suonare, leggere i tasti, contare il tempo e tenere piccoli file in `/polpo/script/dati`. **Non esistono** funzioni
per trasmettere (radio, infrarossi, NFC), scrivere come una tastiera USB, usare Bluetooth o Wi-Fi: un programma che
trasmette dentro un ciclo servirebbe a provare codici a raffica. Il firmware lo garantisce in tre modi: un test fissa
l'elenco delle funzioni del linguaggio; `polpo/scripts/check_script.py` (in CI) controlla che il codice che esegue gli
script non includa i moduli che trasmettono; Polpo Link accetta da avviare solo file `.polpo` di `/polpo/script`.
L'avvio dal PC chiede sempre conferma sullo schermo del Polpo e il tasto G0 ferma sempre il programma. Ogni programma
ha memoria e tempo di calcolo limitati: non può bloccare il Polpo né riempirne la memoria.

## App di terze parti

Si installano e si aprono solo in modalità laboratorio, sono **Sperimentali** e **non isolate**: il loro codice
gira con gli stessi permessi di Polpo Studio. I permessi del manifest limitano solo ciò che passa dall'interfaccia
`AppApi` (nessun permesso concede trasmissioni o scritture). All'installazione si registra l'impronta SHA-256 di
ogni file: un'app modificata dopo l'installazione non si apre più.

## Aggiornamento del firmware

Usa solo il file incluso nel programma, con impronta SHA-256 fissata nel codice; nessun aggiornamento automatico.
