// Polpo — «Prova sul vero»: una prova guidata del Cardputer, passo per passo, per chi lo usa la prima volta o vuole
// aiutare il progetto. Alla fine salva un rapporto sulla microSD (/polpo/logs/prova-NNNN.json) che Polpo Studio sa
// leggere. Ogni passo: Invio = va, Canc = non va, Tab = salta, ` = interrompi. I passi automatici decidono da soli
// (Canc li segna comunque «non va»). La parte pura (passi e rapporto) è in polpo_core/src/polpo/prova/.
#include <Arduino.h>
#include <M5Cardputer.h>
#include <WiFi.h>

#include <algorithm>
#include <cstdio>
#include <set>
#include <string>

#include "apps/apps.h"
#include "core/gfx.h"
#include "core/settings.h"
#include "core/sound.h"
#include "core/storage.h"
#include "core/widgets.h"
#include "hal/ble.h"
#include "hal/grove.h"
#include "hal/ir.h"
#include "hal/net.h"
#include "polpo/ir/ir_codec.h"
#include "polpo/prova/rapporto.h"

#ifndef POLPO_VERSION
#define POLPO_VERSION "dev"
#endif
#ifndef POLPO_GIT
#define POLPO_GIT "nogit"
#endif

namespace {

using polpo::prova::Esito;
using polpo::prova::kNumPassi;
using polpo::prova::kPassi;

const char* nome_scheda() {
    switch (M5.getBoard()) {
        case m5::board_t::board_M5Cardputer: return "Cardputer v1.x";
        case m5::board_t::board_M5CardputerADV: return "Cardputer Adv";
        default: return "sconosciuta";
    }
}

constexpr uint32_t kDurataStress = 60000;  // la prova di durata: un minuto
constexpr size_t kByteSd = 32 * 1024;       // file di prova sulla microSD

class ProvaScreen : public Screen {
public:
    ProvaScreen()
        : rapporto_(POLPO_VERSION, POLPO_GIT, nome_scheda(), settings::get().boots) {}

    void on_enter() override {
        inizio_ = millis();
        avvia_passo(0);
    }
    void on_exit() override { spegni_tutto(); }

    uint32_t redraw_interval_ms() const override {
        if (finito_) return 0;
        return (id_is("durata") || id_is("infrarossi") || id_is("suono") || in_corso_) ? 100 : 0;
    }

    void tick(uint32_t now) override {
        if (finito_) return;
        if (id_is("suono")) tick_suono(now);
        else if (id_is("infrarossi")) tick_ir(now);
        else if (id_is("wifi")) tick_wifi(now);
        else if (id_is("bluetooth")) tick_ble(now);
        else if (id_is("durata")) tick_durata(now);
    }

    // Durante la prova della tastiera ogni tasto conta: niente scorciatoie globali (Fn + Tab, Fn + `).
    bool global_keys() const override { return finito_ || !id_is("tastiera") || domanda_; }

    void on_event(const InputEvent& ev) override {
        if (finito_) {
            if (ev.key == Key::Ok || ev.key == Key::Back) nav.pop();
            return;
        }
        if (id_is("tastiera") && !domanda_) {
            if (ev.key == Key::Back && ev.ch == 0) {  // solo il tasto laterale G0 chiude la raccolta
                domanda_ = true;
                rapporto_.dati(idx_)["tasti_diversi"] = static_cast<int>(tasti_.size());
            } else {
                tasti_.insert(chiave(ev));
                ultimo_ = descrivi(ev);
            }
            invalidate();
            return;
        }
        switch (ev.key) {
            case Key::Ok:
                if (in_corso_) return;  // un passo automatico non è ancora finito
                if (rapporto_.esito(idx_) == Esito::DaFare) segna(Esito::Va);
                prossimo();
                break;
            case Key::Backspace:
                if (in_corso_) return;
                segna(Esito::NonVa);
                prossimo();
                break;
            case Key::Tab:
                spegni_tutto();
                in_corso_ = false;
                segna(Esito::Saltato);
                prossimo();
                break;
            case Key::Back:
                ask_confirm("Interrompere?", "Il rapporto con i passi fatti fin qui viene salvato sulla microSD.",
                            [this](bool si) {
                                if (!si) return;
                                spegni_tutto();
                                in_corso_ = false;
                                termina();
                            });
                break;
            case Key::Char:
                if (ev.ch == 'r' && id_is("suono")) avvia_suono();
                if (ev.ch == 'r' && id_is("infrarossi")) avvia_ir();
                break;
            default: break;
        }
        invalidate();
    }

