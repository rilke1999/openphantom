// SPDX-License-Identifier: MIT
// ============================================================================
//  OpenPhantom — firmware entry point
// ----------------------------------------------------------------------------
//    core 1:  MotionCore task (motors, sensors), below it the game task
//    core 0:  WiFi and the web server, which only post commands
//
//  Flashing (USB-C, the board auto-resets via its CH340):
//      pio run -t upload
//  Project: github.com/rilke1999/openphantom
// ============================================================================
#include <Arduino.h>
#include <Preferences.h>
#include "StartSign.h"
#include "BoardPins.h"
#include "ConfigPortal.h"
#include "Console.h"
#include "GameController.h"
#include "Memory.h"
#include "MotionCore.h"
#include "RestAdapter.h"
#include "BleAdapter.h"
#include <esp_bt.h>
#include "Settings.h"

static Settings       settings;
static ConfigPortal   net;
static MotionCore     core(settings);
static GameController game(core, settings);
static RestAdapter    rest(core, game, settings, net);
static Console        console(core, settings, net);
static BleAdapter     ble(core, settings);

// The two radios are never on together: next to WiFi and Simon there is not enough memory
// for Bluetooth (docs/MEMORY-AND-RADIO.md). Changing between them takes a restart.
static bool bluetooth = false;

// Crashes in a row, kept in memory that survives a restart. If Bluetooth mode cannot even
// start, the board goes back to WiFi instead of restarting for ever.
RTC_NOINIT_ATTR static uint32_t crashes;
static bool keepsCrashing() {
    const esp_reset_reason_t why = esp_reset_reason();
    const bool crashed = why == ESP_RST_PANIC || why == ESP_RST_INT_WDT || why == ESP_RST_TASK_WDT || why == ESP_RST_WDT;
    crashes = crashed ? crashes + 1 : 0;               // after power on its content is random
    return crashes >= BLUETOOTH_CRASHES;
}

// Two pieces on the middle squares: Bluetooth, four: WiFi (StartSign.h). Only after power on:
// a restart that changes the radio must not be undone by pieces that still stand there.
// While the supply comes up, the board may start twice: the second start then says "voltage
// dip". It counts too, if the first one did not get as far as this.
RTC_NOINIT_ATTR static uint32_t signRead;
static Matrix signSeen;
static StartSign signOnBoard() {
    constexpr uint32_t DONE = 0x51617E57;
    const esp_reset_reason_t why = esp_reset_reason();
    const bool now = why == ESP_RST_POWERON || (why == ESP_RST_BROWNOUT && signRead != DONE);
    signRead = DONE;
    if (!now) return StartSign::None;
    // The same picture six times in a row. Sensors may still settle, or a hand be at work: up to 2 s
    signSeen = core.look();
    int same = 0;
    for (int i = 0; i < 100 && same < 5; i++) {
        delay(20);
        const Matrix m = core.look();
        same = m == signSeen ? same + 1 : 0;
        signSeen = m;
    }
    const StartSign s = same < 5 ? StartSign::None : startSign(signSeen.cell);
    int pieces = 0, middle = 0, between = 0;
    for (int r = 1; r <= 8; r++) for (int f = 1; f <= 8; f++) if (signSeen.cell[r][f]) {
        pieces++;
        if ((r == 4 || r == 5) && (f == 4 || f == 5)) middle++; else if (r > 2 && r < 7) between++;
    }
    Serial.printf("Start sign: %d pieces, %d on the middle squares (%s%s%s%s), %d elsewhere on ranks 3 to 6%s\n", pieces, middle,
                  signSeen.cell[4][4] ? "d4 " : "", signSeen.cell[4][5] ? "e4 " : "", signSeen.cell[5][4] ? "d5 " : "", signSeen.cell[5][5] ? "e5" : "",
                  between, same < 5 ? ", not steady" : "");
    return s;
}

