Firmware per M5Stack Cardputer, **Polpo Studio** per PC e l'**app per Android**.

Sito del progetto, con simulatore e installazione del firmware dal browser: {{sito}}

**Novità della 0.6.0: il Polpo via Bluetooth e la prova sul vero**

- **Polpo via Bluetooth** (*Sperimentale*): Polpo Studio per PC e l'app per Android comandano il Polpo **senza
  cavo**, con gli stessi comandi e le stesse conferme del cavo USB.
  - **Spento di serie**: si accende sul Polpo in *Impostazioni › Polpo via Bluetooth*.
  - **Abbinamento con il codice di 6 cifre** che compare sullo schermo del Polpo, solo nel minuto dopo *Abbina un
    dispositivo*; chi non è abbinato viene scollegato. *Dimentica gli abbinati* cancella tutto.
  - Collegamento cifrato e autenticato (LE Secure Connections); ogni collegamento si accetta sullo schermo del Polpo;
    un collegamento alla volta, o cavo o Bluetooth.
  - Sul PC l'abbinamento si fa dalle impostazioni Bluetooth del sistema (Windows o Linux), poi si collega da Polpo
    Studio; nel telefono lo chiede Android.
- **Prova sul vero**: sul Polpo *Diagnostica › Prova sul vero*, undici passi guidati (schermo, tasti, suono,
  batteria, microSD, memoria, Wi-Fi, Bluetooth, infrarossi, porta Grove, un minuto di durata) con un rapporto sulla
  microSD. Polpo Studio lo apre e prepara il testo per una segnalazione su GitHub (modulo «Prova sul vero»). La 1.0
  uscirà dopo la prima prova su un Cardputer vero.
- Controlli automatici nuovi: dimensione del firmware sotto il 90% della partizione; nel firmware non può comparire
  la trasmissione di trame Wi-Fi fatte a mano.

**Dalla 0.5.0: il telefono da solo**

- L'app per Android usa l'NFC (lettura, scrittura sui tuoi tag), il Bluetooth (ricerca passiva, letture solo dai
  dispositivi autorizzati) e l'infrarosso del telefono; con il cavo OTG lettori RFID 125 kHz, console seriale,
  Polpo Bridge, iButton e aggiornamento del firmware del Polpo.

**Dalla 0.4.0: Polpo Studio nel telefono**

- Polpo Studio nell'app per Android, con il Polpo vero via cavo USB OTG o il Polpo virtuale, la stessa cassaforte
  cifrata del PC (backup `.polpobak` scambiabili) e la modalità laboratorio.

**Dalla 0.3.0**

- **App per Android** (`Polpo-Android.apk`, Android 8.0 o più recente) con il simulatore, PolpoScript, Polpo Onde e
  tutti i manuali, **senza Internet** (l'app non chiede nemmeno il permesso). Come installarla: pagina «Telefono»
  del sito.

**Dalla 0.2.0**

- **PolpoScript**, un piccolo linguaggio in italiano per le mini-app (`se … allora`, `ripeti 3 volte`, `fine`):
  app «Script» sul Polpo con quattro esempi (pallina, indovina, dado, serpente), modulo «Script» in Polpo Studio
  (editor, controllo degli errori, esecuzione una riga alla volta con le variabili) e riquadro nel simulatore del sito.
  Uno script disegna, suona e legge i tasti: non può trasmettere niente.
- Il **simulatore del sito** esegue il firmware vero, compilato per il browser.
- Polpo Link: comandi `script.*` (l'avvio dal PC chiede conferma sullo schermo del Polpo).

| File | Cos'è |
|---|---|
| `PolpoStudio-Windows-setup.exe` | Polpo Studio per Windows 10/11 (installer) |
| `PolpoStudio-windows-x64.zip` | Polpo Studio per Windows, senza installazione |
| `PolpoStudio-linux-x64.tar.gz` | Polpo Studio per Linux (Ubuntu 22.04 o più recente), con `installa.sh` |
| `polpo-cardputer-<versione>.bin` | Firmware completo per il Cardputer (indirizzo `0x0`) |
| `polpo-cardputer-<versione>-app.bin` | Solo l'applicazione, per gli aggiornamenti (indirizzo `0x10000`) |
| `Polpo-Android.apk` | L'app per Android: Polpo Studio nel telefono (Polpo via cavo o Bluetooth; NFC, Bluetooth e infrarossi del telefono), simulatore, Script, Onde, manuali, senza Internet |
| `sd-polpo.zip` | Cartelle e file d'esempio da copiare sulla microSD |
| `SHA256SUMS.txt` | Impronte SHA-256 di tutti i file |

**Da sapere**

- Verificato con test automatici, simulatore, autodiagnosi dei pacchetti e un telefono Android emulato;
  **non ancora provato su hardware vero** (né Cardputer né telefono, né il cavo OTG, l'NFC, il Bluetooth, il Polpo via
  Bluetooth o l'aggiornamento del firmware dal telefono). Se hai un Cardputer, la prova guidata aiuta molto.
- L'app per Android non arriva dal Play Store: Android chiede di consentire l'installazione e Play Protect può
  avvisare. Il certificato di firma è sempre lo stesso; la sua impronta SHA-256 è sulla pagina «Telefono» del sito.
- L'installer per Windows non è firmato: Windows può mostrare «PC protetto» (Ulteriori informazioni › Esegui comunque).
- macOS: per ora Polpo Studio si avvia dal codice sorgente.
- Usa Polpo solo con dispositivi tuoi o per cui hai l'autorizzazione.
