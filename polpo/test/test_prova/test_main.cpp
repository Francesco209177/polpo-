// Prove della parte pura di «Prova sul vero»: passi, esiti, riassunto e rapporto JSON.
#include <ArduinoJson.h>
#include <unity.h>

#include <cstdlib>
#include <cstring>
#include <fstream>
#include <set>
#include <sstream>
#include <string>

#include "polpo/prova/rapporto.h"

using namespace polpo::prova;

void setUp() {}
void tearDown() {}

static void test_passi_unici_e_trovabili() {
    std::set<std::string> visti;
    for (size_t i = 0; i < kNumPassi; ++i) {
        TEST_ASSERT_TRUE(visti.insert(kPassi[i].id).second);
        TEST_ASSERT_EQUAL(i, indice(kPassi[i].id));
        TEST_ASSERT_TRUE(std::strlen(kPassi[i].titolo) > 0);
        TEST_ASSERT_TRUE(std::strlen(kPassi[i].istruzioni) > 0);
    }
    TEST_ASSERT_EQUAL(kNumPassi, indice("non-esiste"));
}

static void test_riassunto() {
    Rapporto r("0.6.0", "abc1234", "Cardputer Adv", 7);
    TEST_ASSERT_FALSE(r.completo());
    TEST_ASSERT_EQUAL(static_cast<int>(kNumPassi), r.riassunto().da_fare);
    r.segna(indice("schermo"), Esito::Va);
    r.segna(indice("tastiera"), Esito::NonVa);
    r.segna(indice("suono"), Esito::Saltato);
    r.segna(indice("suono"), Esito::Va);  // rifatto: vale l'ultimo esito
    const Riassunto s = r.riassunto();
    TEST_ASSERT_EQUAL(2, s.va);
    TEST_ASSERT_EQUAL(1, s.non_va);
    TEST_ASSERT_EQUAL(0, s.saltati);
    TEST_ASSERT_EQUAL(static_cast<int>(kNumPassi) - 3, s.da_fare);
    r.segna(kNumPassi, Esito::Va);  // fuori dai limiti: ignorato
    TEST_ASSERT_EQUAL(2, r.riassunto().va);
}

static void test_json() {
    Rapporto r("0.6.0", "abc1234", "Cardputer Adv", 12345);
    const size_t sd = indice("microsd");
    r.segna(sd, Esito::Va, 840);
    r.dati(sd)["scrittura_kbs"] = 410;
    r.dati(sd)["lettura_kbs"] = 980;
    r.nota(indice("tastiera"), "il tasto Q non risponde");
    r.segna(indice("tastiera"), Esito::NonVa);
    const std::string testo = r.json(75);
    JsonDocument doc;
    TEST_ASSERT_TRUE(deserializeJson(doc, testo) == DeserializationError::Ok);
    TEST_ASSERT_EQUAL_STRING("polpo-prova", doc["tipo"]);
    TEST_ASSERT_EQUAL(kVersioneRapporto, doc["versione"].as<int>());
    TEST_ASSERT_EQUAL_STRING("0.6.0", doc["firmware"]);
    TEST_ASSERT_EQUAL_STRING("Cardputer Adv", doc["scheda"]);
    TEST_ASSERT_EQUAL(12345, doc["avvio"].as<int>());
    TEST_ASSERT_EQUAL(75, doc["durata_s"].as<int>());
    TEST_ASSERT_EQUAL(1, doc["riassunto"]["va"].as<int>());
    TEST_ASSERT_EQUAL(1, doc["riassunto"]["non_va"].as<int>());
    JsonArray passi = doc["passi"];
    TEST_ASSERT_EQUAL(kNumPassi, passi.size());
    JsonObject p = passi[sd];
    TEST_ASSERT_EQUAL_STRING("microsd", p["id"]);
    TEST_ASSERT_EQUAL_STRING("va", p["esito"]);
    TEST_ASSERT_TRUE(p["automatico"].as<bool>());
    TEST_ASSERT_EQUAL(840, p["durata_ms"].as<int>());
    TEST_ASSERT_EQUAL(410, p["dati"]["scrittura_kbs"].as<int>());
    JsonObject t = passi[indice("tastiera")];
    TEST_ASSERT_EQUAL_STRING("non_va", t["esito"]);
    TEST_ASSERT_EQUAL_STRING("il tasto Q non risponde", t["nota"]);
    TEST_ASSERT_TRUE(t["dati"].is<JsonObject>());
    TEST_ASSERT_EQUAL_STRING("da_fare", passi[indice("durata")]["esito"]);
    TEST_ASSERT_EQUAL('\n', testo.back());
    // stesso rapporto, stesso testo
    TEST_ASSERT_EQUAL_STRING(testo.c_str(), r.json(75).c_str());
}

