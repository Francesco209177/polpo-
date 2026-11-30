package io.github.francesco209177.polpo

import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertThrows
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.File
import java.util.Base64
import java.util.UUID

/** Polpo Link via Bluetooth: UUID del contratto, l'unica scrittura permessa, pezzi alla MTU, coda ed eventi. */
class LinkBleDatiTest {
    private val batteria = UUID.fromString("0000180f-0000-1000-8000-00805f9b34fb")
    private val livello = UUID.fromString("00002a19-0000-1000-8000-00805f9b34fb")

    @Test
    fun uuidDelContratto() {
        // studio/docs/PROTOCOLLO_POLPO_LINK.md, «Polpo Link via Bluetooth»
        assertEquals("506f6c70-6f4c-696e-6b00-000000000001", LinkBleDati.SERVIZIO.toString())
        assertEquals("506f6c70-6f4c-696e-6b00-000000000002", LinkBleDati.RX.toString())
        assertEquals("506f6c70-6f4c-696e-6b00-000000000003", LinkBleDati.TX.toString())
        assertEquals(247, LinkBleDati.MTU_RICHIESTA)
    }

    @Test
    fun siScriveSoloSuRxDelPolpo() {
        LinkBleDati.controllaScrittura(LinkBleDati.SERVIZIO, LinkBleDati.RX)
        val vietate = listOf(
            LinkBleDati.SERVIZIO to LinkBleDati.TX, // TX è del Polpo
            LinkBleDati.SERVIZIO to LinkBleDati.SERVIZIO,
            batteria to LinkBleDati.RX, // lo stesso UUID in un altro servizio
            batteria to livello,
            null to LinkBleDati.RX,
            LinkBleDati.SERVIZIO to null,
            UUID.fromString("506f6c70-6f4c-696e-6b00-000000000004") to LinkBleDati.RX,
        )
        for ((s, c) in vietate) {
            val e = assertThrows("$s / $c", Rifiutato::class.java) { LinkBleDati.controllaScrittura(s, c) }
            assertTrue(e.message!!.contains("Polpo Link"))
        }
        // i descrittori: solo il CCCD di TX, per accendere le notifiche
        LinkBleDati.controllaDescrittore(LinkBleDati.SERVIZIO, LinkBleDati.TX, LinkBleDati.CCCD)
        assertThrows(Rifiutato::class.java) { LinkBleDati.controllaDescrittore(LinkBleDati.SERVIZIO, LinkBleDati.RX, LinkBleDati.CCCD) }
        assertThrows(Rifiutato::class.java) { LinkBleDati.controllaDescrittore(batteria, livello, LinkBleDati.CCCD) }
        assertThrows(Rifiutato::class.java) { LinkBleDati.controllaDescrittore(LinkBleDati.SERVIZIO, LinkBleDati.TX, livello) }
    }

    @Test
    fun pezziLunghiAlMassimoMtuMenoTre() {
        assertEquals(244, LinkBleDati.utili(247))
        assertEquals(20, LinkBleDati.utili(23))
        assertEquals(20, LinkBleDati.utili(10)) // sotto il minimo del Bluetooth LE non si va
        assertEquals(514, LinkBleDati.utili(9000))
        val riga = ByteArray(2049) { (it % 251).toByte() } // una riga di 2048 byte più «\n»
        val p = LinkBleDati.pezzi(riga, 247)
        assertEquals(listOf(244, 244, 244, 244, 244, 244, 244, 244, 97), p.map { it.size })
        assertArrayEquals(riga, p.fold(ByteArray(0)) { a, b -> a + b })
        assertEquals(103, LinkBleDati.pezzi(riga, 23).size) // 2049 / 20, arrotondato in su
        assertTrue(LinkBleDati.pezzi(ByteArray(0), 247).isEmpty())
        assertEquals(listOf(244), LinkBleDati.pezzi(ByteArray(244), 247).map { it.size })
    }

