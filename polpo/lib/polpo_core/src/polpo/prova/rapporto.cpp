#include "polpo/prova/rapporto.h"

#include <cstdio>
#include <cstring>

namespace polpo::prova {

const std::array<Passo, kNumPassi> kPassi = {{
    {"schermo", "Schermo", "Vedi otto strisce di colori diversi e un bordo bianco intero?", false},
    {"tastiera", "Tastiera", "Premi tutti i tasti, uno alla volta. Poi il tasto laterale G0.", false},
    {"suono", "Suono", "Hai sentito tre note dall'altoparlante? (r le ripete)", false},
    {"batteria", "Batteria", "Il Polpo legge il livello della batteria.", true},
    {"microsd", "microSD", "Il Polpo scrive, rilegge e cancella un file di prova.", true},
    {"memoria", "Memoria", "Il Polpo misura la memoria libera.", true},
    {"wifi", "Wi-Fi", "Il Polpo cerca le reti vicine (solo ascolto).", true},
    {"bluetooth", "Bluetooth", "Il Polpo cerca i dispositivi vicini (solo ascolto).", true},
    {"infrarossi", "Infrarossi",
     "Guarda il LED in cima al Polpo con la fotocamera del telefono: lampeggia viola?", false},
    {"grove", "Porta Grove", "Il Polpo cerca i moduli I2C collegati (va bene anche nessuno).", true},
    {"durata", "Prova di durata", "Per un minuto il Polpo lavora da solo: non toccare niente.", true},
}};

size_t indice(const char* id) {
    for (size_t i = 0; i < kNumPassi; ++i)
        if (std::strcmp(kPassi[i].id, id) == 0) return i;
    return kNumPassi;
}

const char* nome_esito(Esito e) {
    switch (e) {
        case Esito::Va: return "va";
        case Esito::NonVa: return "non_va";
        case Esito::Saltato: return "saltato";
        default: return "da_fare";
    }
}

Rapporto::Rapporto(const std::string& firmware, const std::string& commit, const std::string& scheda, uint32_t avvii)
    : firmware_(firmware), commit_(commit), scheda_(scheda), avvii_(avvii) {
    esiti_.fill(Esito::DaFare);
    durate_.fill(0);
    dati_.to<JsonObject>();
}

void Rapporto::segna(size_t passo, Esito esito, uint32_t durata_ms) {
    if (passo >= kNumPassi) return;
    esiti_[passo] = esito;
    durate_[passo] = durata_ms;
}

JsonObject Rapporto::dati(size_t passo) {
    if (passo >= kNumPassi) return JsonObject();
    JsonObject tutti = dati_.as<JsonObject>();
    JsonObject o = tutti[kPassi[passo].id];
    if (o.isNull()) o = tutti[kPassi[passo].id].to<JsonObject>();
    return o;
}

void Rapporto::nota(size_t passo, const std::string& testo) {
    if (passo < kNumPassi) note_[passo] = testo;
}

Esito Rapporto::esito(size_t passo) const { return passo < kNumPassi ? esiti_[passo] : Esito::DaFare; }

Riassunto Rapporto::riassunto() const {
    Riassunto r;
    for (Esito e : esiti_) {
        switch (e) {
            case Esito::Va: ++r.va; break;
            case Esito::NonVa: ++r.non_va; break;
            case Esito::Saltato: ++r.saltati; break;
            default: ++r.da_fare; break;
        }
    }
    return r;
}

std::string Rapporto::json(uint32_t durata_totale_s) const {
    JsonDocument doc;
    doc["tipo"] = "polpo-prova";
    doc["versione"] = kVersioneRapporto;
    doc["firmware"] = firmware_;
    doc["commit"] = commit_;
    doc["scheda"] = scheda_;
    doc["avvio"] = avvii_;
    doc["durata_s"] = durata_totale_s;
    const Riassunto r = riassunto();
    JsonObject ri = doc["riassunto"].to<JsonObject>();
    ri["va"] = r.va;
    ri["non_va"] = r.non_va;
    ri["saltati"] = r.saltati;
    ri["da_fare"] = r.da_fare;
    JsonArray passi = doc["passi"].to<JsonArray>();
    JsonObjectConst tutti = dati_.as<JsonObjectConst>();
    for (size_t i = 0; i < kNumPassi; ++i) {
        JsonObject p = passi.add<JsonObject>();
        p["id"] = kPassi[i].id;
        p["esito"] = nome_esito(esiti_[i]);
        p["automatico"] = kPassi[i].automatico;
        p["durata_ms"] = durate_[i];
        JsonObjectConst d = tutti[kPassi[i].id];
        if (!d.isNull()) p["dati"] = d;
        else p["dati"].to<JsonObject>();
        if (!note_[i].empty()) p["nota"] = note_[i];
    }
    std::string out;
    serializeJsonPretty(doc, out);
    out += "\n";
    return out;
}

std::string Rapporto::nome_file() const {
    char b[32];
    std::snprintf(b, sizeof b, "prova-%04u.json", static_cast<unsigned>(avvii_ % 10000));
    return b;
}

}  // namespace polpo::prova
