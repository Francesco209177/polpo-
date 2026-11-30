package io.github.francesco209177.polpo

import org.json.JSONArray
import org.json.JSONObject
import java.util.Base64
import java.util.UUID

/**
 * Polpo Link via Bluetooth, la parte pura (provata senza Android): gli UUID del servizio del Polpo
 * (studio/docs/PROTOCOLLO_POLPO_LINK.md), l'unica scrittura permessa, i pezzi lunghi al massimo MTU − 3 byte, la coda
 * delle righe da mandare, gli eventi per la pagina e i testi degli errori.
 */
object LinkBleDati {
    /** Il servizio «Polpo Link»: annunciato dal Polpo quando il Link via Bluetooth è acceso. */
    val SERVIZIO: UUID = UUID.fromString("506f6c70-6f4c-696e-6b00-000000000001")

    /** RX (telefono → Polpo): scrittura con risposta, cifrata e autenticata. È l'unica caratteristica che l'app scrive. */
    val RX: UUID = UUID.fromString("506f6c70-6f4c-696e-6b00-000000000002")

    /** TX (Polpo → telefono): notifiche, cifrate e autenticate. */
    val TX: UUID = UUID.fromString("506f6c70-6f4c-696e-6b00-000000000003")

    /** Il descrittore CCCD, che accende le notifiche di TX. */
    val CCCD: UUID = UUID.fromString("00002902-0000-1000-8000-00805f9b34fb")

    const val MTU_RICHIESTA = 247 // quella che chiede anche il Polpo
    const val MTU_MIN = 23 // quella di partenza del Bluetooth LE
    const val MTU_MAX = 517
    const val CODA_MAX = 64 * 1024 // byte in attesa di partire; oltre, linkBleScrivi risponde false
    const val TROVATI_MAX = 20

    /**
     * L'unica scrittura su una caratteristica che il ponte permette: RX del servizio Polpo Link. Lancia [Rifiutato]
     * per qualsiasi altra (anche TX dello stesso servizio, o un RX con lo stesso UUID in un altro servizio).
     */
    fun controllaScrittura(servizio: UUID?, caratteristica: UUID?) {
        if (servizio != SERVIZIO || caratteristica != RX) {
            throw Rifiutato("Scrittura Bluetooth rifiutata: l'app scrive solo le righe di Polpo Link al Polpo.")
        }
    }

    /** L'unico descrittore che l'app scrive: il CCCD di TX, per accendere le notifiche del Polpo. */
    fun controllaDescrittore(servizio: UUID?, caratteristica: UUID?, descrittore: UUID?) {
        if (servizio != SERVIZIO || caratteristica != TX || descrittore != CCCD) {
            throw Rifiutato("Scrittura Bluetooth rifiutata: l'app accende solo le notifiche di Polpo Link.")
        }
    }

    /** I byte utili in una scrittura con la [mtu] concordata: MTU − 3 (l'intestazione ATT). */
    fun utili(mtu: Int): Int = mtu.coerceIn(MTU_MIN, MTU_MAX) - 3

    /** I [dati] divisi in pezzi di al massimo [utili] (mtu) byte, nell'ordine. */
    fun pezzi(dati: ByteArray, mtu: Int): List<ByteArray> {
        val n = utili(mtu)
        return (dati.indices step n).map { dati.copyOfRange(it, minOf(it + n, dati.size)) }
    }

    /**
     * Le righe in attesa di partire, in ordine: si aggiungono dal thread della pagina, si mandano dal thread principale
     * un pezzo alla volta. Un pezzo non mescola mai due scritture della pagina (ognuna è una riga terminata da «\n»).
     */
    class CodaScrittura(private val capienza: Int = CODA_MAX) {
        private val righe = ArrayDeque<ByteArray>()
        private var inizio = 0 // byte della prima riga già presi
        private var totale = 0 // byte ancora da prendere

        /** false se la coda passerebbe [capienza] byte (niente viene aggiunto). */
        @Synchronized
        fun aggiungi(dati: ByteArray): Boolean {
            if (dati.isEmpty()) return true
            if (totale.toLong() + dati.size > capienza) return false
            righe.addLast(dati.copyOf())
            totale += dati.size
            return true
        }

        /** Il prossimo pezzo, al massimo [utili] (mtu) byte, tolto dalla coda; null se è vuota. */
        @Synchronized
        fun prendi(mtu: Int): ByteArray? {
            val riga = righe.firstOrNull() ?: return null
            val fine = minOf(inizio + utili(mtu), riga.size)
            val pezzo = riga.copyOfRange(inizio, fine)
            totale -= pezzo.size
            if (fine == riga.size) {
                righe.removeFirst()
                inizio = 0
            } else {
                inizio = fine
            }
            return pezzo
        }

        @Synchronized
        fun svuota() {
            righe.clear()
            inizio = 0
            totale = 0
        }

