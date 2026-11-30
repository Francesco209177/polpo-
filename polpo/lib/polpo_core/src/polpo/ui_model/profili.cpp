#include "polpo/ui_model/profili.h"

namespace polpo {

namespace {

const char* const kNames[kProfileCount] = {"tutto", "radio", "rete", "casa"};
const char* const kTitles[kProfileCount] = {"Tutto", "Radio", "Rete", "Casa"};

}  // namespace

const char* profile_name(Profile p) { return kNames[static_cast<uint8_t>(p) < kProfileCount ? static_cast<uint8_t>(p) : 0]; }
const char* profile_title(Profile p) { return kTitles[static_cast<uint8_t>(p) < kProfileCount ? static_cast<uint8_t>(p) : 0]; }

bool profile_from_name(const std::string& name, Profile& out) {
    for (uint8_t i = 0; i < kProfileCount; ++i)
        if (name == kNames[i]) {
            out = static_cast<Profile>(i);
            return true;
        }
    return false;
}

Profile profile_from_index(uint8_t i) { return i < kProfileCount ? static_cast<Profile>(i) : Profile::Tutto; }

bool profile_shows(Profile p, HomeApp app) {
    switch (app) {
        case HomeApp::File:
        case HomeApp::Diagnostica:
        case HomeApp::Impostazioni:
        case HomeApp::Info: return true;  // sempre
        case HomeApp::Count: return false;
        default: break;
    }
    switch (p) {
        case Profile::Radio:
            return app == HomeApp::Infrarossi || app == HomeApp::Radio433 || app == HomeApp::Nfc || app == HomeApp::Gpio ||
                   app == HomeApp::Script;
        case Profile::Rete:
            return app == HomeApp::BadUsb || app == HomeApp::Bluetooth || app == HomeApp::Wifi || app == HomeApp::Rete;
        case Profile::Casa:
            return app == HomeApp::Infrarossi || app == HomeApp::Radio433 || app == HomeApp::Rete || app == HomeApp::Script;
        default: return true;
    }
}

std::vector<HomeApp> home_apps(Profile p) {
    std::vector<HomeApp> out;
    for (uint8_t i = 0; i < static_cast<uint8_t>(HomeApp::Count); ++i)
        if (profile_shows(p, static_cast<HomeApp>(i))) out.push_back(static_cast<HomeApp>(i));
    return out;
}

void RecentApps::opened(HomeApp app) {
    const int8_t a = static_cast<int8_t>(app);
    if (a < 0 || app >= HomeApp::Count) return;
    if (a != current_) {
        previous_ = current_;
        current_ = a;
    }
    open_ = true;
}

void RecentApps::closed() { open_ = false; }

bool RecentApps::target(HomeApp& out) const {
    const int8_t t = open_ ? previous_ : current_;
    if (t < 0) return false;
    out = static_cast<HomeApp>(t);
    return true;
}

}  // namespace polpo
