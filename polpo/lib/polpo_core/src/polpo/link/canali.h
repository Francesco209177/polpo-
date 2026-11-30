// Polpo Link su due canali: il cavo USB e il Bluetooth LE (dalla 0.6.0). Parte pura e testabile:
// chi ha la sessione e cosa si risponde a chi, la finestra di abbinamento Bluetooth, la coda delle notifiche.
// Il contratto è in studio/docs/PROTOCOLLO_POLPO_LINK.md, «Polpo Link via Bluetooth».
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

#include "polpo/link/link_proto.h"

namespace polpo {
namespace link {

enum class Channel : uint8_t { None, Usb, Ble };

// Il valore di "via" in info: "usb" o "ble" ("" per nessun canale).
const char* channel_name(Channel c);

// Una sola sessione alla volta, legata al canale che l'ha aperta. Sull'altro canale funziona solo ping: un suo
// hello riceve busy finché la sessione è aperta, gli altri comandi not_connected.
class Session {
public:
    bool active() const { return owner_ != Channel::None; }
    Channel owner() const { return owner_; }
    bool owned_by(Channel c) const { return c != Channel::None && c == owner_; }
    // Come preprocess(), per una riga arrivata dal canale `from`.
    std::string preprocess(const std::string& line, Channel from, bool busy, Request& out) const;
    void open(Channel c) { owner_ = c; }
    void close() { owner_ = Channel::None; }
    // Il canale `c` è caduto (Bluetooth scollegato): true se aveva la sessione, che allora è chiusa.
    bool channel_lost(Channel c);

private:
    Channel owner_ = Channel::None;
};

// La finestra di abbinamento Bluetooth: si apre da Impostazioni › Polpo via Bluetooth › Abbina un dispositivo e
// dura 60 s. Mentre un codice è sullo schermo resta aperta almeno altri 30 s (il tempo che il Bluetooth concede
// per scriverlo). Un abbinamento riuscito la chiude; uno fallito no: si può riprovare dal telefono.
class PairingWindow {
public:
    static constexpr uint32_t kOpenMs = 60000;
    static constexpr uint32_t kCodeMs = 30000;
    enum class State : uint8_t { Closed, Waiting, Code, Failed, Paired, Expired };

    void open(uint32_t now);
    void close();                      // si lascia la schermata
    void tick(uint32_t now);           // scadenza
    bool accepts(uint32_t now) const;  // un abbinamento può cominciare (o finire) adesso
    void code_shown(uint32_t code, uint32_t now);
    void finished(bool ok, uint32_t now);
    State state() const { return state_; }
    uint32_t code() const { return code_; }
    uint32_t seconds_left(uint32_t now) const;

private:
    bool open_state() const { return state_ == State::Waiting || state_ == State::Code || state_ == State::Failed; }
    State state_ = State::Closed;
    uint32_t deadline_ = 0, code_ = 0;
};

// Il codice di abbinamento come va mostrato: sei cifre, con gli zeri davanti.
std::string format_passkey(uint32_t code);

// Un dispositivo collegato via Bluetooth ma non cifrato con un legame salvato (e autenticato) viene scollegato dopo
// questo tempo, a meno che la finestra di abbinamento sia aperta: così nessuno occupa il Polpo senza codice.
constexpr uint32_t kUnsecuredGraceMs = 10000;
bool keep_unsecured(uint32_t connected_at, uint32_t now, bool pairing_open);

// MTU (Maximum Transmission Unit) del Bluetooth: il Polpo chiede 247; il minimo è 23.
constexpr uint16_t kMinMtu = 23;
constexpr uint16_t kWantedMtu = 247;
// Byte di riga in un pezzo (una scrittura o una notifica): MTU − 3.
size_t chunk_size(uint16_t mtu);

// Le righe in uscita sul Bluetooth: in coda come byte (ognuna con il suo \n) e spedite a pezzi di al massimo
// MTU − 3 byte, uno per notifica. La coda ha un limite: chi non legge non deve finire la memoria del Polpo.
class ChunkQueue {
public:
    static constexpr size_t kDefaultLimit = 16 * 1024;
    explicit ChunkQueue(size_t limit = kDefaultLimit) : limit_(limit) {}
    bool push_line(const std::string& line);  // false: oltre il limite, la riga non entra
    size_t size() const { return buf_.size() - head_; }
    bool empty() const { return size() == 0; }
    // Il prossimo pezzo, senza toglierlo: al massimo chunk_size(mtu) byte (0 se la coda è vuota).
    size_t peek(uint16_t mtu, const uint8_t** data) const;
    void pop(size_t n);  // dopo che il pezzo è partito
    void clear();

private:
    std::string buf_;
    size_t head_ = 0;
    size_t limit_;
};

}  // namespace link
}  // namespace polpo