    @Test
    fun codaUnPezzoAllaVoltaSenzaMescolareLeRighe() {
        val c = LinkBleDati.CodaScrittura()
        val ping = "{\"id\":1,\"cmd\":\"ping\"}\n".toByteArray()
        val lunga = ByteArray(300) { 'a'.code.toByte() } + '\n'.code.toByte()
        assertTrue(c.aggiungi(ping))
        assertTrue(c.aggiungi(lunga))
        assertTrue(c.aggiungi(ByteArray(0))) // niente da mandare, ma non è un errore
        assertEquals(ping.size + lunga.size, c.inAttesa)
        assertArrayEquals(ping, c.prendi(247)) // la riga corta intera, da sola anche se c'è spazio
        assertEquals(244, c.prendi(247)!!.size)
        val resto = c.prendi(247)!!
        assertEquals(57, resto.size)
        assertEquals('\n'.code.toByte(), resto.last())
        assertNull(c.prendi(247))
        assertEquals(0, c.inAttesa)
        // la MTU può cambiare tra un pezzo e l'altro: conta quella del momento
        c.aggiungi(ByteArray(50))
        assertEquals(20, c.prendi(23)!!.size)
        assertEquals(30, c.prendi(247)!!.size)
        // i byte aggiunti sono copiati: la pagina (o chi chiama) può riusare il suo array
        val dati = byteArrayOf(1, 2, 3)
        c.aggiungi(dati)
        dati[0] = 9
        assertArrayEquals(byteArrayOf(1, 2, 3), c.prendi(247))
    }

    @Test
    fun codaFinoA64Kb() {
        val c = LinkBleDati.CodaScrittura()
        assertEquals(64 * 1024, LinkBleDati.CODA_MAX)
        assertTrue(c.aggiungi(ByteArray(60 * 1024)))
        assertFalse(c.aggiungi(ByteArray(5 * 1024))) // rifiutata intera: niente righe a metà
        assertEquals(60 * 1024, c.inAttesa)
        assertTrue(c.aggiungi(ByteArray(4 * 1024)))
        assertFalse(c.aggiungi(ByteArray(1)))
        c.prendi(247)
        assertTrue(c.aggiungi(ByteArray(244))) // lo spazio si libera man mano che i pezzi partono
        c.svuota()
        assertEquals(0, c.inAttesa)
        assertNull(c.prendi(247))
        val piccola = LinkBleDati.CodaScrittura(10)
        assertTrue(piccola.aggiungi(ByteArray(10)))
        assertFalse(piccola.aggiungi(ByteArray(1)))
    }

    @Test
    fun eventiPerLaPagina() {
        val polpi = listOf(
            LinkBleDati.Trovato("Polpo-1A2B", "24:0A:C4:12:1A:2B", -70, false),
            LinkBleDati.Trovato("Polpo-77C0", "24:0A:C4:99:77:C0", -50, true),
        )
        val t = LinkBleDati.trovati(polpi)
        assertEquals("linkble.trovati", t.getString("tipo"))
        val d = t.getJSONArray("dispositivi")
        assertEquals(2, d.length())
        assertEquals("Polpo-77C0", d.getJSONObject(0).getString("nome")) // il più vicino per primo
        assertTrue(d.getJSONObject(0).getBoolean("abbinato"))
        assertEquals(-70, d.getJSONObject(1).getInt("rssi"))
        assertEquals(setOf("nome", "addr", "rssi", "abbinato"), d.getJSONObject(0).keys().asSequence().toSet())
        assertEquals(20, LinkBleDati.trovati((1..30).map { LinkBleDati.Trovato("", "24:0A:C4:00:00:" + it.toString().padStart(2, '0'), -it, false) })
            .getJSONArray("dispositivi").length())

        val a = LinkBleDati.aperto("Polpo-1A2B", 247)
        assertEquals("link.aperto", a.getString("tipo"))
        assertEquals("Polpo-1A2B", a.getString("nome"))
        assertEquals(247, a.getInt("mtu"))
        val dati = LinkBleDati.dati("{\"id\":1}\n".toByteArray())
        assertEquals("link.dati", dati.getString("tipo"))
        assertEquals("{\"id\":1}\n", String(Base64.getDecoder().decode(dati.getString("dati"))))
        assertEquals("scollegato", LinkBleDati.chiuso(scollegato = true).getString("motivo"))
        assertEquals("porta chiusa", LinkBleDati.chiuso(scollegato = false).getString("motivo"))
        assertEquals("link.chiuso", LinkBleDati.chiuso(true).getString("tipo"))
        assertEquals("link.errore", LinkBleDati.errore("x").getString("tipo"))
        assertEquals("linkble.errore", LinkBleDati.erroreRicerca("x").getString("tipo"))
        assertEquals("x", LinkBleDati.erroreRicerca("x").getString("messaggio"))
    }

