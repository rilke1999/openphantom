// SPDX-License-Identifier: MIT
#include "BleAdapter.h"
#include "Memory.h"

using phantom::Char;
using phantom::CHARS;

namespace {
// These run in the Bluetooth task: only pass on, never wait.
struct Writes : NimBLECharacteristicCallbacks {
    BleAdapter& a; Char id;
    Writes(BleAdapter& a_, Char id_) : a(a_), id(id_) {}
    void onWrite(NimBLECharacteristic* c) override {
        const NimBLEAttValue v = c->getValue();
        a.received((uint8_t)id, v.data(), v.length());
    }
    void onSubscribe(NimBLECharacteristic*, ble_gap_conn_desc*, uint16_t on) override { if (on) a.received(BleAdapter::SUBSCRIBED + (uint8_t)id, nullptr, 0); }
    void onRead(NimBLECharacteristic*) override { if (id == Char::Playlist) a.received(BleAdapter::WAS_READ + (uint8_t)id, nullptr, 0); }
};
struct Links : NimBLEServerCallbacks {
    BleAdapter& a;
    explicit Links(BleAdapter& a_) : a(a_) {}
    void onConnect(NimBLEServer*) override { a.received(BleAdapter::CONNECTED, nullptr, 0); }
    void onDisconnect(NimBLEServer*) override { a.received(BleAdapter::DISCONNECTED, nullptr, 0); NimBLEDevice::startAdvertising(); }
};
}

void BleAdapter::begin() {
    sound_.begin(settings_);
    queue_ = xQueueCreate(24, sizeof(Message));         // an app subscribes to everything at once
    const uint64_t mac = ESP.getEfuseMac();
    char name[16]; snprintf(name, sizeof name, "Phantom %u", (unsigned)(mac >> 32 ^ mac) % 9000 + 1000);
    NimBLEDevice::init(name);
    NimBLEDevice::setMTU(255);                          // as the original; a position is longer than one small packet
    NimBLEServer* server = NimBLEDevice::createServer();
    server->setCallbacks(new Links(*this));
    NimBLEService* service = server->createService(phantom::SERVICE);
    for (const phantom::CharDef& d : CHARS) {
        const uint32_t can = (d.can & phantom::READ ? NIMBLE_PROPERTY::READ : 0) | (d.can & phantom::WRITE ? NIMBLE_PROPERTY::WRITE : 0) | (d.can & phantom::NOTIFY ? NIMBLE_PROPERTY::NOTIFY : 0);
        NimBLECharacteristic* c = chars_[(int)d.id] = service->createCharacteristic(d.uuid, can, 512);
        c->setValue(std::string(d.value));
        if (d.can & (phantom::WRITE | phantom::NOTIFY)) c->setCallbacks(new Writes(*this, d.id));
    }
    value(Char::Update, std::string(1, '\0'));
    value(Char::Speed, std::to_string(settings_.get(Set::Speed)));
    link_.begin();
    service->start();
    NimBLEAdvertising* ad = NimBLEDevice::getAdvertising();
    ad->addServiceUUID(phantom::SERVICE);
    ad->setScanResponse(true);                          // the name does not fit beside the service
    ad->start();
    // Core 0: core 1 is fully busy while the motors run
    if (xTaskCreatePinnedToCore([](void* self) { static_cast<BleAdapter*>(self)->run(); }, "phantom", 6144, this, 3, nullptr, 0) != pdPASS)
        Serial.println("ERROR: no memory for the Bluetooth task");
    Serial.printf("Bluetooth ready as \"%s\"\n", name);
}

void BleAdapter::received(uint8_t what, const uint8_t* data, size_t len) {
    Message m{ what, (uint16_t)len, nullptr };
    if (len) {
        m.data = (uint8_t*)malloc(len);
        if (!m.data) { Serial.println("ERROR: no memory for a Bluetooth message"); return; }
        memcpy(m.data, data, len);
    }
    if (xQueueSend(queue_, &m, 0) != pdTRUE) { free(m.data); Serial.println("ERROR: Bluetooth message lost, too many at once"); }
}

// The debug log: every message in both directions on the USB console (setting radio_log).
//   BLE < GAME    02 "M e7-e5 E"
void BleAdapter::log(char direction, const char* name, const uint8_t* data, size_t len) {
    if (!settings_.get(Set::RadioLog)) return;
    String s; s.reserve(len + 40);
    const bool op = !strcmp(name, "GAME") && len;       // its first byte is a number, the rest is text
    if (op) { char h[4]; snprintf(h, sizeof h, "%02x ", data[0]); s += h; }
    s += '"';
    for (size_t i = op; i < len; i++) {
        if (data[i] >= 32 && data[i] < 127) s += (char)data[i];
        else { char h[6]; snprintf(h, sizeof h, "\\x%02x", data[i]); s += h; }
    }
    Serial.printf("BLE %c %-8s %s\"\n", direction, name, s.c_str());
}

