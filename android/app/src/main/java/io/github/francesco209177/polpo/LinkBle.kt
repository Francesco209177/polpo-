package io.github.francesco209177.polpo

import android.annotation.SuppressLint
import android.bluetooth.BluetoothAdapter
import android.bluetooth.BluetoothDevice
import android.bluetooth.BluetoothGatt
import android.bluetooth.BluetoothGattCallback
import android.bluetooth.BluetoothGattCharacteristic
import android.bluetooth.BluetoothGattDescriptor
import android.bluetooth.BluetoothManager
import android.bluetooth.BluetoothProfile
import android.bluetooth.BluetoothStatusCodes
import android.bluetooth.le.ScanCallback
import android.bluetooth.le.ScanFilter
import android.bluetooth.le.ScanResult
import android.bluetooth.le.ScanSettings
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.content.pm.PackageManager
import android.location.LocationManager
import android.os.Build
import android.os.Handler
import android.os.Looper
import android.os.ParcelUuid
import android.os.SystemClock
import android.util.Base64
import androidx.core.content.ContextCompat
import androidx.core.content.IntentCompat
import androidx.core.location.LocationManagerCompat
import org.json.JSONObject
import io.github.francesco209177.polpo.LinkBleDati.Fase

/**
 * Polpo Link via Bluetooth (studio/docs/PROTOCOLLO_POLPO_LINK.md): le stesse righe JSON del cavo USB, sul servizio
 * GATT del Polpo. È l'unica parte dell'app che scrive sul Bluetooth, e scrive solo sulla caratteristica RX di quel
 * servizio ([LinkBleDati.controllaScrittura]); è anche l'unica che avvia un abbinamento, solo con il Polpo, con la
 * finestra di Android in cui si scrive il codice mostrato sullo schermo del Polpo.
 *
 * Eventi per la pagina con [manda]: «linkble.trovati», «linkble.errore» (ricerca); «link.aperto», «link.errore»
 * (apertura), «link.dati», «link.chiuso». Tutto lo stato vive nel thread principale, tranne la coda delle righe da
 * mandare, che la pagina riempie dal suo thread ([scrivi] risponde subito).
 */
