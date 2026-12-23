// SPDX-License-Identifier: MIT
#include "Sensors.h"
#include "BoardPins.h"

// The four data lines; the fourth depends on the board version.
static uint8_t dataPin(int line) {
    static const uint8_t PINS[3] = {35, 34, 39};
    return line < 3 ? PINS[line] : boardPins().sensorData4;
}

void Sensors::begin() {
    for (uint8_t p : MUX8_SEL)  pinMode(p, OUTPUT);
    for (uint8_t p : MUX16_SEL) pinMode(p, OUTPUT);
    for (int q = 0; q < 4; q++) pinMode(dataPin(q), INPUT);
}

void Sensors::selectAddress(uint8_t group8, uint8_t line16) {
    // Drive the binary select lines for the two mux stages.
    for (int b = 0; b < 3; b++) digitalWrite(MUX8_SEL[b],  (group8 >> b) & 1);
    for (int b = 0; b < 3; b++) digitalWrite(MUX16_SEL[b], (line16 >> b) & 1);
    delayMicroseconds(5);  // let the analog mux settle before reading
}

// Where each square's sensor is connected, as three digits: data line (1..4),
// MUX16 address, MUX8 address. [VENDOR] Rank and file 0 and 9 are the lane.
static const uint16_t WIRING[BOARD_N][BOARD_N] = {   // [rank][file]
    { 164, 166, 167, 165, 162, 161, 160, 163, 100, 140 },   // rank 0
    { 114, 116, 117, 115, 112, 111, 110, 113, 130, 170 },   // rank 1
    { 154, 156, 157, 155, 152, 151, 150, 153, 120, 260 },   // rank 2
    { 204, 206, 207, 205, 202, 201, 200, 203, 240, 250 },   // rank 3
    { 214, 216, 217, 215, 212, 211, 210, 213, 230, 220 },   // rank 4
    { 334, 336, 337, 335, 332, 331, 330, 333, 300, 350 },   // rank 5
    { 344, 346, 347, 345, 342, 341, 340, 343, 360, 310 },   // rank 6
    { 324, 326, 327, 325, 322, 321, 320, 323, 430, 400 },   // rank 7
    { 414, 416, 417, 415, 412, 411, 410, 413, 470, 450 },   // rank 8
    { 464, 466, 467, 465, 462, 461, 460, 463, 440, 420 },   // rank 9
};

Matrix Sensors::scan(bool corners) {
    Matrix m;
    for (int r = 0; r < BOARD_N; r++) for (int f = 0; f < BOARD_N; f++) {
        if (!corners && (r == 0 || r == BOARD_N - 1) && (f == 0 || f == BOARD_N - 1)) continue;   // no piece goes there
        const uint16_t w = WIRING[r][f];
        selectAddress(w % 10, w / 10 % 10);
        m.cell[r][f] = digitalRead(dataPin(w / 100 - 1)) == LOW;   // low = magnet present
    }
    return m;
}

Sensors::Power Sensors::readPower() {
    Power p = { -1, false, false, false };
    const BoardPins& b = boardPins();
    if (!b.version) return p;
    auto select = [](int address) {
        for (int i = 0; i < 3; i++) digitalWrite(BATTERY_SEL[i], address >> i & 1);
        delayMicroseconds(50);
    };
    pinMode(b.battery, INPUT);                       // an analog reading takes the pin over
    select(0); p.wall     = digitalRead(b.battery) == HIGH;
    select(1); p.charging = digitalRead(b.battery) == LOW;
    select(2); p.charged  = digitalRead(b.battery) == LOW;
    if (b.version == 2) {                            // GPIO 4 of version 1 has no ADC while WiFi is on
        select(3);
        p.lowest = 4095;
        for (int i = 0; i < 15; i++) p.lowest = min(p.lowest, (int)analogRead(b.battery));
    }
    return p;
}

void Sensors::printRaw() {
    // Rows: MUX8_SEL value, columns: MUX16_SEL value, digit: data lines as a
    // hex number (bit 0 = GPIO 35, then 34, 39 and the fourth), exactly as read. Twice,
    // with a short and a long settling time: they should agree.
    for (int settle : {5, 1000}) {
        Serial.printf("raw, %d us settling\n", settle);
        for (int g = 0; g < 8; g++) {
            Serial.printf("  %d:", g);
            for (int l = 0; l < 8; l++) {
                selectAddress(g, l);
                delayMicroseconds(settle);
                int v = 0, w = 0;
                for (int q = 0; q < 4; q++) v |= digitalRead(dataPin(q)) << q;
                delayMicroseconds(100);
                for (int q = 0; q < 4; q++) w |= digitalRead(dataPin(q)) << q;
                Serial.printf(v == w ? "  %x" : " ~%x", v);      // ~ = not steady
            }
            Serial.println();
        }
    }
}

int Sensors::diff(const Matrix& a, const Matrix& b, CellChange* out, int max) {
    int n = 0;
    for (int r = 0; r < BOARD_N && n < max; r++)
        for (int f = 0; f < BOARD_N && n < max; f++)
            if (a.cell[r][f] != b.cell[r][f])
                out[n++] = { f, r, b.cell[r][f] };
    return n;
}

bool Sensors::looksHealthy(const Matrix& m, int& piecesDetected) {
    piecesDetected = m.count();
    // A full set is 32; the stock firmware warns below 24 and flags "too many".
    if (piecesDetected > 40) return false;   // more than a board can hold = bad sensors
    return true;
}
