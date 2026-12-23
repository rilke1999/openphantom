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
#include <ESPmDNS.h>
#include <SPIFFS.h>
#include <WiFi.h>
#include "BoardPins.h"
#include "ConfigPortal.h"
#include "Console.h"
#include "GameController.h"
#include "MotionCore.h"
#include "RestAdapter.h"
#include "Settings.h"

static Settings       settings;
static ConfigPortal   net;
static MotionCore     core(settings);
static GameController game(core, settings);
static RestAdapter    rest(core, game, settings, net);
static Console        console(core, settings);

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
    settings.begin();
    if (!SPIFFS.begin(true)) Serial.println("SPIFFS mount failed");
    Serial.printf("TMC drivers: %s\n", core.begin() ? "both answered" : "NO ANSWER (check TMC_RX_PIN / TMC_TX_PIN)");
    game.begin();                          // before WiFi: needs one large block of memory

    const bool online = net.begin();
    Serial.printf("Network: %s as '%s'\n", online ? WiFi.localIP().toString().c_str() : "setup AP", net.hostname().c_str());
    if (online && MDNS.begin(net.hostname().c_str())) MDNS.addService("http", "tcp", 80);

    rest.begin();                          // connects the event stream...
    console.begin();
    core.startTask();                      // ...before anything can send events
    game.startTask();
    Serial.printf("Ready on port 80, %u bytes of heap free\n", (unsigned)ESP.getFreeHeap());
}

void loop() {
    rest.tick();
    console.tick();
    delay(20);
}
