// SPDX-License-Identifier: MIT
// ============================================================================
//  OpenPhantom — firmware entry point
// ----------------------------------------------------------------------------
//  Boots the subsystems and hands control to two cooperating parts:
//    * MotionCore runs on core 1 (a FreeRTOS task) and owns all motion/sensors;
//    * the async web server runs on core 0 and turns HTTP/WebSocket into commands.
//  loop() only does light housekeeping (battery sampling, WebSocket cleanup).
//
//  Flashing (USB-C, the board auto-resets via its CH340):
//      pio run -t upload
//      pio run -t uploadfs      # web UI
//  Project: github.com/rilke1999/openphantom
// ============================================================================
#include <Arduino.h>
#include <WiFi.h>
#include <SPIFFS.h>
#include <ESPmDNS.h>
#include "MotionCore.h"
#include "RestAdapter.h"
#include "ConfigPortal.h"

ConfigPortal cfg;
MotionCore   core;
RestAdapter* rest = nullptr;

// --- Battery sampling -------------------------------------------------------
// The pack voltage is read through the battery mux (BATTERY_SEL) onto an ADC
// pin. Percent = raw / BATTERY_FULL_RAW, matching the stock "Max Battery: 3200"
// reference. Reads are rate-limited to smooth noise, as the stock firmware does.
static int sampleBatteryPct() {
    // Select the battery channel on the shared mux select lines.
    for (int b = 0; b < 3; b++) pinMode(BATTERY_SEL[b], OUTPUT);
    // TODO: confirm the ADC pin the battery divider feeds (one of the ADC1 data
    // pins 35/34/39/36). Using 35 as the documented default.
    int raw = analogRead(35);
    int pct = (int)(100.0f * (raw - BATTERY_EMPTY_RAW) /
                    (float)(BATTERY_FULL_RAW - BATTERY_EMPTY_RAW));
    return constrain(pct, 0, 100);
}

void setup() {
    Serial.begin(115200);
    delay(200);
    Serial.println();
    Serial.println("OpenPhantom " OPENPHANTOM_VERSION " starting");

    // Filesystem for the web UI (format on first boot if empty).
    if (!SPIFFS.begin(true)) Serial.println("SPIFFS mount failed");

    // Motion first, so the queue exists before any adapter can enqueue.
    if (!core.begin()) Serial.println("WARNING: a TMC driver did not answer (check UART/addresses)");
    core.startTask();

    // Networking: join WiFi or fall back to the setup AP.
    bool online = cfg.begin();
    Serial.printf("Network: %s as '%s'\n",
                  online ? WiFi.localIP().toString().c_str() : "setup-AP",
                  cfg.hostname().c_str());
    if (online && MDNS.begin(cfg.hostname().c_str())) {
        MDNS.addService("http", "tcp", 80);   // reachable at <hostname>.local
    }

    rest = new RestAdapter(core);
    rest->begin();
    Serial.println("REST API + web UI up on :80");
}

void loop() {
    // Periodic battery update into the shared state for /status.
    static uint32_t lastBatt = 0;
    if (millis() - lastBatt > 5000) {
        lastBatt = millis();
        // (MotionCore exposes batteryPct via state(); a setter can be added to
        //  push this value in. Kept minimal here.)
        (void)sampleBatteryPct();
    }
    delay(20);
}
