# Polpo

Un multi-tool tascabile fai-da-te ispirato al Flipper Zero, costruito su **M5Stack Cardputer** con moduli a innesto
(nessuna saldatura), più **Polpo Studio**, il programma per PC che lo comanda.

| Cartella | Cosa contiene |
|---|---|
| [`polpo/`](polpo/README.md) | Firmware per il Cardputer (PlatformIO), file d'esempio per la microSD |
| [`polpo/docs/POLPOSCRIPT.md`](polpo/docs/POLPOSCRIPT.md) | **PolpoScript**, il linguaggio in italiano per le mini-app (firmware, simulatore del sito e Polpo Studio) |
| [`polpo/sim/`](polpo/sim/LEGGIMI.md) | Il **firmware vero** eseguito su PC e, in WebAssembly, nel simulatore del sito; prove automatiche dell'interfaccia |
| [`studio/`](studio/README.md) | **Polpo Studio** per Windows e Linux: radio 433 MHz, NFC, RFID 125 kHz, infrarossi, GPIO, Bluetooth, USB, iButton, cassaforte cifrata, Polpo virtuale |
| [`studio/bridge/`](studio/bridge/LEGGIMI.md) | **Polpo Bridge**: sketch per Arduino Uno/Nano o ESP32 usato da Polpo Studio |
| [`site/`](site/build.py) | Il sito del progetto (GitHub Pages) e **Polpo Onde**, il modem acustico che gira nel browser |
| [`android/`](android/LEGGIMI.md) | L'**app per Android**: **Polpo Studio nel telefono** (Polpo vero via cavo USB OTG o via Bluetooth, o Polpo virtuale; NFC, Bluetooth e infrarossi del telefono; lettori, Polpo Bridge e aggiornamento del firmware via OTG) e tutto il sito, senza Internet |

Polpo e Polpo Studio non contengono funzioni per entrare in sistemi altrui (cancelli, veicoli, allarmi, carte
di altre persone): niente disturbo radio, forza bruta, rolling code, copie di badge o emulazione di carte.
Usali solo con dispositivi tuoi o per cui hai l'autorizzazione.

## Sito

**<https://francesco209177.github.io/polpo-/>** — simulatore nel browser, installazione del firmware con un clic,
download di Polpo Studio, lista dei componenti e manuali.

**[Polpo Onde](https://francesco209177.github.io/polpo-/onde/)** (sperimentale) fa arrivare un messaggio da un dispositivo
all'altro con il suono, usando altoparlante e microfono: 16-FSK, sincronizzazione con due chirp, Reed–Solomon.
La specifica è in [`site/docs/PROTOCOLLO_ONDE.md`](site/docs/PROTOCOLLO_ONDE.md).

```bash
python site/build.py --out site/_site --check      # costruisce e controlla il sito (serve: pip install markdown)
cd site && npm test                                # prove del modem: non servono pacchetti, basta Node 22
npm ci && npx playwright install chromium && npm run test:browser   # prove nel browser
```

## Scaricare

| Cosa | Dove |
|---|---|
| Firmware per il Cardputer | Pagina [Installa](https://francesco209177.github.io/polpo-/installa/) del sito (dal browser, con un cavo USB) |
| Polpo Studio per Windows e Linux | [Ultima versione](https://github.com/Francesco209177/polpo-/releases/latest) |
| App per Android | Pagina [Telefono](https://francesco209177.github.io/polpo-/telefono/) del sito (`Polpo-Android.apk`) |

**Polpo Studio dal codice** (Ubuntu/Debian; su altri sistemi serve Python 3.11 o più recente):

```bash
sudo apt install git python3-venv
git clone https://github.com/Francesco209177/polpo-.git
cd polpo-/studio
python3 -m venv .venv
. .venv/bin/activate
pip install -e ".[dev]"
python -m polpo_studio --virtuale
```

Alla prima apertura scegli la frase di accesso della cassaforte e conserva la chiave di recupero su carta.

## Stato del progetto

Firmware e Polpo Studio sono verificati con test automatici e autodiagnosi dei pacchetti; l'interfaccia del
firmware è provata eseguendo il codice vero fuori dal dispositivo, con le periferiche simulate (`polpo/sim`).
**Non sono ancora stati provati su un Cardputer vero**: se ne hai uno, fai la prova guidata (*Diagnostica › Prova
sul vero*, vedi [`polpo/docs/PROVA_SUL_VERO.md`](polpo/docs/PROVA_SUL_VERO.md)) e manda il rapporto con il modulo di
segnalazione «Prova sul vero». La versione 1.0 uscirà dopo la prima prova sul vero.
Polpo Onde è verificato in un canale acustico **simulato** e nel browser con un file audio al posto del microfono;
nell'aria vera non è ancora stato provato in modo sistematico. L'app per Android (con Polpo Studio nel telefono) è
provata su un telefono **emulato** in CI e nel browser con lo schermo di un telefono, non ancora su un telefono vero.
Il **Polpo via Bluetooth** (dalla 0.6.0) è provato con un telefono e un Bluetooth finti, non ancora con quelli veri.

## Documentazione

- [Manuale del firmware](polpo/docs/MANUALE.md)
- [Manuale di Polpo Studio](studio/docs/MANUALE_STUDIO.md) · [Sicurezza](studio/docs/SICUREZZA.md) ·
  [Hardware esterno](studio/docs/HARDWARE_ESTERNO.md) · [Protocollo Polpo Link](studio/docs/PROTOCOLLO_POLPO_LINK.md) ·
  [Architettura](studio/docs/ARCHITETTURA.md)

## Licenza

MIT — vedi [LICENSE](LICENSE).
