#include "hal/ble.h"

#include <Arduino.h>
#include <NimBLEDevice.h>
#include <NimBLEHIDDevice.h>
#include <esp_mac.h>
#include <esp_random.h>

#include <algorithm>
#include <cstdio>

#include "nimble/nimble/host/include/host/ble_hs.h"
#include "polpo/link/canali.h"

// Funzione della pila NimBLE (ble_gatt_priv.h, non pubblica): i permessi dei descrittori 0x2902 (iscrizione alle
// notifiche). NimBLE li crea da sé e NON prende la sicurezza della caratteristica: valgono per tutti quelli
// registrati dopo la chiamata (cioè all'avvio del server GATT). Vedi link_begin().
extern "C" void ble_gatts_set_clt_cfg_perm_flags(uint8_t flags);

namespace ble {
namespace {

bool inited = false;
NimBLEServer* server = nullptr;
NimBLEHIDDevice* hid = nullptr;
NimBLECharacteristic* input = nullptr;

// Report map HID: un solo report "Consumer Control" a 16 bit (ID 1).
const uint8_t kReportMap[] = {
    0x05, 0x0C,        // Usage Page (Consumer)
    0x09, 0x01,        // Usage (Consumer Control)
    0xA1, 0x01,        // Collection (Application)
    0x85, 0x01,        //   Report ID (1)
    0x15, 0x00,        //   Logical Minimum (0)
    0x26, 0xFF, 0x03,  //   Logical Maximum (1023)
    0x19, 0x00,        //   Usage Minimum (0)
    0x2A, 0xFF, 0x03,  //   Usage Maximum (1023)
    0x75, 0x10,        //   Report Size (16)
    0x95, 0x01,        //   Report Count (1)
    0x81, 0x00,        //   Input (Data, Array)
    0xC0,              // End Collection
};

// Permessi dei descrittori 0x2902: quelli predefiniti di NimBLE e quelli del Link (cifrati e autenticati).
constexpr uint8_t kCccdOpen = BLE_ATT_F_READ | BLE_ATT_F_WRITE;
constexpr uint8_t kCccdSecure = kCccdOpen | BLE_ATT_F_READ_ENC | BLE_ATT_F_WRITE_ENC | BLE_ATT_F_READ_AUTHEN |
                                BLE_ATT_F_WRITE_AUTHEN;

bool ensure_init(const char* name) {
    if (inited) return true;
    inited = NimBLEDevice::init(name);
    return inited;
}

class ServerCallbacks : public NimBLEServerCallbacks {
    void onDisconnect(NimBLEServer* s, NimBLEConnInfo&, int) override { NimBLEDevice::startAdvertising(); }
};

// ---------------- Polpo Link via Bluetooth ----------------
// Le funzioni di richiamo girano nel compito della pila NimBLE, il resto nel ciclo principale: lo stato condiviso è
// protetto da `mux` e la ricezione è un anello di byte a dimensione fissa (niente memoria allocata lì dentro).

const char* const kServiceUuid = "506f6c70-6f4c-696e-6b00-000000000001";
const char* const kRxUuid = "506f6c70-6f4c-696e-6b00-000000000002";
const char* const kTxUuid = "506f6c70-6f4c-696e-6b00-000000000003";

bool link_on = false;
NimBLECharacteristic* link_rx = nullptr;
NimBLECharacteristic* link_tx = nullptr;

portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
LinkState st;                                // protetto da mux
uint16_t conn_handle = BLE_HS_CONN_HANDLE_NONE;  // protetto da mux
bool pairing_now = false;                    // un codice è sullo schermo, abbinamento in corso (protetto)
volatile bool allow_pairing = false;
constexpr size_t kRxSize = 4096;  // come la memoria di ricezione della seriale USB
uint8_t rx_ring[kRxSize];         // protetto da mux
size_t rx_head = 0, rx_len = 0;

void reset_connection_locked() {
    conn_handle = BLE_HS_CONN_HANDLE_NONE;
    st.connected = st.secure = st.subscribed = st.refused = false;
    st.mtu = 23;
    if (pairing_now) ++st.failed;
    pairing_now = false;
    rx_head = rx_len = 0;
}

class LinkServerCallbacks : public NimBLEServerCallbacks {
    void onConnect(NimBLEServer* s, NimBLEConnInfo& info) override {
        const uint16_t h = info.getConnHandle();
        const uint16_t mtu = info.getMTU();  // fuori dalla sezione critica: prende il blocco della pila NimBLE
        bool second = false;
        portENTER_CRITICAL(&mux);
        if (conn_handle != BLE_HS_CONN_HANDLE_NONE) {
            second = true;  // un solo dispositivo alla volta
        } else {
            reset_connection_locked();
            conn_handle = h;
            st.connected = true;
            st.mtu = mtu;
            ++st.connection;
        }
        portEXIT_CRITICAL(&mux);
        if (second) {
            s->disconnect(h);
            return;
        }
        // Il Polpo chiede subito la sicurezza: chi ha un legame cifra il collegamento, chi non ce l'ha chiede di
        // abbinarsi (e trova il codice solo se la finestra è aperta). Poi chiede MTU 247.
        NimBLEDevice::startSecurity(h);
        ble_gattc_exchange_mtu(h, nullptr, nullptr);
    }
    void onDisconnect(NimBLEServer*, NimBLEConnInfo& info, int) override {
        portENTER_CRITICAL(&mux);
        if (info.getConnHandle() == conn_handle) reset_connection_locked();
        portEXIT_CRITICAL(&mux);
        // gli annunci ripartono da soli (advertiseOnDisconnect)
    }
    void onMTUChange(uint16_t mtu, NimBLEConnInfo& info) override {
        portENTER_CRITICAL(&mux);
        if (info.getConnHandle() == conn_handle) st.mtu = mtu;
        portEXIT_CRITICAL(&mux);
    }
    uint32_t onPassKeyDisplay() override {
        // Un codice nuovo a ogni abbinamento. Fuori dalla finestra non si mostra: il ciclo principale scollega.
        const uint32_t code = esp_random() % 1000000;
        portENTER_CRITICAL(&mux);
        if (allow_pairing) {
            st.passkey = code;
            ++st.passkeys;
            pairing_now = true;
        } else {
            st.refused = true;
        }
        portEXIT_CRITICAL(&mux);
        return code;
    }
    void onAuthenticationComplete(NimBLEConnInfo& info) override {
        const bool ok = info.isEncrypted() && info.isAuthenticated() && info.isBonded();
        portENTER_CRITICAL(&mux);
        if (info.getConnHandle() == conn_handle) {
            st.secure = ok;
            if (pairing_now) {
                if (ok) ++st.paired;
                else ++st.failed;
                pairing_now = false;
            }
        }
        portEXIT_CRITICAL(&mux);
    }
};
LinkServerCallbacks link_callbacks;

class RxCallbacks : public NimBLECharacteristicCallbacks {
    void onWrite(NimBLECharacteristic* c, NimBLEConnInfo& info) override {
        const NimBLEAttValue v = c->getValue();
        portENTER_CRITICAL(&mux);
        if (info.getConnHandle() == conn_handle && st.secure) {
            for (size_t i = 0; i < v.size(); ++i) {
                if (rx_len == kRxSize) {
                    st.rx_lost += v.size() - i;
                    break;
                }
                rx_ring[(rx_head + rx_len) % kRxSize] = v.data()[i];
                ++rx_len;
            }
        }
        portEXIT_CRITICAL(&mux);
    }
};
RxCallbacks rx_callbacks;

class TxCallbacks : public NimBLECharacteristicCallbacks {
    void onSubscribe(NimBLECharacteristic*, NimBLEConnInfo& info, uint16_t sub) override {
        portENTER_CRITICAL(&mux);
        if (info.getConnHandle() == conn_handle) st.subscribed = (sub & 1) != 0;
        portEXIT_CRITICAL(&mux);
    }
};
TxCallbacks tx_callbacks;

// Spegne la pila Bluetooth e dimentica oggetti e stato (deinit(true) libera server, servizi e annunci).
void shutdown() {
    if (!inited) return;
    if (NimBLEDevice::getScan()->isScanning()) NimBLEDevice::getScan()->stop();
    delete hid;  // deinit() libera server e pubblicità, non l'oggetto HID
    hid = nullptr;
    input = nullptr;
    NimBLEDevice::deinit(true);
    inited = false;
    server = nullptr;  // liberati da deinit(true)
    link_rx = link_tx = nullptr;
    link_on = false;
    portENTER_CRITICAL(&mux);
    reset_connection_locked();
    st.on = false;
    portEXIT_CRITICAL(&mux);
    // la prossima accensione riparte dalle regole normali (il telecomando le vuole così)
    ble_hs_cfg.sm_sc_only = 0;
    ble_gatts_set_clt_cfg_perm_flags(kCccdOpen);
}

}  // namespace

bool scan_start(uint32_t ms) {
    if (!ensure_init("Polpo")) return false;
    NimBLEScan* scan = NimBLEDevice::getScan();
    scan->setActiveScan(true);
    scan->setInterval(100);
    // con un collegamento del Link aperto si lascia tempo alla radio per servirlo
    scan->setWindow(link_state().connected ? 50 : 99);
    scan->setMaxResults(80);
    scan->clearResults();
    return scan->start(ms, false, true);
}

bool scanning() { return inited && NimBLEDevice::getScan()->isScanning(); }

std::vector<Device> scan_results() {
    std::vector<Device> out;
    if (!inited) return out;
    NimBLEScanResults res = NimBLEDevice::getScan()->getResults();
    for (int i = 0; i < res.getCount(); ++i) {
        const NimBLEAdvertisedDevice* d = res.getDevice(i);
        if (!d) continue;
        Device x;
        x.name = d->haveName() ? d->getName() : "";
        x.addr = d->getAddress().toString();
        x.rssi = d->getRSSI();
        x.connectable = d->isConnectable();
        x.services = d->getServiceUUIDCount();
        if (d->haveManufacturerData()) {
            const std::string m = d->getManufacturerData();
            if (m.size() >= 2) {
                x.has_mfr = true;
                x.mfr_id = static_cast<uint16_t>(static_cast<uint8_t>(m[0]) | (static_cast<uint8_t>(m[1]) << 8));
            }
        }
        out.push_back(x);
    }
    std::sort(out.begin(), out.end(), [](const Device& a, const Device& b) { return a.rssi > b.rssi; });
    return out;
}

bool remote_begin(const char* name) {
    if (link_on) return false;  // il Link via Bluetooth e il telecomando non possono stare insieme
    if (!ensure_init(name)) return false;
    if (server) return true;
    ble_hs_cfg.sm_sc_only = 0;
    ble_gatts_set_clt_cfg_perm_flags(kCccdOpen);
    NimBLEDevice::setSecurityAuth(true, false, true);  // abbinamento "just works" con bonding
    server = NimBLEDevice::createServer();
    server->setCallbacks(new ServerCallbacks());
    hid = new NimBLEHIDDevice(server);
    input = hid->getInputReport(1);
    hid->setManufacturer("Polpo");
    hid->setPnp(0x02, 0x303A, 0x8001, 0x0100);
    hid->setHidInfo(0x00, 0x01);
    hid->setReportMap(const_cast<uint8_t*>(kReportMap), sizeof(kReportMap));
    hid->setBatteryLevel(100);
    server->start();
    NimBLEAdvertising* adv = NimBLEDevice::getAdvertising();
    adv->setAppearance(0x03C0);  // dispositivo HID generico
    adv->addServiceUUID(hid->getHidService()->getUUID());
    adv->setName(name);
    adv->enableScanResponse(true);
    return adv->start();
}

bool remote_connected() { return hid && server && server->getConnectedCount() > 0; }

void remote_press(uint16_t usage) {
    if (!remote_connected() || !input) return;
    uint8_t v[2] = {static_cast<uint8_t>(usage & 0xFF), static_cast<uint8_t>(usage >> 8)};
    input->setValue(v, 2);
    input->notify();
    delay(30);
    uint8_t zero[2] = {0, 0};
    input->setValue(zero, 2);
    input->notify();
}

void end() {
    if (!inited) return;
    if (link_on) {  // il Bluetooth serve al Link: si ferma solo la scansione
        if (NimBLEDevice::getScan()->isScanning()) NimBLEDevice::getScan()->stop();
        return;
    }
    shutdown();
}

// ---------------- Polpo Link via Bluetooth ----------------

std::string link_name() {
    uint8_t mac[6] = {};
    esp_read_mac(mac, ESP_MAC_BT);  // l'indirizzo pubblico che usa la pila Bluetooth
    char b[16];
    std::snprintf(b, sizeof b, "Polpo-%02X%02X", mac[4], mac[5]);
    return b;
}

bool link_begin() {
    if (link_on) return true;
    if (hid) shutdown();  // il telecomando lascia il posto (di solito è già spento)
    const std::string name = link_name();
    if (!ensure_init(name.c_str())) return false;
    NimBLEDevice::setDeviceName(name);
    NimBLEDevice::setMTU(polpo::link::kWantedMtu);  // 247: pezzi di riga fino a 244 byte
    // LE Secure Connections soltanto, protezione MITM, legame salvato; il Polpo ha solo uno schermo, quindi mostra il
    // codice e il telefono lo scrive. Le chiavi d'identità servono a riconoscere i telefoni che cambiano indirizzo.
    NimBLEDevice::setSecurityAuth(true, true, true);
    NimBLEDevice::setSecurityIOCap(BLE_HS_IO_DISPLAY_ONLY);
    NimBLEDevice::setSecurityInitKey(BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID);
    NimBLEDevice::setSecurityRespKey(BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID);
    ble_hs_cfg.sm_sc_only = 1;
    // Anche l'iscrizione alle notifiche (descrittore 0x2902 di TX) vuole un collegamento cifrato e autenticato.
    ble_gatts_set_clt_cfg_perm_flags(kCccdSecure);

    server = NimBLEDevice::createServer();
    server->setCallbacks(&link_callbacks, false);
    server->advertiseOnDisconnect(true);
    NimBLEService* svc = server->createService(kServiceUuid);
    link_rx = svc->createCharacteristic(
        kRxUuid, NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::WRITE_ENC | NIMBLE_PROPERTY::WRITE_AUTHEN, 512);
    link_tx = svc->createCharacteristic(
        kTxUuid, NIMBLE_PROPERTY::NOTIFY | NIMBLE_PROPERTY::READ_ENC | NIMBLE_PROPERTY::READ_AUTHEN, 512);
    link_rx->setCallbacks(&rx_callbacks);
    link_tx->setCallbacks(&tx_callbacks);
    server->start();

    NimBLEAdvertising* adv = NimBLEDevice::getAdvertising();
    adv->reset();
    adv->enableScanResponse(true);  // prima di setName: il nome va nella risposta alla scansione
    adv->addServiceUUID(kServiceUuid);
    adv->setName(name);
    if (!adv->start()) {
        shutdown();
        return false;
    }
    link_on = true;
    portENTER_CRITICAL(&mux);
    st.on = true;
    portEXIT_CRITICAL(&mux);
    return true;
}

void link_end() {
    if (!link_on) return;
    shutdown();  // scollega anche il dispositivo, se c'era
}

bool link_active() { return link_on; }

LinkState link_state() {
    portENTER_CRITICAL(&mux);
    const LinkState s = st;
    portEXIT_CRITICAL(&mux);
    return s;
}

void link_allow_pairing(bool allow) { allow_pairing = allow; }

size_t link_read(uint8_t* out, size_t max) {
    portENTER_CRITICAL(&mux);
    const size_t n = std::min(max, rx_len);
    for (size_t i = 0; i < n; ++i) out[i] = rx_ring[(rx_head + i) % kRxSize];
    rx_head = (rx_head + n) % kRxSize;
    rx_len -= n;
    portEXIT_CRITICAL(&mux);
    return n;
}

bool link_notify(const uint8_t* data, size_t n) {
    if (!link_on || !link_tx) return false;
    portENTER_CRITICAL(&mux);
    const uint16_t h = conn_handle;
    const bool ok = st.secure && st.subscribed && n + 3 <= st.mtu;
    portEXIT_CRITICAL(&mux);
    if (!ok || h == BLE_HS_CONN_HANDLE_NONE) return false;
    return link_tx->notify(data, n, h);  // false se la pila non ha memoria libera adesso
}

void link_disconnect() {
    if (!link_on || !server) return;
    portENTER_CRITICAL(&mux);
    const uint16_t h = conn_handle;
    portEXIT_CRITICAL(&mux);
    if (h != BLE_HS_CONN_HANDLE_NONE) server->disconnect(h);
}

int bonds() { return inited ? NimBLEDevice::getNumBonds() : -1; }

bool forget_bonds() {
    // La pila deve essere accesa per toccare i legami salvati: se è spenta la si accende un attimo.
    const bool was_on = inited;
    if (!ensure_init("Polpo")) return false;
    const bool ok = NimBLEDevice::deleteAllBonds();
    if (!was_on) shutdown();
    return ok;
}

}  // namespace ble
