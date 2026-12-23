// SPDX-License-Identifier: MIT
#include "BoardPins.h"
#include "config.h"

static BoardPins detect() {
    // Address 6 of the battery multiplexer. Only its select pins are driven.
    for (int b = 0; b < 3; b++) {
        pinMode(BATTERY_SEL[b], OUTPUT);
        digitalWrite(BATTERY_SEL[b], (6 >> b) & 1);
    }
    pinMode(4, INPUT);
    pinMode(18, INPUT);
    delay(2);
    int lowest = 4095, highest = 0;
    for (int i = 0; i < 50; i++) {
        const int v = analogRead(36);
        lowest = min(lowest, v);
        highest = max(highest, v);
    }
    Serial.printf("Board version reading: %d to %d\n", lowest, highest);
    switch (boardVersion(lowest, highest)) {
        case 1:  return { 1, 36, 4, 18 };
        case 2:  return { 2, 18, 36, 4 };
        default: return { 0, 36, 4, -1 };
    }
}

const BoardPins& boardPins() {
    static const BoardPins pins = detect();
    return pins;
}
