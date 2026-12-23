// SPDX-License-Identifier: MIT
// ============================================================================
//  OpenPhantom — firmware entry point
// ----------------------------------------------------------------------------
//    core 1:  MotionCore task (motors, sensors), below it the game task
//    core 0:  WiFi and the web server, which only post commands
//
//  Flashing (USB-C, the board auto-resets via its CH340):
//      pio run -t upload
//      pio run -t uploadfs      # web UI
//  Project: github.com/rilke1999/openphantom
// ============================================================================
#include <Arduino.h>
#include <Preferences.h>
#include <SPIFFS.h>
#include "BoardPins.h"
#include "ConfigPortal.h"
#include "Console.h"
#include "GameController.h"
#include "Memory.h"
#include "MotionCore.h"
#include "RestAdapter.h"
#include "Settings.h"

static Settings       settings;
static ConfigPortal   net;
static MotionCore     core(settings);
static GameController game(core, settings);
static RestAdapter    rest(core, game, settings, net);
static Console        console(core, settings, net);

// Counts starts that were switched off again at once (config.h, RESET_STARTS).
static Preferences starts;
static bool        counting = false;
static bool resetAsked() {
    starts.begin("op_starts", false);
    const int before = starts.getInt("quick", 0);
    int n = esp_reset_reason() == ESP_RST_POWERON ? before + 1 : 0;
    const bool reset = n >= RESET_STARTS;
    if (reset) n = 0;
    if (n != before) starts.putInt("quick", n);
    counting = n > 0;
    if (n > 1) Serial.printf("Quick start %d of %d; the last one resets all settings\n", n, RESET_STARTS);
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
    if (!SPIFFS.begin(true)) Serial.println("SPIFFS mount failed");
    Serial.printf("TMC drivers: %s\n", core.begin() ? "both answered" : "NO ANSWER (check TMC_RX_PIN / TMC_TX_PIN)");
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
    if (counting && millis() > RESET_START_MS) { starts.putInt("quick", 0); counting = false; }
    net.tick();
    rest.tick();
    console.tick();
    delay(20);
}
