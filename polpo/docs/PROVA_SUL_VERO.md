# Prova sul vero

Il firmware del Polpo è provato con migliaia di prove automatiche e con un simulatore che esegue il codice vero, ma
**nessuno l'ha ancora provato su un Cardputer vero**. Questa pagina spiega come farlo in pochi minuti e come mandare
il risultato al progetto. La versione 1.0 uscirà solo dopo almeno una prova così.

## Cosa serve

- un M5Stack **Cardputer** (primo modello o v1.1) oppure un **Cardputer-Adv**;
- una microSD formattata in FAT32 (serve per salvare il rapporto);
- il firmware del Polpo installato (pagina «Installa» del sito, da Chrome o Edge su un computer);
- un telefono con la fotocamera, per vedere il LED infrarosso.

## La prova guidata sul Polpo

Sul Polpo: *Menu › Diagnostica › Prova sul vero*. Sono undici passi, circa tre minuti:

| Passo | Cosa fai | Chi decide |
|---|---|---|
| Schermo | guardi otto strisce di colori e il bordo bianco | tu |
| Tastiera | premi tutti i tasti, poi il tasto laterale G0 | tu |
| Suono | ascolti tre note (`r` le ripete) | tu |
| Batteria | niente | il Polpo |
| microSD | niente: scrive, rilegge e cancella 32 KB | il Polpo |
| Memoria | niente | il Polpo |
| Wi-Fi | niente: cerca le reti, solo ascolto | il Polpo |
| Bluetooth | niente: cerca i dispositivi, solo ascolto | il Polpo |
| Infrarossi | guardi il LED in cima con la fotocamera del telefono (`r` ripete) | tu |
| Porta Grove | niente: cerca i moduli I2C (va bene anche nessuno) | il Polpo |
| Prova di durata | non tocchi niente per un minuto | il Polpo |

Tasti: **Invio** = va, **Canc** = non va, **Tab** = salta, **`** = interrompi (il rapporto parziale viene
salvato). Nei passi automatici Invio va avanti e Canc segna comunque «non va» se hai visto qualcosa di strano.

Alla fine il Polpo salva il rapporto in `/polpo/logs/prova-NNNN.json` (NNNN è il numero di avvio: il Polpo non ha
l'orologio).

## Mandare il rapporto

1. Apri il rapporto con **Polpo Studio** (PC o app per Android): modulo *Polpo › Prova sul vero*, «Leggi l'ultimo
   dal Polpo» (con il Polpo collegato) oppure «Apri un file…» (copiato dalla microSD).
2. Premi «Copia il testo».
3. Su GitHub apri una nuova segnalazione con il modulo **«Prova sul vero»** e incolla il testo.

Il rapporto contiene solo il modello della scheda, la versione del firmware e i risultati dei passi: nessun nome di
rete, nessun indirizzo, niente di personale.

## Altre prove utili (a mano)

Se hai tempo, prova anche queste e scrivi nella segnalazione com'è andata:

- **Polpo Studio via cavo USB**: collega il Polpo al computer, accetta sul suo schermo, leggi le informazioni.
- **Polpo via Bluetooth** (dalla 0.6.0): *Impostazioni › Polpo via Bluetooth*, abbina il telefono con il codice
  mostrato sul Polpo, collega l'app.
- **Telecomando infrarossi**: il tuo televisore con un tasto della libreria.
- **Radio 433 MHz** (con i moduli RF433 sulla porta Grove): ricevi un tuo telecomando.
- **NFC** (con il modulo RFID2): leggi un tuo tag.
- **Tastiera USB**: lo script d'esempio su un tuo computer, con un editor di testo aperto.
- **PolpoScript**: uno degli esempi in *Script*.

## Cosa non fa

La prova guidata non trasmette niente a 433 MHz, non scrive tag NFC e non fa da tastiera USB: quelle funzioni le
provi tu, a mano, solo con dispositivi tuoi.