    @Test
    fun annunciDelloStessoPolpo() {
        val annuncio = LinkBleDati.Trovato("", "24:0A:C4:12:1A:2B", -80, false)
        val risposta = LinkBleDati.Trovato("Polpo-1A2B", "24:0A:C4:12:1A:2B", -60, false)
        val u = annuncio.unisci(risposta).unisci(LinkBleDati.Trovato("", "24:0A:C4:12:1A:2B", -65, true))
        assertEquals("Polpo-1A2B", u.nome) // il nome della risposta alla scansione resta
        assertEquals(-65, u.rssi)
        assertTrue(u.abbinato)
    }

    @Test
    fun messaggiDegliErrori() {
        assertTrue(LinkBleDati.cadutoInApertura(LinkBleDati.Fase.COLLEGAMENTO, false, 133).contains("non risponde (codice 133)"))
        // non abbinato e fuori dalla finestra di abbinamento: il Polpo scollega
        assertTrue(LinkBleDati.cadutoInApertura(LinkBleDati.Fase.PREPARAZIONE, false, 19).contains("Abbina un dispositivo"))
        assertEquals(LinkBleDati.ABBINAMENTO_NON_RIUSCITO, LinkBleDati.cadutoInApertura(LinkBleDati.Fase.ABBINAMENTO, false, 19))
        assertTrue(LinkBleDati.cadutoInApertura(LinkBleDati.Fase.NOTIFICHE, true, 19).contains("Dimentica gli abbinati"))
        assertEquals(LinkBleDati.NON_RICONOSCIUTO, LinkBleDati.erroreGatt("Attivazione delle notifiche", 5))
        assertEquals(LinkBleDati.NON_RICONOSCIUTO, LinkBleDati.erroreGatt("Attivazione delle notifiche", 137))
        assertEquals("Lettura dei servizi non riuscita (codice 129).", LinkBleDati.erroreGatt("Lettura dei servizi", 129))
    }

    /**
     * Il ponte non ha altre scritture Bluetooth: nel codice dell'app solo LinkBle scrive caratteristiche e avvia un
     * abbinamento, e ogni sua scrittura passa dal controllo; nessuno annuncia (android/PONTE.md).
     */
    @Test
    fun soloLinkBleScriveSulBluetooth() {
        val cartella = listOf(File("src/main/java/io/github/francesco209177/polpo"), File("app/src/main/java/io/github/francesco209177/polpo"))
            .first { it.isDirectory }
        val sorgenti = cartella.listFiles { f -> f.extension == "kt" }!!.associate { it.name to it.readText() }
        assertTrue(sorgenti.keys.containsAll(listOf("LinkBle.kt", "BleTelefono.kt", "MainActivity.kt")))
        val conta = { testo: String, cosa: Regex -> cosa.findAll(testo).count() }
        for ((nome, testo) in sorgenti) {
            val scritture = conta(testo, Regex("""\.writeCharacteristic\("""))
            val abbinamenti = conta(testo, Regex("""\.createBond\("""))
            if (nome == "LinkBle.kt") {
                assertEquals("$nome: writeCharacteristic solo in scriviRx (due forme: Android 13+ e precedenti)", 2, scritture)
                assertEquals(1, abbinamenti)
            } else {
                assertEquals("$nome scrive caratteristiche Bluetooth", 0, scritture)
                assertEquals("$nome avvia un abbinamento", 0, abbinamenti)
            }
            assertFalse("$nome annuncia", Regex("""BluetoothLeAdvertiser|startAdvertising|AdvertiseData""").containsMatchIn(testo))
            assertFalse("$nome usa il Bluetooth classico", Regex("""BluetoothSocket|listenUsing|createRfcomm""").containsMatchIn(testo))
        }
        // in LinkBle ogni scrittura è preceduta dal controllo, nella stessa funzione
        val link = sorgenti.getValue("LinkBle.kt")
        val scriviRx = link.substringAfter("private fun scriviRx(").substringBefore("\n    }\n")
        assertTrue(scriviRx.indexOf("LinkBleDati.controllaScrittura(") in 0 until scriviRx.indexOf(".writeCharacteristic("))
        assertEquals(2, conta(scriviRx, Regex("""\.writeCharacteristic\(""")))
        val scriviCccd = link.substringAfter("private fun scriviCccd(").substringBefore("\n    }\n")
        assertTrue(scriviCccd.indexOf("LinkBleDati.controllaDescrittore(") in 0 until scriviCccd.indexOf(".writeDescriptor("))
        assertEquals(2, conta(link, Regex("""\.writeDescriptor\(""")))
    }
}