    void draw() override {
        if (finito_) return draw_fine();
        const auto& p = kPassi[idx_];
        char t[48];
        std::snprintf(t, sizeof t, "Prova %u/%u · %s", static_cast<unsigned>(idx_ + 1),
                      static_cast<unsigned>(kNumPassi), p.titolo);
        ui::header(t, ui::kAccent2);
        if (id_is("schermo")) return draw_schermo();
        int y = ui::kContentY + 4;
        y += 14 * ui::wrap(6, y, ui::kW - 12, p.istruzioni, ui::kFg, 14, 3);
        y += 4;
        if (id_is("tastiera")) {
            ui::text(6, y, "Tasti diversi letti: " + std::to_string(tasti_.size()), ui::kAccent);
            ui::text(6, y + 16, ultimo_.empty() ? "-" : ultimo_, ui::kDim);
            if (domanda_) ui::text(6, y + 34, "Tutti i tasti hanno risposto?", ui::kWarn);
        } else if (id_is("durata") && in_corso_) {
            const uint32_t passati = millis() - t_passo_;
            ui::progress(6, y + 4, ui::kW - 12, 10, static_cast<float>(passati) / kDurataStress, ui::kAccent2);
            ui::text(6, y + 20, std::to_string((kDurataStress - std::min(passati, kDurataStress)) / 1000) + " s", ui::kDim);
        } else if (in_corso_) {
            ui::text(6, y, "In corso…", ui::kWarn);
        }
        if (!esito_testo_.empty()) {
            const Esito e = rapporto_.esito(idx_);
            ui::wrap(6, ui::kH - ui::kFooterH - 30, ui::kW - 12, esito_testo_,
                     e == Esito::NonVa ? ui::kErr : ui::kOk, 13, 2);
        }
        if (id_is("tastiera") && !domanda_) ui::footer("tasto laterale G0: fatto");
        else if (in_corso_) ui::footer("Tab salta · ` interrompi");
        else if (kPassi[idx_].automatico) ui::footer("Invio avanti · Canc non va · Tab salta");
        else ui::footer("Invio va · Canc non va · Tab salta");
    }

private:
    bool id_is(const char* id) const { return std::string(kPassi[idx_].id) == id; }

    static std::string chiave(const InputEvent& ev) {
        return std::to_string(static_cast<int>(ev.key)) + ":" + std::to_string(static_cast<int>(ev.ch));
    }
    static std::string descrivi(const InputEvent& ev) {
        switch (ev.key) {
            case Key::Up: return "Su";
            case Key::Down: return "Giù";
            case Key::Left: return "Sinistra";
            case Key::Right: return "Destra";
            case Key::Ok: return "Invio";
            case Key::Back: return "Esc";
            case Key::Backspace: return "Cancella";
            case Key::Tab: return "Tab";
            default: break;
        }
        return ev.ch ? std::string("'") + ev.ch + "'" : "?";
    }

    void segna(Esito e) { rapporto_.segna(idx_, e, millis() - t_passo_); }

    void esito_auto(bool va, const std::string& testo) {
        in_corso_ = false;
        rapporto_.segna(idx_, va ? Esito::Va : Esito::NonVa, millis() - t_passo_);
        esito_testo_ = testo;
        if (va) sound::ok();
        else sound::error();
        invalidate();
    }

    void prossimo() {
        if (idx_ + 1 >= kNumPassi) return termina();
        avvia_passo(idx_ + 1);
    }

