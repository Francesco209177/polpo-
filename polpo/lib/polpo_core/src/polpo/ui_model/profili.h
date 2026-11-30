// Polpo — le app della Home: profili (quali app si vedono) e l'ultima app usata (per Fn + Tab).
//
// Profili (Impostazioni › Profilo della Home, o ui.profile da Polpo Link):
//   tutto  tutte le app
//   radio  Infrarossi, Radio 433 MHz, NFC, GPIO e I2C, Script
//   rete   BadUSB, Bluetooth, Wi-Fi, Rete
//   casa   Infrarossi, Radio 433 MHz, Rete, Script
// File, Diagnostica, Impostazioni e Info ci sono sempre. L'ordine della Home non cambia: il profilo nasconde e basta.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace polpo {

enum class HomeApp : uint8_t {
    Infrarossi,
    Radio433,
    Nfc,
    BadUsb,
    Bluetooth,
    Wifi,
    Rete,
    Gpio,
    Script,
    File,
    Diagnostica,
    Impostazioni,
    Info,
    Count
};

enum class Profile : uint8_t { Tutto = 0, Radio = 1, Rete = 2, Casa = 3 };
constexpr uint8_t kProfileCount = 4;

const char* profile_name(Profile p);   // "tutto", "radio", "rete", "casa" (come nel protocollo)
const char* profile_title(Profile p);  // "Tutto", "Radio", "Rete", "Casa" (per lo schermo)
bool profile_from_name(const std::string& name, Profile& out);
Profile profile_from_index(uint8_t i);  // valori fuori misura: Tutto

bool profile_shows(Profile p, HomeApp app);
std::vector<HomeApp> home_apps(Profile p);  // nell'ordine della Home

// L'app aperta dalla Home adesso e quella usata prima (come «alt-tab»).
class RecentApps {
public:
    void opened(HomeApp app);  // aperta dalla Home (o con Fn + Tab)
    void closed();             // si è tornati alla Home
    // L'app da aprire con Fn + Tab: con un'app aperta, quella di prima; dalla Home, l'ultima usata.
    bool target(HomeApp& out) const;
    bool is_open() const { return open_; }

private:
    int8_t current_ = -1, previous_ = -1;
    bool open_ = false;
};

}  // namespace polpo