static void test_nome_file() {
    TEST_ASSERT_EQUAL_STRING("prova-0007.json", Rapporto("x", "y", "z", 7).nome_file().c_str());
    TEST_ASSERT_EQUAL_STRING("prova-2345.json", Rapporto("x", "y", "z", 12345).nome_file().c_str());
}

// Il rapporto d'esempio condiviso con Polpo Studio (PC e telefono): polpo/test/golden/prova_rapporto.json.
// Per rigenerarlo dopo una modifica voluta:  POLPO_AGGIORNA=1 pio test -e native -f test_prova
static Rapporto esempio() {
    Rapporto r("0.6.0", "abc1234", "Cardputer Adv", 42);
    r.segna(indice("schermo"), Esito::Va, 5200);
    r.segna(indice("tastiera"), Esito::NonVa, 61000);
    r.dati(indice("tastiera"))["tasti_diversi"] = 55;
    r.nota(indice("tastiera"), "il tasto | non risponde");
    r.segna(indice("suono"), Esito::Va, 3100);
    r.segna(indice("batteria"), Esito::Va, 2);
    r.dati(indice("batteria"))["livello"] = 82;
    r.dati(indice("batteria"))["in_carica"] = false;
    const size_t sd = indice("microsd");
    r.segna(sd, Esito::Va, 310);
    auto d = r.dati(sd);
    d["presente"] = true;
    d["totale_mb"] = 7629;
    d["scrittura_ms"] = 180;
    d["lettura_ms"] = 95;
    d["scrittura_kbs"] = 177;
    d["lettura_kbs"] = 336;
    d["uguale"] = true;
    r.segna(indice("memoria"), Esito::Va, 1);
    r.dati(indice("memoria"))["libera_kb"] = 182;
    r.dati(indice("memoria"))["blocco_max_kb"] = 107;
    r.segna(indice("wifi"), Esito::Va, 2400);
    r.dati(indice("wifi"))["reti"] = 6;
    r.segna(indice("bluetooth"), Esito::Saltato, 900);
    r.segna(indice("infrarossi"), Esito::Va, 7000);
    r.dati(indice("infrarossi"))["segnali"] = 83;
    r.segna(indice("grove"), Esito::Va, 40);
    JsonArray a = r.dati(indice("grove"))["indirizzi"].to<JsonArray>();
    a.add("0x28");
    return r;  // la prova di durata resta da fare
}

static void test_golden() {
    const std::string testo = esempio().json(190);
    const char* percorsi[] = {"test/golden/prova_rapporto.json", "../test/golden/prova_rapporto.json"};
    if (std::getenv("POLPO_AGGIORNA")) {
        std::ofstream(percorsi[0]) << testo;
        return;
    }
    std::string atteso;
    for (const char* p : percorsi) {
        std::ifstream f(p);
        if (!f) continue;
        std::stringstream ss;
        ss << f.rdbuf();
        atteso = ss.str();
        break;
    }
    TEST_ASSERT_TRUE_MESSAGE(!atteso.empty(), "file golden non trovato");
    TEST_ASSERT_EQUAL_STRING(atteso.c_str(), testo.c_str());
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_passi_unici_e_trovabili);
    RUN_TEST(test_riassunto);
    RUN_TEST(test_json);
    RUN_TEST(test_nome_file);
    RUN_TEST(test_golden);
    return UNITY_END();
}