    void avvia_passo(size_t i) {
        idx_ = i;
        t_passo_ = millis();
        esito_testo_.clear();
        in_corso_ = false;
        domanda_ = false;
        if (id_is("suono")) avvia_suono();
        else if (id_is("batteria")) passo_batteria();
        else if (id_is("microsd")) passo_microsd();
        else if (id_is("memoria")) passo_memoria();
        else if (id_is("wifi")) avvia_wifi();
        else if (id_is("bluetooth")) avvia_ble();
        else if (id_is("infrarossi")) avvia_ir();
        else if (id_is("grove")) passo_grove();
        else if (id_is("durata")) avvia_durata();
        invalidate();
    }

    // ---- schermo ----
    void draw_schermo() {
        static const uint16_t colori[8] = {ui::rgb(255, 0, 0), ui::rgb(0, 255, 0),   ui::rgb(0, 0, 255),
                                           ui::rgb(255, 255, 0), ui::rgb(0, 255, 255), ui::rgb(255, 0, 255),
                                           ui::rgb(255, 255, 255), ui::rgb(0, 0, 0)};
        const int y0 = ui::kContentY, h = ui::kContentH - 30, w = ui::kW / 8;
        for (int i = 0; i < 8; ++i) ui::c().fillRect(i * w, y0, w, h, colori[i]);
        ui::wrap(6, y0 + h + 2, ui::kW - 12, kPassi[idx_].istruzioni, ui::kFg, 13, 2);
        ui::footer("Invio va · Canc non va · Tab salta");
        ui::c().drawRect(0, 0, ui::kW, ui::kH, ui::rgb(255, 255, 255));  // il bordo dei 240×135 pixel
    }

    // ---- suono: tre note, anche con i suoni spenti nelle impostazioni ----
    void avvia_suono() {
        nota_ = 0;
        t_nota_ = millis();
    }
    void tick_suono(uint32_t now) {
        static const float note[3] = {523.25f, 659.25f, 783.99f};
        if (nota_ < 3 && now - t_nota_ >= static_cast<uint32_t>(nota_) * 260) {
            M5Cardputer.Speaker.tone(note[nota_], 200);
            ++nota_;
        }
    }

    // ---- batteria ----
    void passo_batteria() {
        const int livello = ui::battery_level();
        const bool carica = ui::battery_charging();
        rapporto_.dati(idx_)["livello"] = livello;
        rapporto_.dati(idx_)["in_carica"] = carica;
        const bool va = livello >= 0 && livello <= 100;
        esito_auto(va, va ? "Batteria al " + std::to_string(livello) + "%" + (carica ? ", in carica." : ".")
                          : std::string("Il livello della batteria non si legge."));
    }

    // ---- microSD: scrive, rilegge e cancella 32 KB ----
    void passo_microsd() {
        auto d = rapporto_.dati(idx_);
        if (!storage::ok() && !storage::retry()) {
            d["presente"] = false;
            return esito_auto(false, "microSD non trovata (FAT32, inserita fino in fondo?).");
        }
        d["presente"] = true;
        d["totale_mb"] = static_cast<uint32_t>(storage::total_bytes() / (1024 * 1024));
        std::string dati(kByteSd, ' ');
        for (size_t i = 0; i < dati.size(); ++i) dati[i] = static_cast<char>('A' + (i * 7 + i / 13) % 26);
        const std::string percorso = storage::join(storage::kLogDir, "prova_sd.tmp");
        const uint32_t t0 = millis();
        const bool scritto = storage::write_text(percorso, dati);
        const uint32_t t1 = millis();
        std::string letto;
        const bool riletto = scritto && storage::read_text(percorso, letto, kByteSd + 16);
        const uint32_t t2 = millis();
        storage::remove(percorso);
        const bool uguale = riletto && letto == dati;
        d["scrittura_ms"] = t1 - t0;
        d["lettura_ms"] = t2 - t1;
        if (t1 > t0) d["scrittura_kbs"] = static_cast<uint32_t>(kByteSd * 1000ULL / 1024 / (t1 - t0));
        if (t2 > t1) d["lettura_kbs"] = static_cast<uint32_t>(kByteSd * 1000ULL / 1024 / (t2 - t1));
        d["uguale"] = uguale;
        esito_auto(uguale, uguale ? "Scritti e riletti 32 KB senza errori." : "I dati riletti sono diversi o mancano.");
    }