// Counts starts that were switched off again at once (config.h, RESET_STARTS).
static Preferences starts;
static int         counting = 0;
static bool resetAsked() {
    starts.begin("op_starts", false);
    const int before = starts.getInt("quick", 0);
    int n = esp_reset_reason() == ESP_RST_POWERON ? before + 1 : 0;
    const bool reset = n >= RESET_STARTS;
    if (reset) n = 0;
    if (n != before) starts.putInt("quick", n);
    counting = n;
    if (n > 1) Serial.printf("Quick start %d; %d reset all settings\n", n, RESET_STARTS);
    return reset;
}

void setup() {
    Serial.begin(115200);
    delay(200);
    Serial.printf("\nOpenPhantom %s starting%s\n", OPENPHANTOM_VERSION, OPENPHANTOM_SAFE_MODE ? " in SAFE MODE (no motion)" : "");

    // 1 = power on or reset line, 9 = supply dipped too low (brownout)
    Serial.printf("Restart reason: %d\n", (int)esp_reset_reason());
    pinMode(BUZZER_PIN, OUTPUT);
    digitalWrite(BUZZER_PIN, LOW);         // quiet, and no current through it

    // Before any other pin is used
    Serial.printf("Board version: %d%s\n", boardPins().version, boardPins().version ? "" : " (not recognised)");
    if (boardPins().version != TESTED_BOARD_VERSION)
        Serial.printf("WARNING: untested board version. This firmware has only been tested on version %d.\n", TESTED_BOARD_VERSION);
    const bool reset = resetAsked();
    settings.begin();
    bluetooth = settings.get(Set::Radio) == 1 && !reset;
    const bool drivers = core.begin();     // also the sensors
    const bool goesOn = !reset && game.restore();
    StartSign sign = signOnBoard();
    if (goesOn && sign != StartSign::None && game.standsAs(signSeen)) {
        Serial.println("These pieces belong to the game that goes on");
        sign = StartSign::None;
    }
    if (sign != StartSign::None && !reset) {
        bluetooth = sign == StartSign::Bluetooth;
        Serial.printf("Pieces on the middle squares: %s\n", bluetooth ? "Bluetooth" : "WiFi");
        settings.set(Set::Radio, bluetooth); settings.flush();
        // Pawns, on loan from their squares: they go back there after homing
        pieces::Position now;
        if (signPawns(signSeen.cell, now)) { if (bluetooth) ble.startsFrom(now); else game.sortFrom(now); }
        else if (!bluetooth) game.sortLater();
    }
    if (keepsCrashing() && bluetooth) {
        Serial.println("Bluetooth mode keeps crashing: back to WiFi");
        bluetooth = false;
        settings.set(Set::Radio, 0); settings.flush();
    }
    // Linking the Bluetooth library reserves its memory. Give back what this mode does not
    // use, before anything else wants a large piece.
    esp_bt_controller_mem_release(bluetooth ? ESP_BT_MODE_CLASSIC_BT : ESP_BT_MODE_BTDM);
    Serial.printf("TMC drivers: %s\n", drivers ? "both answered" : "NO ANSWER (check TMC_RX_PIN / TMC_TX_PIN)");
    if (bluetooth) {
        ble.begin();
        console.radioReport = [] { ble.report(); };
        console.begin();
        core.startTask();
        Serial.printf("Ready, %u bytes of heap free\n", (unsigned)freeMemory());
        return;
    }
    game.begin();                          // before WiFi: needs one large block of memory

    net.begin();
    if (reset) {
        Serial.println("Reset by power switch: settings, network and password erased, restarting");
        settings.forget(); net.forget();
        ESP.restart();
    }

    rest.begin();                          // connects the event stream...
    console.begin();
    core.startTask();                      // ...before anything can send events
    game.startTask();
    Serial.printf("Ready on port 80, %u bytes of heap free\n", (unsigned)freeMemory());
}

void loop() {
    if (crashes && millis() > CRASH_FREE_MS) crashes = 0;
    if (counting && millis() > RESET_START_MS) {
        starts.putInt("quick", 0);
        counting = 0;
    }
    if (!bluetooth) {
        const MotionState m = core.state();
        net.tick(m.busy || m.queued);
        game.networkReady(net.settled());
        rest.tick();
    }
    console.tick();
    delay(20);
}
