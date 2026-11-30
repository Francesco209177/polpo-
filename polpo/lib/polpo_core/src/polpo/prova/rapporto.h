// Polpo — «Prova sul vero»: i passi della prova guidata sul Cardputer e il rapporto da salvare sulla microSD.
// Parte pura: niente hardware. La schermata (src/apps/prova_app.cpp) fa i passi e segna qui gli esiti; il rapporto
// è un file JSON che Polpo Studio sa leggere (polpo/docs/PROVA_SUL_VERO.md).
#pragma once

#include <ArduinoJson.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

namespace polpo::prova {

constexpr int kVersioneRapporto = 1;

enum class Esito : uint8_t { DaFare, Va, NonVa, Saltato };

// Un passo della prova. `automatico`: il Polpo decide da solo (la persona può sempre saltarlo).
struct Passo {
    const char* id;
    const char* titolo;
    const char* istruzioni;
    bool automatico;
};

constexpr size_t kNumPassi = 11;
extern const std::array<Passo, kNumPassi> kPassi;

// L'indice del passo con questo id, oppure kNumPassi.
size_t indice(const char* id);

const char* nome_esito(Esito e);  // "da_fare", "va", "non_va", "saltato"

struct Riassunto {
    int va = 0, non_va = 0, saltati = 0, da_fare = 0;
};

class Rapporto {
public:
    Rapporto(const std::string& firmware, const std::string& commit, const std::string& scheda, uint32_t avvii);

    // Segna l'esito di un passo (sostituisce quello di prima) e i suoi dati misurati.
    void segna(size_t passo, Esito esito, uint32_t durata_ms = 0);
    JsonObject dati(size_t passo);  // dove scrivere i numeri del passo (chiavi in italiano)
    void nota(size_t passo, const std::string& testo);

    Esito esito(size_t passo) const;
    Riassunto riassunto() const;
    bool completo() const { return riassunto().da_fare == 0; }

    // Il rapporto in JSON, sempre con le stesse chiavi nello stesso ordine.
    std::string json(uint32_t durata_totale_s) const;

    // Il nome del file sulla microSD: prova-<avvio a 4 cifre>.json (il Polpo non ha l'orologio).
    std::string nome_file() const;

private:
    std::string firmware_, commit_, scheda_;
    uint32_t avvii_;
    std::array<Esito, kNumPassi> esiti_{};
    std::array<uint32_t, kNumPassi> durate_{};
    std::array<std::string, kNumPassi> note_{};
    JsonDocument dati_;  // un oggetto per passo, per id
};

}  // namespace polpo::prova