    // ---- memoria ----
    void passo_memoria() {
        const uint32_t libera = ESP.getFreeHeap(), blocco = ESP.getMaxAllocHeap();
        auto d = rapporto_.dati(idx_);
        d["libera_kb"] = libera / 1024;
        d["blocco_max_kb"] = blocco / 1024;
        const bool va = libera >= 40 * 1024 && blocco >= 16 * 1024;
        esito_auto(va, std::to_string(libera / 1024) + " KB liberi, blocco più grande " +
                           std::to_string(blocco / 1024) + " KB.");
    }

    // ---- Wi-Fi: solo una scansione ----
    void avvia_wifi() {
        in_corso_ = true;
        net::scan_radio_on();  // se il Polpo è collegato a una rete, la scansione non la stacca
        WiFi.scanNetworks(true, true);
    }
    void tick_wifi(uint32_t now) {
        if (!in_corso_) return;
        const int16_t n = WiFi.scanComplete();
        if (n == WIFI_SCAN_RUNNING && now - t_passo_ < 12000) return;
        WiFi.scanDelete();
        net::scan_radio_off();
        rapporto_.dati(idx_)["reti"] = n < 0 ? 0 : n;
        if (n < 0) return esito_auto(false, "La scansione Wi-Fi non è riuscita.");
        esito_auto(true, n == 0 ? "Nessuna rete: va bene se intorno non ce ne sono."
                                : std::to_string(n) + " reti trovate.");
    }

    // ---- Bluetooth: solo una scansione ----
    void avvia_ble() {
        in_corso_ = ble::scan_start(4000);
        if (!in_corso_) esito_auto(false, "Il Bluetooth non è partito.");
    }
    void tick_ble(uint32_t now) {
        if (!in_corso_ || (ble::scanning() && now - t_passo_ < 8000)) return;
        const size_t n = ble::scan_results().size();
        ble::end();
        rapporto_.dati(idx_)["dispositivi"] = static_cast<uint32_t>(n);
        esito_auto(true, n == 0 ? "Nessun dispositivo: va bene se intorno non ce ne sono."
                                : std::to_string(n) + " dispositivi trovati.");
    }

    // ---- infrarossi: un segnale innocuo per 5 s ----
    void avvia_ir() {
        ir_attivo_ = true;
        t_ir_ = millis();
        t_ultimo_ir_ = 0;
    }
    void tick_ir(uint32_t now) {
        if (!ir_attivo_) return;
        if (now - t_ir_ >= 5000) {
            ir_attivo_ = false;
            ir::tx_end();
            invalidate();
            return;
        }
        if (now - t_ultimo_ir_ < 60) return;
        t_ultimo_ir_ = now;
        polpo::IrSignal s;
        s.protocol = polpo::IrProtocol::NEC;
        s.address = 0xEE;
        s.command = 0xEE;
        if (ir::send(s)) ++segnali_ir_;
        rapporto_.dati(idx_)["segnali"] = segnali_ir_;
    }

    // ---- Grove: solo informazioni ----
    void passo_grove() {
        const auto trovati = grove::i2c_scan();
        grove::release();
        JsonArray a = rapporto_.dati(idx_)["indirizzi"].to<JsonArray>();
        std::string testo;
        for (uint8_t x : trovati) {
            char b[40];
            std::snprintf(b, sizeof b, "0x%02X", x);
            a.add(b);
            testo += std::string(testo.empty() ? "" : ", ") + b;
            const char* nome = grove::i2c_device_name(x);
            if (nome && *nome) testo += std::string(" ") + nome;
        }
        esito_auto(true, trovati.empty() ? "Nessun modulo I2C collegato." : "Trovati: " + testo);
    }

