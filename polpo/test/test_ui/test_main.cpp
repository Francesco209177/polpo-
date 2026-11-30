// Test delle app della Home: profili (quali app si vedono) e l'ultima app usata (Fn + Tab).
#include <unity.h>

#include <vector>

#include "polpo/ui_model/profili.h"

using namespace polpo;

void setUp() {}
void tearDown() {}

namespace {

bool has(const std::vector<HomeApp>& v, HomeApp a) {
    for (HomeApp x : v)
        if (x == a) return true;
    return false;
}

const HomeApp kAlways[] = {HomeApp::File, HomeApp::Diagnostica, HomeApp::Impostazioni, HomeApp::Info};

}  // namespace

void test_profile_names() {
    Profile p = Profile::Tutto;
    TEST_ASSERT_TRUE(profile_from_name("radio", p));
    TEST_ASSERT_TRUE(p == Profile::Radio);
    TEST_ASSERT_TRUE(profile_from_name("casa", p));
    TEST_ASSERT_TRUE(p == Profile::Casa);
    TEST_ASSERT_FALSE(profile_from_name("Radio", p));
    TEST_ASSERT_FALSE(profile_from_name("", p));
    for (uint8_t i = 0; i < kProfileCount; ++i) {
        Profile back = Profile::Tutto;
        TEST_ASSERT_TRUE(profile_from_name(profile_name(static_cast<Profile>(i)), back));
        TEST_ASSERT_EQUAL(i, static_cast<uint8_t>(back));
    }
    TEST_ASSERT_EQUAL_STRING("Rete", profile_title(Profile::Rete));
    TEST_ASSERT_TRUE(profile_from_index(9) == Profile::Tutto);
    TEST_ASSERT_TRUE(profile_from_index(3) == Profile::Casa);
}

void test_profile_tables() {
    TEST_ASSERT_EQUAL(static_cast<int>(HomeApp::Count), home_apps(Profile::Tutto).size());
    const auto radio = home_apps(Profile::Radio);
    TEST_ASSERT_EQUAL(9, radio.size());
    TEST_ASSERT_TRUE(has(radio, HomeApp::Infrarossi) && has(radio, HomeApp::Radio433) && has(radio, HomeApp::Nfc) &&
                     has(radio, HomeApp::Gpio) && has(radio, HomeApp::Script));
    TEST_ASSERT_FALSE(has(radio, HomeApp::Wifi) || has(radio, HomeApp::Rete) || has(radio, HomeApp::BadUsb));
    const auto rete = home_apps(Profile::Rete);
    TEST_ASSERT_EQUAL(8, rete.size());
    TEST_ASSERT_TRUE(has(rete, HomeApp::Wifi) && has(rete, HomeApp::Bluetooth) && has(rete, HomeApp::Rete) &&
                     has(rete, HomeApp::BadUsb));
    TEST_ASSERT_FALSE(has(rete, HomeApp::Infrarossi));
    const auto casa = home_apps(Profile::Casa);
    TEST_ASSERT_EQUAL(8, casa.size());
    TEST_ASSERT_TRUE(has(casa, HomeApp::Infrarossi) && has(casa, HomeApp::Radio433) && has(casa, HomeApp::Rete) &&
                     has(casa, HomeApp::Script));
    TEST_ASSERT_FALSE(has(casa, HomeApp::Nfc) || has(casa, HomeApp::Wifi));
    for (uint8_t p = 0; p < kProfileCount; ++p) {
        const auto apps = home_apps(static_cast<Profile>(p));
        for (HomeApp a : kAlways) TEST_ASSERT_TRUE(has(apps, a));
        for (size_t i = 1; i < apps.size(); ++i) TEST_ASSERT_TRUE(apps[i - 1] < apps[i]);  // l'ordine della Home
    }
}

void test_recent_apps() {
    RecentApps r;
    HomeApp t = HomeApp::Info;
    TEST_ASSERT_FALSE(r.target(t));  // appena acceso: niente
    r.opened(HomeApp::Wifi);
    TEST_ASSERT_FALSE(r.target(t));  // una sola app usata: non c'è «quella di prima»
    r.closed();
    TEST_ASSERT_TRUE(r.target(t));   // dalla Home: riapre l'ultima
    TEST_ASSERT_TRUE(t == HomeApp::Wifi);
    r.opened(HomeApp::Rete);
    TEST_ASSERT_TRUE(r.target(t));
    TEST_ASSERT_TRUE(t == HomeApp::Wifi);
    r.opened(t);  // Fn + Tab: si torna al Wi-Fi...
    TEST_ASSERT_TRUE(r.target(t));
    TEST_ASSERT_TRUE(t == HomeApp::Rete);  // ...e di nuovo Fn + Tab porta alla Rete
    r.opened(HomeApp::Wifi);  // riaprire la stessa app non cambia «quella di prima»
    TEST_ASSERT_TRUE(r.target(t));
    TEST_ASSERT_TRUE(t == HomeApp::Rete);
    r.opened(HomeApp::Count);  // valori fuori misura: ignorati
    TEST_ASSERT_TRUE(r.target(t));
    TEST_ASSERT_TRUE(t == HomeApp::Rete);
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_profile_names);
    RUN_TEST(test_profile_tables);
    RUN_TEST(test_recent_apps);
    return UNITY_END();
}
