// SPDX-License-Identifier: MIT
// ============================================================================
//  BleAdapter.h: the original phone app's Bluetooth interface
// ----------------------------------------------------------------------------
//  Only the radio side: characteristics, queues, the debug log. What the messages
//  mean is in PhantomLink.h, which has no hardware in it and is tested on a computer.
//  In this mode there is no WiFi and no Simon: the app brings its own opponents, and
//  memory does not suffice for both radios (docs/MEMORY-AND-RADIO.md).
// ============================================================================
#pragma once
#include "Sound.h"
#include "MotionCore.h"
#include "PhantomLink.h"
#include "Settings.h"
#include <NimBLEDevice.h>

class BleAdapter : public phantom::Port {
public:
    BleAdapter(MotionCore& core, Settings& s) : core_(core), settings_(s), link_(*this) {}
    void begin();          // before the motion task starts
    void startsFrom(const pieces::Position& p) { link_.startsFrom(p); }     // before begin()
    void report();         // console command "net"

    // What a write or a connection brings, from the Bluetooth task to ours
    struct Message { uint8_t what; uint16_t len; uint8_t* data; };     // what: phantom::Char, or one of these
    enum : uint8_t { CONNECTED = 100, DISCONNECTED, SUBSCRIBED = 128, WAS_READ = 192 };     // the last two plus phantom::Char
    void received(uint8_t what, const uint8_t* data, size_t len);
    void log(char direction, const char* name, const uint8_t* data, size_t len);

private:
    // phantom::Port: what the protocol wants done
    void     notify(phantom::Char c, const std::string& value) override;
    void     value(phantom::Char c, const std::string& value) override;
    uint32_t play(const phantom::Step& s) override;
    uint32_t carry(int ff, int fr, int tf, int tr) override;
    uint32_t arrange(const char* fen) override;
    uint32_t home() override;
    uint32_t centre(uint64_t squares, bool onlyUnseen) override;
    void     restart() override;
    void     toWifi() override;
    void     speed(int s) override;
    void     beep(int kind) override;

    uint32_t submit(Command& c);
    void run();

    MotionCore&      core_;
    Settings&        settings_;
    Sound            sound_;
    phantom::Link    link_;
    NimBLECharacteristic* chars_[(int)phantom::Char::Count] = {};
    QueueHandle_t    queue_ = nullptr;
    uint32_t         nextId_ = 1;
    bool             homeAsked_ = false;
    std::string      lastState_;                        // for the log
};