    // ---- durata: un minuto di lavoro, guardando le pause e la memoria ----
    void avvia_durata() {
        in_corso_ = true;
        ultimo_tick_ = millis();
        pausa_max_ = 0;
        heap_min_ = ESP.getFreeHeap();
        heap_inizio_ = heap_min_;
    }
    void tick_durata(uint32_t now) {
        if (!in_corso_) return;
        pausa_max_ = std::max(pausa_max_, now - ultimo_tick_);
        ultimo_tick_ = now;
        heap_min_ = std::min<uint32_t>(heap_min_, ESP.getFreeHeap());
        if (now - t_passo_ < kDurataStress) return;
        auto d = rapporto_.dati(idx_);
        d["secondi"] = kDurataStress / 1000;
        d["pausa_max_ms"] = pausa_max_;
        d["memoria_min_kb"] = heap_min_ / 1024;
        d["memoria_persa_kb"] = (heap_inizio_ > heap_min_ ? heap_inizio_ - heap_min_ : 0) / 1024;
        const bool va = pausa_max_ < 300 && heap_inizio_ - std::min(heap_inizio_, heap_min_) < 16 * 1024;
        esito_auto(va, va ? "Un minuto senza blocchi né perdite di memoria."
                          : "Pausa massima " + std::to_string(pausa_max_) + " ms: qualcosa rallenta.");
    }

    void spegni_tutto() {
        if (ir_attivo_) {
            ir_attivo_ = false;
            ir::tx_end();
        }
        if (id_is("wifi") && in_corso_) {
            WiFi.scanDelete();
            net::scan_radio_off();
        }
        if (id_is("bluetooth") && in_corso_) ble::end();
    }

    // ---- fine: rapporto sulla microSD ----
    void termina() {
        finito_ = true;
        const uint32_t secondi = (millis() - inizio_) / 1000;
        const std::string testo = rapporto_.json(secondi);
        if (storage::ok() || storage::retry()) {
            storage::mkdirs(storage::kLogDir);
            percorso_ = storage::join(storage::kLogDir, rapporto_.nome_file());
            salvato_ = storage::write_text(percorso_, testo);
        }
        invalidate();
    }

    void draw_fine() {
        ui::header("Prova sul vero: fatto", ui::kAccent2);
        const auto r = rapporto_.riassunto();
        char b[96];
        std::snprintf(b, sizeof b, "%d va · %d non va · %d saltati", r.va, r.non_va, r.saltati);
        int y = ui::kContentY + 6;
        ui::text(6, y, b, r.non_va ? ui::kWarn : ui::kOk);
        y += 18;
        const std::string dove = salvato_ ? "Rapporto salvato in " + percorso_ +
                                                ". Aprilo con Polpo Studio (modulo Polpo) e mandalo al progetto."
                                          : std::string("microSD assente: il rapporto non è stato salvato. "
                                                        "Annota i risultati.");
        ui::wrap(6, y, ui::kW - 12, dove, ui::kFg, 13, 5);
        ui::footer("Invio o ` per uscire");
    }

    polpo::prova::Rapporto rapporto_;
    size_t idx_ = 0;
    uint32_t inizio_ = 0, t_passo_ = 0;
    bool in_corso_ = false, domanda_ = false, finito_ = false, salvato_ = false;
    std::string esito_testo_, percorso_;
    std::set<std::string> tasti_;
    std::string ultimo_;
    int nota_ = 3;
    uint32_t t_nota_ = 0;
    bool ir_attivo_ = false;
    uint32_t t_ir_ = 0, t_ultimo_ir_ = 0, segnali_ir_ = 0;
    uint32_t ultimo_tick_ = 0, pausa_max_ = 0, heap_min_ = 0, heap_inizio_ = 0;
};

}  // namespace

void open_prova_app() {
    ask_confirm("Prova sul vero",
                "Undici passi, circa tre minuti: schermo, tasti, suono, batteria, microSD, memoria, Wi-Fi, "
                "Bluetooth, infrarossi, porta Grove e un minuto di durata. Cominciamo?",
                [](bool si) {
                    if (si) open<ProvaScreen>();
                });
}