        val inAttesa: Int
            @Synchronized get() = totale
    }

    /** Un Polpo trovato dalla ricerca; gli annunci dello stesso indirizzo si sommano con [unisci]. */
    data class Trovato(val nome: String, val addr: String, val rssi: Int, val abbinato: Boolean) {
        fun unisci(nuovo: Trovato) = Trovato(nuovo.nome.ifEmpty { nome }, addr, nuovo.rssi, abbinato || nuovo.abbinato)
    }

    /** L'evento «linkble.trovati»: i più vicini per primi, al massimo [TROVATI_MAX]. */
    fun trovati(lista: Collection<Trovato>): JSONObject {
        val d = JSONArray()
        for (t in lista.sortedByDescending { it.rssi }.take(TROVATI_MAX)) {
            d.put(JSONObject().put("nome", t.nome).put("addr", t.addr).put("rssi", t.rssi).put("abbinato", t.abbinato))
        }
        return JSONObject().put("tipo", "linkble.trovati").put("dispositivi", d)
    }

    fun erroreRicerca(messaggio: String): JSONObject = JSONObject().put("tipo", "linkble.errore").put("messaggio", messaggio)

    fun aperto(nome: String, mtu: Int): JSONObject = JSONObject().put("tipo", "link.aperto").put("nome", nome).put("mtu", mtu)

    fun errore(messaggio: String): JSONObject = JSONObject().put("tipo", "link.errore").put("messaggio", messaggio)

    fun dati(byte: ByteArray): JSONObject = JSONObject().put("tipo", "link.dati").put("dati", Base64.getEncoder().encodeToString(byte))

    /** «link.chiuso»: [scollegato] = il collegamento è caduto (Polpo spento, lontano, Bluetooth spento); altrimenti l'ha chiuso la pagina. */
    fun chiuso(scollegato: Boolean): JSONObject =
        JSONObject().put("tipo", "link.chiuso").put("motivo", if (scollegato) "scollegato" else "porta chiusa")

    // ---------------- testi ----------------

    const val NON_RISPONDE = "Il Polpo non risponde: è acceso, vicino e con «Polpo via Bluetooth» attivo?"
    const val SENZA_SERVIZIO = "Questo dispositivo non ha il servizio Polpo Link: è un Polpo con il firmware 0.6 o successivo?"
    const val ABBINAMENTO_NON_RIUSCITO = "Abbinamento non riuscito: il codice era sbagliato, la finestra di Android è stata " +
        "chiusa o sul Polpo non era aperto «Abbina un dispositivo». Riprova."
    const val ABBINAMENTO_SCADUTO = "Abbinamento non concluso in tempo: riprova e scrivi nella finestra di Android il codice mostrato sul Polpo."
    const val DA_ABBINARE = "Il Polpo ha chiuso il collegamento. La prima volta il telefono va abbinato: sul Polpo apri " +
        "Impostazioni › Polpo via Bluetooth › Abbina un dispositivo e riprova entro 60 secondi."
    const val NON_RICONOSCIUTO = "Il Polpo non riconosce più questo telefono (forse hai usato «Dimentica gli abbinati»): " +
        "togli il Polpo dai dispositivi Bluetooth nelle impostazioni del telefono e abbinalo di nuovo."
    const val SPENTO_ORA = "Il Bluetooth è stato spento."

    /** I passi dell'apertura, nell'ordine. */
    enum class Fase { COLLEGAMENTO, PREPARAZIONE, ABBINAMENTO, NOTIFICHE }

    /** Il messaggio di «link.errore» quando un passo del collegamento non riesce con lo [stato] GATT. */
    fun erroreGatt(cosa: String, stato: Int): String = when (stato) {
        5, 8, 15, 137 -> NON_RICONOSCIUTO // autenticazione o cifratura insufficienti, abbinamento non valido
        else -> "$cosa non riuscita (codice $stato)."
    }

    /** Il messaggio quando il collegamento cade prima di essere aperto: dipende dalla [fase] e dall'abbinamento. */
    fun cadutoInApertura(fase: Fase, abbinato: Boolean, stato: Int): String = when {
        fase == Fase.COLLEGAMENTO -> "Il Polpo non risponde (codice $stato): è acceso, vicino e con «Polpo via Bluetooth» attivo?"
        fase == Fase.ABBINAMENTO -> ABBINAMENTO_NON_RIUSCITO
        !abbinato -> DA_ABBINARE // il Polpo scollega chi non è abbinato, fuori dalla finestra di abbinamento
        else -> "Il Polpo ha chiuso il collegamento (codice $stato). Se sul Polpo hai usato «Dimentica gli abbinati», " +
            "togli il Polpo dai dispositivi Bluetooth nelle impostazioni del telefono e abbinalo di nuovo."
    }
}
