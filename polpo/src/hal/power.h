// Polpo — sonno e riavvio (menu di accensione, Fn + `). Il risveglio è sempre il tasto laterale G0 (GPIO0, uguale
// sul Cardputer v1.x e sull'Adv). Chi chiama spegne prima le radio e chiude le app.
//
// Nel simulatore questo file è sostituito da sim/hal/power.cpp: niente sonno vero, solo eventi per chi ospita
// (polpo.sonno, polpo.risveglio, polpo.riavvio) e il G0 simulato per svegliarsi.
#pragma once

namespace power {

// Sonno leggero fino a G0: schermo spento, processore fermo, memoria conservata. Sul Cardputer ritorna al risveglio
// (true). Nel simulatore ritorna subito (false): il sonno finisce con il prossimo G0, che arriva come un tasto.
bool light_sleep();
// Sonno profondo: tutto spento tranne il risveglio con G0, che fa ripartire il Polpo da capo. Sul Cardputer non
// ritorna; nel simulatore sì (il G0 seguente fa da risveglio, senza ripartire da capo).
void deep_sleep();
// Riavvio. Sul Cardputer non ritorna; nel simulatore registra l'evento e ritorna.
void restart();
// Il Polpo si è appena svegliato (solo il simulatore lo racconta).
void woke_up();

}  // namespace power