@SuppressLint("MissingPermission") // ogni uso del Bluetooth passa prima da [PermessiBle.con]
class LinkBle(
    private val contesto: Context,
    private val permessi: PermessiBle,
    private val limite: BleDati.LimiteScansioni, // condiviso con BleTelefono: per Android le ricerche sono dell'app
    private val manda: (JSONObject) -> Unit,
) {
    private val adattatore: BluetoothAdapter? =
        if (contesto.packageManager.hasSystemFeature(PackageManager.FEATURE_BLUETOOTH_LE)) {
            (contesto.getSystemService(Context.BLUETOOTH_SERVICE) as BluetoothManager?)?.adapter
        } else {
            null
        }
    private val principale = Handler(Looper.getMainLooper())
    private var inPrimoPiano = false
    private var registrato = false

    // ---- ricerca ----
    private var scansione: ScanCallback? = null
    private val trovati = LinkedHashMap<String, LinkBleDati.Trovato>()
    private val nomi = HashMap<String, String>() // l'ultimo nome annunciato per ogni indirizzo, per «link.aperto»
    private val fineScansione = Runnable { finisciScansione() }

    // ---- collegamento ----
    private var gatt: BluetoothGatt? = null
    private var indirizzo = ""
    private var fase: Fase? = null // null: nessuna apertura in corso
    private var riprovato = false
    private var scopertaChiesta = false
    private var aperto = false // «link.aperto» mandato
    @Volatile private var scrivibile = false // letto dal thread della pagina in [scrivi]
    private var mtu = LinkBleDati.MTU_MIN
    private var rx: BluetoothGattCharacteristic? = null
    private var tx: BluetoothGattCharacteristic? = null
    private val coda = LinkBleDati.CodaScrittura()
    private var inVolo: ByteArray? = null // il pezzo scritto, in attesa della risposta del Polpo
    private var tentativi = 0

    private val scadutoPasso = Runnable {
        when (fase) {
            null -> {}
            Fase.COLLEGAMENTO -> fallisci(LinkBleDati.NON_RISPONDE)
            Fase.ABBINAMENTO -> fallisci(LinkBleDati.ABBINAMENTO_SCADUTO)
            else -> fallisci("Il Polpo non risponde: riprova.")
        }
    }
    private val scadutaMtu = Runnable { gatt?.let { if (fase == Fase.PREPARAZIONE && !scopertaChiesta) scopri(it) } }
    private val dopoAbbinamento = Runnable { if (fase == Fase.NOTIFICHE) attivaNotifiche() }
    private val ricollega = Runnable { if (fase == Fase.COLLEGAMENTO && gatt == null) connetti() }
    private val scadutaScrittura = Runnable { caduto() }
    private val riprova = Runnable { invia() }

    private val ricevitore = object : BroadcastReceiver() {
        override fun onReceive(c: Context, intent: Intent) {
            when (intent.action) {
                BluetoothAdapter.ACTION_STATE_CHANGED -> {
                    val s = intent.getIntExtra(BluetoothAdapter.EXTRA_STATE, BluetoothAdapter.STATE_OFF)
                    if (s == BluetoothAdapter.STATE_TURNING_OFF || s == BluetoothAdapter.STATE_OFF) spento()
                }
                BluetoothDevice.ACTION_BOND_STATE_CHANGED -> {
                    val d = IntentCompat.getParcelableExtra(intent, BluetoothDevice.EXTRA_DEVICE, BluetoothDevice::class.java) ?: return
                    if (!d.address.equals(indirizzo, ignoreCase = true)) return
                    abbinamento(
                        intent.getIntExtra(BluetoothDevice.EXTRA_BOND_STATE, BluetoothDevice.BOND_NONE),
                        intent.getIntExtra(BluetoothDevice.EXTRA_PREVIOUS_BOND_STATE, BluetoothDevice.BOND_NONE),
                    )
                }
            }
        }
    }

    fun avvia() {
        if (adattatore == null) return
        // annunci protetti, che solo il sistema può mandare (vedi NfcTelefono.avvia); arrivano nel thread principale
        val filtro = IntentFilter(BluetoothAdapter.ACTION_STATE_CHANGED).apply { addAction(BluetoothDevice.ACTION_BOND_STATE_CHANGED) }
        ContextCompat.registerReceiver(contesto, ricevitore, filtro, ContextCompat.RECEIVER_EXPORTED)
        registrato = true
    }

    /** L'app si chiude: niente eventi, la pagina non c'è più. */
    fun ferma() {
        fermaScansione()
        chiudiGatt()
        fase = null
        principale.removeCallbacksAndMessages(null)
        if (registrato) {
            registrato = false
            try { contesto.unregisterReceiver(ricevitore) } catch (e: IllegalArgumentException) { /* non registrato */ }
        }
    }

    fun riprendi() {
        inPrimoPiano = true
    }

    /** In pausa la ricerca finisce subito, con i Polpo trovati fin lì; il collegamento resta. */
    fun pausa() {
        inPrimoPiano = false
        finisciScansione()
    }

    // ---------------- ricerca ----------------

    /** Cerca i Polpo con il Link via Bluetooth acceso per [ms] millisecondi (al massimo 10 s). */
    fun cerca(ms: Int) {
        principale.post {
            if (scansione != null) return@post erroreRicerca("C'è già una ricerca in corso.")
            if (!pronto(::erroreRicerca)) return@post
            permessi.con(permessi.scansione(), ::erroreRicerca) { avviaScansione(BleDati.durata(ms)) }
        }
    }

    private fun avviaScansione(durata: Long) {
        if (!pronto(::erroreRicerca)) return
        if (scansione != null) return erroreRicerca("C'è già una ricerca in corso.")
        if (!inPrimoPiano) return erroreRicerca("La ricerca Bluetooth funziona solo con l'app in primo piano.")
        if (Build.VERSION.SDK_INT < 31) {
            val posizione = contesto.getSystemService(Context.LOCATION_SERVICE) as LocationManager?
            if (posizione != null && !LocationManagerCompat.isLocationEnabled(posizione)) {
                return erroreRicerca("Su questa versione di Android la ricerca Bluetooth funziona solo con la posizione attiva: accendila nelle impostazioni (l'app non la usa).")
            }
        }
        if (!limite.permetti(SystemClock.elapsedRealtime())) {
            return erroreRicerca("Troppe ricerche ravvicinate: Android ne permette 5 ogni 30 secondi. Aspetta un poco e riprova.")
        }
        val scanner = adattatore?.bluetoothLeScanner ?: return erroreRicerca(BleTelefono.SPENTO)
        val richiamo = object : ScanCallback() {
            override fun onScanResult(callbackType: Int, result: ScanResult) {
                val t = trovato(result)
                principale.post { if (scansione === this) aggiungi(t) }
            }

            override fun onBatchScanResults(results: MutableList<ScanResult>) {
                val lista = results.map { trovato(it) }
                principale.post { if (scansione === this) lista.forEach { aggiungi(it) } }
            }

            override fun onScanFailed(errorCode: Int) {
                principale.post {
                    if (scansione !== this) return@post
                    scansione = null
                    principale.removeCallbacks(fineScansione)
                    erroreRicerca("Ricerca non riuscita (codice $errorCode).")
                }
            }
        }
        trovati.clear()
        // solo gli annunci con il servizio Polpo Link: gli altri dispositivi non arrivano nemmeno all'app
        val filtro = ScanFilter.Builder().setServiceUuid(ParcelUuid(LinkBleDati.SERVIZIO)).build()
        val impostazioni = ScanSettings.Builder().setScanMode(ScanSettings.SCAN_MODE_LOW_LATENCY).build()
        try {
            scanner.startScan(listOf(filtro), impostazioni, richiamo)
        } catch (e: SecurityException) {
            return erroreRicerca(permessi.negato())
        } catch (e: IllegalStateException) {
            return erroreRicerca(BleTelefono.SPENTO)
        }
        scansione = richiamo
        principale.postDelayed(fineScansione, durata)
    }

    private fun trovato(r: ScanResult): LinkBleDati.Trovato {
        // il nome dall'annuncio («Polpo-XXXX»); l'abbinamento dal telefono (serve «Dispositivi nelle vicinanze»)
        val abbinato = try { r.device.bondState == BluetoothDevice.BOND_BONDED } catch (e: SecurityException) { false }
        return LinkBleDati.Trovato(r.scanRecord?.deviceName.orEmpty(), r.device.address, r.rssi, abbinato)
    }

    private fun aggiungi(t: LinkBleDati.Trovato) {
        val prima = trovati[t.addr]
        if (prima == null && trovati.size >= TROVATI_MAX) return
        val u = prima?.unisci(t) ?: t
        trovati[t.addr] = u
        if (u.nome.isNotEmpty()) nomi[u.addr] = u.nome
    }

    private fun finisciScansione() {
        if (scansione == null) return
        fermaScansione()
        manda(LinkBleDati.trovati(trovati.values))
        trovati.clear()
    }

    private fun fermaScansione() {
        val r = scansione ?: return
        scansione = null
        principale.removeCallbacks(fineScansione)
        try {
            adattatore?.takeIf { it.isEnabled }?.bluetoothLeScanner?.stopScan(r)
        } catch (e: SecurityException) {
            // permesso tolto nel frattempo: la scansione si ferma comunque con l'app
        } catch (e: IllegalStateException) {
            // Bluetooth spento
        }
    }

    // ---------------- apertura ----------------

    /**
     * Apre il collegamento con il Polpo [addr]: collegamento GATT, MTU, servizi, abbinamento se il telefono non lo è
     * ancora (finestra di Android con il codice del Polpo), notifiche di TX. Esito: «link.aperto» o «link.errore».
     */
    fun apri(addr: String?) {
        principale.post {
            val a = addr?.trim()?.uppercase().orEmpty()
            if (!BluetoothAdapter.checkBluetoothAddress(a)) return@post errore("Indirizzo Bluetooth non valido.")
            if (!pronto(::errore)) return@post
            permessi.con(permessi.collegamento(), ::errore) { apriOra(a) }
        }
    }

    private fun apriOra(addr: String) {
        if (!pronto(::errore)) return
        finisciScansione() // Android collega meglio senza una ricerca in corso
        chiudiOra() // un collegamento per volta: quello di prima si chiude (o si annulla, senza eventi)
        indirizzo = addr
        riprovato = false
        fase = Fase.COLLEGAMENTO
        connetti()
    }

    private fun connetti() {
        val a = adattatore ?: return
        scopertaChiesta = false
        mtu = LinkBleDati.MTU_MIN
        rx = null
        tx = null
        val g = try {
            // TRANSPORT_LE: il Polpo (ESP32-S3) ha solo il Bluetooth LE
            a.getRemoteDevice(indirizzo).connectGatt(contesto, false, richiami, BluetoothDevice.TRANSPORT_LE)
        } catch (e: SecurityException) {
            return fallisci(permessi.negato())
        } catch (e: IllegalArgumentException) {
            return fallisci("Indirizzo Bluetooth non valido.")
        }
        if (g == null) return fallisci("Collegamento non riuscito.")
        gatt = g
        passo(ATTESA_PASSO_MS)
    }

    private fun passo(ms: Long) {
        principale.removeCallbacks(scadutoPasso)
        principale.postDelayed(scadutoPasso, ms)
    }

    private fun scopri(g: BluetoothGatt) {
        principale.removeCallbacks(scadutaMtu)
        scopertaChiesta = true
        passo(ATTESA_PASSO_MS)
        val ok = try { g.discoverServices() } catch (e: SecurityException) { false }
        if (!ok) fallisci("Servizi del Polpo non letti.")
    }

    private fun servizi(g: BluetoothGatt) {
        val s = g.getService(LinkBleDati.SERVIZIO)
        val r = s?.getCharacteristic(LinkBleDati.RX)
        val t = s?.getCharacteristic(LinkBleDati.TX)
        val adatto = r != null && t != null && t.getDescriptor(LinkBleDati.CCCD) != null &&
            r.properties and BluetoothGattCharacteristic.PROPERTY_WRITE != 0 &&
            t.properties and BluetoothGattCharacteristic.PROPERTY_NOTIFY != 0
        if (!adatto) return fallisci(LinkBleDati.SENZA_SERVIZIO)
        rx = r
        tx = t
        // L'abbinamento si avvia sul collegamento LE già aperto, così Android non prova il Bluetooth classico.
        // Il codice di 6 cifre lo mostra il Polpo; Android lo chiede con la sua finestra.
        val d = g.device
        when (statoAbbinamento(d)) {
            BluetoothDevice.BOND_BONDED -> attivaNotifiche()
            BluetoothDevice.BOND_BONDING -> attendiAbbinamento() // l'ha già chiesto il Polpo
            else -> {
                attendiAbbinamento()
                val partito = try { d.createBond() } catch (e: SecurityException) { false }
                if (!partito && statoAbbinamento(d) != BluetoothDevice.BOND_BONDING) fallisci(LinkBleDati.ABBINAMENTO_NON_RIUSCITO)
            }
        }
    }

    private fun attendiAbbinamento() {
        fase = Fase.ABBINAMENTO
        passo(ATTESA_ABBINAMENTO_MS)
    }

    private fun abbinamento(stato: Int, prima: Int) {
        if (fase != Fase.ABBINAMENTO) return
        if (stato == BluetoothDevice.BOND_BONDED) {
            fase = Fase.NOTIFICHE
            passo(ATTESA_PASSO_MS)
            principale.postDelayed(dopoAbbinamento, PAUSA_DOPO_ABBINAMENTO_MS) // la cifratura si assesta
        } else if (stato == BluetoothDevice.BOND_NONE && prima == BluetoothDevice.BOND_BONDING) {
            fallisci(LinkBleDati.ABBINAMENTO_NON_RIUSCITO)
        }
    }

    private fun attivaNotifiche() {
        val g = gatt ?: return
        val t = tx ?: return
        fase = Fase.NOTIFICHE
        passo(ATTESA_PASSO_MS)
        val cccd = t.getDescriptor(LinkBleDati.CCCD) ?: return fallisci(LinkBleDati.SENZA_SERVIZIO)
        val ok = try {
            g.setCharacteristicNotification(t, true) && scriviCccd(g, cccd)
        } catch (e: SecurityException) {
            false
        } catch (e: Rifiutato) {
            false
        }
        if (!ok) fallisci("Notifiche del Polpo non attivate.")
    }

    /** L'unico descrittore che l'app scrive: il CCCD di TX del servizio Polpo Link (vedi [LinkBleDati.controllaDescrittore]). */
    @Suppress("DEPRECATION")
    private fun scriviCccd(g: BluetoothGatt, d: BluetoothGattDescriptor): Boolean {
        LinkBleDati.controllaDescrittore(d.characteristic?.service?.uuid, d.characteristic?.uuid, d.uuid)
        val valore = BluetoothGattDescriptor.ENABLE_NOTIFICATION_VALUE
        return if (Build.VERSION.SDK_INT >= 33) {
            g.writeDescriptor(d, valore) == BluetoothStatusCodes.SUCCESS
        } else {
            d.value = valore
            g.writeDescriptor(d)
        }
    }

    private fun apertoOra() {
        principale.removeCallbacks(scadutoPasso)
        fase = null
        aperto = true
        coda.svuota() // niente avanzi di un collegamento precedente
        scrivibile = true
        val nome = nomi[indirizzo] ?: try { gatt?.device?.name } catch (e: SecurityException) { null }
        manda(LinkBleDati.aperto(nome.orEmpty(), mtu))
        pompa()
    }

    /** L'apertura non è riuscita: si chiude tutto e la pagina riceve «link.errore». */
    private fun fallisci(messaggio: String) {
        if (fase == null) return
        chiudiGatt()
        fase = null
        errore(messaggio)
    }

    // ---------------- righe ----------------

    /**
     * Mette in coda i byte (base64) di una riga per il Polpo; dal thread della pagina. false se il collegamento non è
     * aperto, se i dati non sono base64 o se la coda supererebbe 64 KB.
     */
    fun scrivi(base64: String): Boolean {
        if (!scrivibile) return false
        val dati = try { Base64.decode(base64, Base64.DEFAULT) } catch (e: IllegalArgumentException) { return false }
        if (!coda.aggiungi(dati)) return false
        principale.post { pompa() }
        return true
    }

    // un pezzo alla volta: il prossimo parte quando il Polpo ha risposto alla scrittura (onCharacteristicWrite)
    private fun pompa() {
        if (!aperto || inVolo != null) return
        inVolo = coda.prendi(mtu) ?: return
        tentativi = 0
        invia()
    }

    private fun invia() {
        val g = gatt ?: return
        val r = rx ?: return
        val pezzo = inVolo ?: return
        val esito = try { scriviRx(g, r, pezzo) } catch (e: SecurityException) { ERRORE } catch (e: Rifiutato) { ERRORE }
        when (esito) {
            FATTO -> principale.postDelayed(scadutaScrittura, ATTESA_SCRITTURA_MS)
            OCCUPATO -> if (++tentativi <= TENTATIVI_MAX) principale.postDelayed(riprova, ATTESA_RIPROVA_MS) else caduto()
            else -> caduto()
        }
    }

    /** L'unica scrittura Bluetooth dell'app: un pezzo di riga sulla caratteristica RX del Polpo, con risposta. */
    @Suppress("DEPRECATION")
    private fun scriviRx(g: BluetoothGatt, c: BluetoothGattCharacteristic, valore: ByteArray): Int {
        LinkBleDati.controllaScrittura(c.service?.uuid, c.uuid)
        return if (Build.VERSION.SDK_INT >= 33) {
            when (g.writeCharacteristic(c, valore, BluetoothGattCharacteristic.WRITE_TYPE_DEFAULT)) {
                BluetoothStatusCodes.SUCCESS -> FATTO
                BluetoothStatusCodes.ERROR_GATT_WRITE_REQUEST_BUSY -> OCCUPATO
                else -> ERRORE
            }
        } else {
            c.writeType = BluetoothGattCharacteristic.WRITE_TYPE_DEFAULT
            c.value = valore
            // fino ad Android 12 false non dice perché: di solito un'altra operazione non è ancora finita
            if (g.writeCharacteristic(c)) FATTO else OCCUPATO
        }
    }

    /** Il collegamento aperto è caduto (o una scrittura non è riuscita): «link.chiuso» con motivo «scollegato». */
    private fun caduto() {
        if (!aperto) return
        chiudiGatt()
        manda(LinkBleDati.chiuso(scollegato = true))
    }

    // ---------------- chiusura ----------------

    /**
     * La pagina chiude il collegamento: «link.chiuso» con motivo «porta chiusa». Un'apertura in corso si annulla senza
     * eventi: la pagina lo sa già, e un evento in ritardo potrebbe arrivare a chi sta aprendo un altro collegamento.
     */
    fun chiudi() {
        scrivibile = false // da subito: le scritture che seguono rispondono false
        principale.post { chiudiOra() }
    }

    private fun chiudiOra() {
        if (aperto) {
            chiudiGatt()
            manda(LinkBleDati.chiuso(scollegato = false))
        } else if (fase != null) {
            chiudiGatt()
            fase = null
        }
    }

    private fun spento() {
        if (scansione != null) {
            fermaScansione()
            erroreRicerca(LinkBleDati.SPENTO_ORA)
        }
        if (aperto) caduto() else fallisci(LinkBleDati.SPENTO_ORA)
    }

    // lo stato torna a «niente»: senza eventi (li manda chi chiama)
    private fun chiudiGatt() {
        principale.removeCallbacks(scadutoPasso)
        principale.removeCallbacks(scadutaMtu)
        principale.removeCallbacks(dopoAbbinamento)
        principale.removeCallbacks(ricollega)
        principale.removeCallbacks(scadutaScrittura)
        principale.removeCallbacks(riprova)
        aperto = false
        scrivibile = false
        coda.svuota()
        inVolo = null
        rx = null
        tx = null
        val g = gatt ?: return
        gatt = null
        try {
            g.disconnect()
            g.close()
        } catch (e: SecurityException) {
            // permesso tolto: Android chiude comunque il collegamento dell'app
        }
    }

    // ---------------- richiami di Android (da un thread del Bluetooth) ----------------

    private val richiami = object : BluetoothGattCallback() {
        override fun onConnectionStateChange(g: BluetoothGatt, status: Int, newState: Int) {
            principale.post {
                if (g !== gatt) return@post
                if (status == BluetoothGatt.GATT_SUCCESS && newState == BluetoothProfile.STATE_CONNECTED) {
                    if (fase != Fase.COLLEGAMENTO) return@post
                    fase = Fase.PREPARAZIONE
                    passo(ATTESA_PASSO_MS)
                    // MTU 247 come il Polpo; se Android non risponde si va avanti con 23
                    val chiesta = try { g.requestMtu(LinkBleDati.MTU_RICHIESTA) } catch (e: SecurityException) { false }
                    if (chiesta) principale.postDelayed(scadutaMtu, ATTESA_MTU_MS) else scopri(g)
                } else if (newState == BluetoothProfile.STATE_DISCONNECTED || status != BluetoothGatt.GATT_SUCCESS) {
                    val f = fase
                    when {
                        aperto -> caduto()
                        // 133: l'errore generico di Android al primo tentativo, spesso passeggero: si riprova una volta
                        f == Fase.COLLEGAMENTO && status == 133 && !riprovato -> {
                            riprovato = true
                            chiudiGatt()
                            principale.postDelayed(ricollega, ATTESA_RICOLLEGA_MS)
                        }
                        f != null -> fallisci(LinkBleDati.cadutoInApertura(f, statoAbbinamento(g.device) == BluetoothDevice.BOND_BONDED, status))
                        else -> chiudiGatt()
                    }
                }
            }
        }

        override fun onMtuChanged(g: BluetoothGatt, mtu: Int, status: Int) {
            principale.post {
                if (g !== gatt || fase != Fase.PREPARAZIONE || scopertaChiesta) return@post
                if (status == BluetoothGatt.GATT_SUCCESS) this@LinkBle.mtu = mtu.coerceIn(LinkBleDati.MTU_MIN, LinkBleDati.MTU_MAX)
                scopri(g)
            }
        }

        override fun onServicesDiscovered(g: BluetoothGatt, status: Int) {
            principale.post {
                if (g !== gatt || fase != Fase.PREPARAZIONE) return@post
                if (status != BluetoothGatt.GATT_SUCCESS) return@post fallisci(LinkBleDati.erroreGatt("Lettura dei servizi", status))
                servizi(g)
            }
        }

        override fun onDescriptorWrite(g: BluetoothGatt, d: BluetoothGattDescriptor, status: Int) {
            principale.post {
                if (g !== gatt || fase != Fase.NOTIFICHE) return@post
                if (status != BluetoothGatt.GATT_SUCCESS) return@post fallisci(LinkBleDati.erroreGatt("Attivazione delle notifiche", status))
                apertoOra()
            }
        }

        override fun onCharacteristicWrite(g: BluetoothGatt, c: BluetoothGattCharacteristic, status: Int) {
            principale.post {
                if (g !== gatt || inVolo == null) return@post
                principale.removeCallbacks(scadutaScrittura)
                if (status != BluetoothGatt.GATT_SUCCESS) return@post caduto()
                inVolo = null
                pompa()
            }
        }

        override fun onCharacteristicChanged(g: BluetoothGatt, c: BluetoothGattCharacteristic, value: ByteArray) {
            ricevuti(g, c, value.copyOf())
        }

        @Deprecated("Android 12 e precedenti")
        @Suppress("DEPRECATION")
        override fun onCharacteristicChanged(g: BluetoothGatt, c: BluetoothGattCharacteristic) {
            if (Build.VERSION.SDK_INT < 33) ricevuti(g, c, c.value?.copyOf() ?: ByteArray(0))
        }
    }

    // i pezzi delle righe del Polpo, nell'ordine: le riunisce la pagina fino a «\n»
    private fun ricevuti(g: BluetoothGatt, c: BluetoothGattCharacteristic, valore: ByteArray) {
        principale.post {
            if (g === gatt && aperto && c.uuid == LinkBleDati.TX && valore.isNotEmpty()) manda(LinkBleDati.dati(valore))
        }
    }

    // ---------------- aiuti ----------------

    private fun statoAbbinamento(d: BluetoothDevice): Int =
        try { d.bondState } catch (e: SecurityException) { BluetoothDevice.BOND_NONE }

    private fun pronto(errore: (String) -> Unit): Boolean {
        when {
            adattatore == null -> errore(BleTelefono.ASSENTE)
            !adattatore.isEnabled -> errore(BleTelefono.SPENTO)
            else -> return true
        }
        return false
    }

    private fun erroreRicerca(messaggio: String) {
        manda(LinkBleDati.erroreRicerca(messaggio))
    }

    private fun errore(messaggio: String) {
        manda(LinkBleDati.errore(messaggio))
    }

    companion object {
        private const val TROVATI_MAX = 50 // quanti indirizzi tenere durante una ricerca (ne vanno alla pagina 20)
        private const val ATTESA_PASSO_MS = 15_000L
        private const val ATTESA_MTU_MS = 5_000L
        private const val ATTESA_ABBINAMENTO_MS = 90_000L // il tempo di leggere il codice sul Polpo e scriverlo
        private const val PAUSA_DOPO_ABBINAMENTO_MS = 600L
        private const val ATTESA_RICOLLEGA_MS = 600L
        private const val ATTESA_SCRITTURA_MS = 10_000L
        private const val ATTESA_RIPROVA_MS = 30L
        private const val TENTATIVI_MAX = 50
        private const val FATTO = 0
        private const val OCCUPATO = 1
        private const val ERRORE = 2
    }
}
