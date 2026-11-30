package io.github.francesco209177.polpo

import android.Manifest
import android.content.Context
import android.content.pm.PackageManager
import android.os.Build
import androidx.core.content.ContextCompat

/**
 * I permessi di Android per il Bluetooth, uguali per il Bluetooth del telefono ([BleTelefono]) e per il Polpo via
 * Bluetooth ([LinkBle]): da Android 12 «Dispositivi nelle vicinanze» (ricerca dichiarata «mai per la posizione» e
 * collegamento), fino ad Android 11 la posizione per la ricerca. Un solo dialogo, con la spiegazione, per tutti e due.
 */
class PermessiBle(
    private val contesto: Context,
    private val chiediPermessi: (permessi: Array<String>, spiegazione: String, poi: () -> Unit) -> Unit,
) {
    fun scansione(): String =
        if (Build.VERSION.SDK_INT >= 31) Manifest.permission.BLUETOOTH_SCAN else Manifest.permission.ACCESS_FINE_LOCATION

    fun collegamento(): String? =
        if (Build.VERSION.SDK_INT >= 31) Manifest.permission.BLUETOOTH_CONNECT else null // BLUETOOTH e BLUETOOTH_ADMIN sono già concessi

    /** Chiama [poi] se [permesso] c'è (o non serve); altrimenti lo chiede, e se la persona lo nega chiama [negato]. */
    fun con(permesso: String?, negato: (String) -> Unit, poi: () -> Unit) {
        if (permesso == null || concesso(permesso)) return poi()
        val (tutti, spiegazione) = if (Build.VERSION.SDK_INT >= 31) {
            arrayOf(Manifest.permission.BLUETOOTH_SCAN, Manifest.permission.BLUETOOTH_CONNECT) to
                "Per cercare i dispositivi Bluetooth vicini (anche il Polpo) e parlarci, Android chiede il permesso " +
                "«Dispositivi nelle vicinanze». L'app non usa la posizione e non manda niente in rete."
        } else {
            arrayOf(Manifest.permission.ACCESS_FINE_LOCATION) to
                "Su questa versione di Android, per cercare i dispositivi Bluetooth vicini serve il permesso di posizione. " +
                "L'app non usa la posizione e non manda niente in rete."
        }
        chiediPermessi(tutti, spiegazione) { if (concesso(permesso)) poi() else negato(negato()) }
    }

    fun concesso(p: String) = ContextCompat.checkSelfPermission(contesto, p) == PackageManager.PERMISSION_GRANTED

    fun negato(): String = if (Build.VERSION.SDK_INT >= 31) {
        "Permesso negato: senza «Dispositivi nelle vicinanze» l'app non può usare il Bluetooth. Puoi concederlo nelle impostazioni dell'app."
    } else {
        "Permesso negato: su questa versione di Android la ricerca Bluetooth richiede il permesso di posizione. Puoi concederlo nelle impostazioni dell'app."
    }
}