void BleAdapter::run() {
    for (;;) {
        Message m;
        if (xQueueReceive(queue_, &m, pdMS_TO_TICKS(50)) == pdTRUE) {
            if (m.what == CONNECTED || m.what == DISCONNECTED) {
                log('*', m.what == CONNECTED ? "connected" : "gone", nullptr, 0);
            } else if (m.what >= WAS_READ) link_.wasRead((Char)(m.what - WAS_READ));
            else if (m.what >= SUBSCRIBED) link_.subscribed((Char)(m.what - SUBSCRIBED));
            else {
                log('<', CHARS[m.what].name, m.data, m.len);
                link_.written((Char)m.what, std::string((const char*)m.data, m.len));
            }
            free(m.data);
        }
        const MotionState s = core_.state();
        phantom::World w;
        w.now = millis(); w.homed = s.homed; w.busy = s.busy || s.queued; w.doneId = s.busy ? 0 : s.lastCmdId; w.ok = !s.error;
        w.battery = s.battery; w.wall = s.wall; w.charging = s.charging; w.charged = s.charged;
        const Matrix b = core_.board();
        for (int r = 0; r < 10; r++) for (int f = 0; f < 10; f++) w.seen[r][f] = b.cell[r][f];
        if (!homeAsked_ && millis() > HOME_START_MS) {
            homeAsked_ = true;
            if (settings_.get(Set::HomeAtStart) && core_.mayHomeByItself()) home();
        }
        link_.tick(w);
    }
}

// ---------------------------------------------------------------------------
// What the protocol wants done
// ---------------------------------------------------------------------------
void BleAdapter::value(Char c, const std::string& v) { chars_[(int)c]->setValue(v); }
void BleAdapter::notify(Char c, const std::string& v) {
    // The state is repeated every second: one line in the log is enough
    if (c != Char::State || v != lastState_) log('>', CHARS[(int)c].name, (const uint8_t*)v.data(), v.size());
    if (c == Char::State) lastState_ = v;
    chars_[(int)c]->notify((const uint8_t*)v.data(), v.size());
}
uint32_t BleAdapter::submit(Command& c) {
    c.id = nextId_++;
    return core_.enqueue(c) ? c.id : 0;
}
uint32_t BleAdapter::play(const phantom::Step& s) {
    Command c{}; c.type = CmdType::Play;
    c.fromFile = s.ff; c.fromRank = s.fr; c.toFile = s.tf; c.toRank = s.tr;
    c.capFile = s.cf; c.capRank = s.cr; c.rookFromFile = s.rf; c.rookToFile = s.rt;
    return submit(c);
}
uint32_t BleAdapter::arrange(const char* fen) {
    Command c{}; c.type = CmdType::AutoSetup;
    snprintf(c.target, sizeof c.target, "%s w - - 0 1", fen);
    return submit(c);
}
uint32_t BleAdapter::home()                    { Command c{}; c.type = CmdType::Home; return submit(c); }
uint32_t BleAdapter::centre(uint64_t squares, bool onlyUnseen) {
    // After homing the setting decides; on the app's command all pieces
    const int how = settings_.get(Set::CentreAfterHome);
    Command c{}; c.type = CmdType::Centre; c.squares = squares; c.unseen = onlyUnseen && how != 2;
    if (onlyUnseen && !how) c.squares = 0;
    return submit(c);
}
uint32_t BleAdapter::carry(int ff, int fr, int tf, int tr) {
    Command c{}; c.type = CmdType::MoveSquare;
    c.fromFile = ff; c.fromRank = fr; c.toFile = tf; c.toRank = tr;
    return submit(c);
}
void     BleAdapter::restart()                 { delay(200); ESP.restart(); }
void     BleAdapter::toWifi()                  { settings_.set(Set::Radio, 0); settings_.flush(); delay(300); ESP.restart(); }
void     BleAdapter::speed(int s)              { settings_.set(Set::Speed, s); }
void     BleAdapter::beep(int kind)             { sound_.play(kind == 2 ? Sound::Mate : Sound::Check); }

void BleAdapter::report() {
    Serial.printf("Bluetooth: %d connected, %u bytes free, lowest %u\n", (int)NimBLEDevice::getServer()->getConnectedCount(), (unsigned)freeMemory(), (unsigned)lowestMemory());
}
