// SPDX-License-Identifier: MIT
#include "Sensors.h"

void Sensors::begin() {
    for (uint8_t p : MUX8_SEL)  pinMode(p, OUTPUT);
    for (uint8_t p : MUX16_SEL) pinMode(p, OUTPUT);
    for (uint8_t p : MUX_DATA_IN) pinMode(p, INPUT);  // 34-39 are input-only
}

void Sensors::selectAddress(uint8_t group8, uint8_t line16) {
    // Drive the binary select lines for the two mux stages.
    for (int b = 0; b < 3; b++) digitalWrite(MUX8_SEL[b],  (group8 >> b) & 1);
    for (int b = 0; b < 3; b++) digitalWrite(MUX16_SEL[b], (line16 >> b) & 1);
    delayMicroseconds(5);  // let the analog mux settle before reading
}

Matrix Sensors::scan() {
    Matrix m;
    // The grid is read as four quadrants in parallel: each (group,line) address
    // yields four bits (one per data pin), which map to four board cells. The
    // precise cell mapping below follows the vendor wiring; if your captured
    // start-position matrix comes out mirrored/rotated, adjust mapCell().
    auto mapCell = [](int quadrant, int group, int line, int& file, int& rank) {
        // Each data pin covers a 5x5 quadrant of the 10x10 board.
        const int qf = (quadrant & 1) ? 5 : 0;   // file offset
        const int qr = (quadrant & 2) ? 5 : 0;   // rank offset
        file = qf + (line % 5);
        rank = qr + group;                        // group 0..4 picks the row
    };

    for (int group = 0; group < 5; group++) {
        for (int line = 0; line < 5; line++) {
            selectAddress(group, line);
            for (int q = 0; q < 4; q++) {
                int f, r; mapCell(q, group, line, f, r);
                if (f >= 0 && f < BOARD_N && r >= 0 && r < BOARD_N)
                    // Reed/hall outputs are typically active-low (pulled low when
                    // a magnet is present); invert so true = occupied.
                    m.cell[r][f] = (digitalRead(MUX_DATA_IN[q]) == LOW);
            }
        }
    }
    return m;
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
