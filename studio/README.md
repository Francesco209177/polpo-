# Polpo Studio

Il programma per PC del **Polpo** (M5Stack Cardputer con il firmware Polpo). Comanda il Polpo con il cavo USB
o via Bluetooth (firmware 0.6.0 o più recente, computer abbinato al Polpo; *Sperimentale*) e i lettori esterni
economici: radio 433 MHz, NFC, RFID 125 kHz, infrarossi, GPIO, Bluetooth, USB, iButton. Con il firmware 0.7.0 il
Polpo fa anche da **Sentinella Wi-Fi**: ascolta soltanto e avvisa degli attacchi Wi-Fi intorno a te. Con il firmware
0.8.0 si collega alle tue reti Wi-Fi (modulo **Rete**: informazioni, dispositivi e porte comuni della tua rete, ping,
DNS; le password vanno al Polpo una volta sola e Polpo Studio non le conserva) e la sua Home ha i profili.

Ogni funzione mostra, calcolato dal vivo, se è:

| Stato | Significato |
|---|---|
| **Disponibile** | l'hardware necessario è collegato e rilevato (o dichiarato da te), oppure non serve hardware |
| **Richiede hardware esterno** | manca un componente, oppure non si può rilevare da solo |
| **Simulato** | funziona con il Polpo virtuale: i dati sono inventati e non vanno mai al Polpo vero |
| **Sperimentale** | funziona, ma non è stato provato a fondo sull'hardware vero |
| **Non disponibile** | escluso per scelta di sicurezza o impossibile con questo hardware |

Polpo Studio non contiene funzioni per entrare in sistemi altrui (cancelli, veicoli, allarmi, carte di
altre persone): niente disturbo radio, forza bruta, rolling code, copie di badge, emulazione di carte, attacchi
Wi-Fi (deauth, reti finte, evil twin, cattura di handshake/PMKID), prove di password, ricerca di vulnerabilità o
scansione di reti altrui e di internet.

## Sicurezza

* **Cassaforte cifrata** (AES-256-GCM): letture, file, backup e registro attività. La chiave dati è
  protetta dalla **frase di accesso** e dalla **chiave di recupero** (scrypt); senza una delle due
  nessuno può aprirla, nemmeno chi ha scritto il programma.
* **PIN** per sbloccare velocemente lo schermo dopo una pausa (5 errori = serve la frase) e
  **blocco automatico** dopo un tempo di inattività.
* **Registro attività** cifrato e protetto da una catena HMAC: righe cambiate, tolte o tagliate
  vengono scoperte da *Verifica integrità*.
* **Modalità laboratorio**: trasmissioni, scritture di tag, programmazione di schede e app di terze
  parti restano bloccate finché non la attivi (regole da accettare, PIN o frase, spegnimento
  automatico).
* **Backup `.polpobak`** cifrati con una password a parte, ripristinabili su un altro computer.
* "Ricorda su questo computer" usa il portachiavi del sistema: comodo, ma chi usa il tuo account
  del computer può aprire la cassaforte.

## Pacchetti

Installer e zip per **Windows**, archivio per **Linux** (con `installa.sh`, regola udev e voce di menu) si scaricano
dalla [pagina delle versioni](https://github.com/Francesco209177/polpo-/releases/latest). Li produce la build di
GitHub Actions (`.github/workflows/polpo.yml`), che su entrambi i sistemi esegue `PolpoStudio --self-test`;
la Release si crea avviando a mano il workflow con il numero di versione. **macOS**: per ora da sorgente.

Build locale: `pip install pyinstaller==6.22.0`, copia `polpo/release/polpo-cardputer-<ver>-app.bin` in
`polpo_studio/resources/firmware/`, costruisci il firmware simulato per gli script del Polpo virtuale
(`polpo/sim/scripts/compila_web.sh /tmp/web`, poi copia `/tmp/web/polpo-sim.wasm` in `polpo_studio/resources/` e
`/tmp/web/licenze` in `polpo_studio/resources/polpo-sim-licenze`), poi `pyinstaller packaging/polpo_studio.spec`
(cartella `dist/PolpoStudio`). Senza il firmware simulato tutto funziona, tranne gli script nel Polpo virtuale.

## Documentazione

[Manuale](docs/MANUALE_STUDIO.md) · [Sicurezza](docs/SICUREZZA.md) · [Hardware esterno](docs/HARDWARE_ESTERNO.md) ·
[Protocollo Polpo Link](docs/PROTOCOLLO_POLPO_LINK.md) · [Architettura](docs/ARCHITETTURA.md) ·
[Polpo Bridge](bridge/LEGGIMI.md)

## Avvio da sorgente

```bash
cd studio
python -m venv .venv && . .venv/bin/activate      # Windows: .venv\Scripts\activate
pip install -e ".[dev]"
python -m polpo_studio                # oppure: polpo-studio
python -m polpo_studio --virtuale     # parte subito con il Polpo virtuale (SIMULATO)
```

Opzioni: `--virtuale`, `--dati CARTELLA` (dove salvare impostazioni e cassaforte), `--lingua it|en`,
`--self-test` (autodiagnosi senza hardware), `--version`.

## Test

```bash
cd studio
QT_QPA_PLATFORM=offscreen python -m pytest
```

I test confrontano il protocollo Python con quello del firmware (`polpo/test/golden/link_pure.jsonl`
e la tabella dei comandi in `link_proto.cpp`), provano il client contro il Polpo virtuale anche
attraverso una vera porta seriale finta (pty) e un client Bluetooth finto (Polpo Link via Bluetooth), e aprono
l'interfaccia in modalità offscreen.

## Struttura

```
polpo_studio/
  app/        finestra, dashboard, pagine dei moduli, impostazioni, temi, icone, mascotte
  core/       modello delle capacità, catalogo moduli e hardware, impostazioni, lingue, registro, eventi
  devices/    trasporti (seriale, Bluetooth, Polpo virtuale), client Polpo Link, gestore del collegamento
  protocols/  Polpo Link (copia del firmware), NDEF
  security/   cassaforte, registro con catena HMAC, modalità laboratorio, backup .polpobak
  resources/  file della microSD del Polpo virtuale (uguali al modello in polpo/sd_template)
```
