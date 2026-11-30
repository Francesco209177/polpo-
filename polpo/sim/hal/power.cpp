// Polpo — simulatore: sonno e riavvio (al posto di src/hal/power.cpp). Niente si spegne davvero: chi ospita riceve un
// evento (polpo.sonno con "modo" leggero o profondo, polpo.risveglio, polpo.riavvio) e lo schermo resta nero finché
// non si preme il G0 simulato (sim_g0, «tasto g0» nei copioni), che arriva al firmware come un normale tasto.
#include "hal/power.h"

#include <M5Cardputer.h>

#include "nucleo.h"

namespace power {

bool light_sleep() {
    M5Cardputer.Display.setBrightness(0);
    sim::evento("{\"tipo\":\"polpo.sonno\",\"modo\":\"leggero\",\"risveglio\":\"G0\"}");
    return false;  // il risveglio arriverà con il prossimo G0
}

void deep_sleep() {
    M5Cardputer.Display.setBrightness(0);
    sim::evento("{\"tipo\":\"polpo.sonno\",\"modo\":\"profondo\",\"risveglio\":\"G0\"}");
}

void restart() { sim::evento("{\"tipo\":\"polpo.riavvio\"}"); }

void woke_up() { sim::evento("{\"tipo\":\"polpo.risveglio\"}"); }

}  // namespace power
