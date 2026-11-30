#include "link/porta.h"

#include <Arduino.h>

#include "hal/ble.h"

namespace pclink {
namespace {

using polpo::link::Channel;

// ---------------- cavo USB ----------------

class UsbPort : public Port {
public:
    Channel channel() const override { return Channel::Usb; }
    bool connected() const override { return true; }
    uint32_t connection() const override { return 1; }
    size_t read(uint8_t* out, size_t max) override {
        size_t n = 0;
        while (n < max && Serial.available()) {
            const int ch = Serial.read();
            if (ch < 0) break;
            out[n++] = static_cast<uint8_t>(ch);
        }
        return n;
    }
    bool write_line(const std::string& line) override {
        Serial.write(reinterpret_cast<const uint8_t*>(line.data()), line.size());
        Serial.write('\n');
        return true;  // senza PC in ascolto i byte si perdono dopo 20 ms (setTxTimeoutMs): come prima
    }
};

// ---------------- Bluetooth ----------------
// Le righe in uscita aspettano in una coda (al massimo 16 KB) e partono a pezzi di MTU − 3 byte, una notifica per
// pezzo, quando il dispositivo è abbinato e iscritto alle notifiche; un pezzo che la pila non accetta si riprova al
// giro dopo. Chi non legge e fa traboccare la coda viene scollegato: la sessione finisce come con bye.

class BlePort : public Port {
public:
    Channel channel() const override { return Channel::Ble; }
    bool connected() const override { return st_.secure && !closing_; }
    uint32_t connection() const override { return st_.connection; }
    size_t read(uint8_t* out, size_t max) override {
        const size_t n = ble::link_read(out, max);
        return connected() ? n : 0;  // da un collegamento che sta per chiudersi non si accetta più niente
    }
    bool write_line(const std::string& line) override {
        if (!connected()) return false;
        if (queue_.push_line(line)) return true;
        kick();  // coda piena: il dispositivo non legge
        return false;
    }
    void poll(uint32_t now) override;
    void reset() {
        st_ = ble::link_state();
        queue_.clear();
        closing_ = false;
    }

private:
    void kick() {
        queue_.clear();
        closing_ = true;
        kicked_ = st_.connection;
        ble::link_disconnect();
    }
    ble::LinkState st_;
    polpo::link::ChunkQueue queue_;
    uint32_t connected_at_ = 0;
    uint32_t kicked_ = 0;  // collegamento già scollegato da qui (non si insiste a ogni giro)
    bool closing_ = false;
};

void BlePort::poll(uint32_t now) {
    const ble::LinkState s = ble::link_state();
    if (s.connection != st_.connection || (st_.connected && !s.connected)) {
        // un collegamento nuovo, o quello di prima è caduto: niente del vecchio deve passare al nuovo
        queue_.clear();
        closing_ = false;
        connected_at_ = now;
    }
    // La finestra di abbinamento segue ciò che è successo nella pila Bluetooth.
    polpo::link::PairingWindow& w = pairing_window();
    if (s.passkeys != st_.passkeys) w.code_shown(s.passkey, now);
    if (s.paired != st_.paired) w.finished(true, now);
    if (s.failed != st_.failed) w.finished(false, now);
    w.tick(now);
    const bool open = w.accepts(now);
    ble::link_allow_pairing(open);
    st_ = s;
    // Fuori dalla finestra chi non è abbinato non resta: subito se ha chiesto un codice, dopo 10 s se non cifra.
    if (s.connected && !s.secure && kicked_ != s.connection &&
        (s.refused || !polpo::link::keep_unsecured(connected_at_, now, open))) {
        kick();
        return;
    }
    if (!connected() || !s.subscribed) return;
    for (int i = 0; i < 8 && !queue_.empty(); ++i) {  // al massimo 8 notifiche a giro: l'interfaccia resta pronta
        const uint8_t* data = nullptr;
        const size_t n = queue_.peek(s.mtu, &data);
        if (!ble::link_notify(data, n)) break;  // la pila non ha memoria libera adesso: si riprova al giro dopo
        queue_.pop(n);
    }
}

// Creati al primo uso: link.cpp ne prende l'indirizzo mentre prepara le sue variabili globali.
BlePort& bluetooth() {
    static BlePort p;
    return p;
}

}  // namespace

Port& usb_port() {
    static UsbPort p;
    return p;
}
Port& ble_port() { return bluetooth(); }
polpo::link::PairingWindow& pairing_window() {
    static polpo::link::PairingWindow w;
    return w;
}

bool ble_start() {
    const bool ok = ble::link_begin();
    bluetooth().reset();
    return ok;
}

void ble_stop() {
    ble::link_end();
    bluetooth().reset();
    pairing_window().close();
}

}  // namespace pclink
