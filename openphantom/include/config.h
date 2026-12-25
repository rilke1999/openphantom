// SPDX-License-Identifier: MIT
// ============================================================================
//  OpenPhantom — config.h
//  Hardware pin map and tuned motion/calibration constants for the Phantom
//  magnetic chessboard mainboard (ESP32-D0WDQ6, 4 MB).
// ----------------------------------------------------------------------------
//  SOURCES (so every number here is traceable):
//   [VENDOR]  the open-source Phantom 0.1.6 firmware `config.h` (pin map).
//   [LIVE]    values printed by the stock 0.3.x firmware on this very board,
//             captured over the USB-C serial console (see tools/serial-capture.md).
//   [STOCK]   recovered from the stock 3.x firmware (docs/STOCK-FIRMWARE-FINDINGS.md).
//
//  The pin map is hardware and must match the board exactly — do not change it.
//  The motion/calibration constants are *starting points*; a few are inherently
//  per-unit and are marked TUNE. They can be overridden at runtime and persisted
//  to NVS via the REST /config endpoint (see RestAdapter).
// ============================================================================
#pragma once
#include <Arduino.h>

// ----------------------------------------------------------------------------
// 0. SAFE MODE  — read-only bring-up gate (docs/BRINGUP-AND-TESTING.md, M1)
//    When 1, the firmware is READ-ONLY: WiFi, REST, the web UI and sensor
//    scanning all work, but the TMC drivers are never energized, the magnet
//    stays off, and motion commands (home/move/goto/setup) are refused with a
//    clear reason. This is the safe state for the very first flash: you can
//    verify the sensor matrix against the stock firmware with zero risk of the
//    carriage moving. Flip to 0 only once the matrix matches stock and you are
//    ready to bring up motion (M2).
// ----------------------------------------------------------------------------
#ifndef OPENPHANTOM_SAFE_MODE
#define OPENPHANTOM_SAFE_MODE 1
#endif

// ----------------------------------------------------------------------------
// 1. STEPPER MOTORS  [VENDOR]
//    Two TMC2209 drivers in step/dir mode. The carriage is CoreXY (see §4) so
//    "MOTOR_A"/"MOTOR_B" are belt motors, NOT the board's X/Y axes directly.
// ----------------------------------------------------------------------------
static constexpr uint8_t MOTOR_A_STEP_PIN = 33;   // M0 STEP
static constexpr uint8_t MOTOR_A_DIR_PIN  = 32;   // M0 DIR
static constexpr uint8_t MOTOR_B_STEP_PIN = 5;    // M1 STEP
static constexpr uint8_t MOTOR_B_DIR_PIN  = 17;   // M1 DIR

// TMC2209 UART bus. Both drivers share one UART (Serial1); they are addressed by
// their MS1/MS2 strap pins. [VENDOR]
#define TMC_SERIAL           Serial1
// The stock app opens Serial1 at 115200 on default pins; in emulation GPIO 27
// pulses at that moment. [STOCK] GPIO 26 is its usual partner.
static constexpr int8_t  TMC_RX_PIN       = 26;
static constexpr int8_t  TMC_TX_PIN       = 27;
static constexpr float   TMC_R_SENSE      = 0.11f; // sense resistor, ohms
static constexpr uint8_t TMC_ADDR_A       = 0b00;  // driver A address
static constexpr uint8_t TMC_ADDR_B       = 0b11;  // driver B address

// ----------------------------------------------------------------------------
// 2. ELECTROMAGNET  [VENDOR]
//    Four control pins, ACTIVE-LOW (HIGH = magnet OFF). They can be driven as
//    plain digital on/off, or via LEDC PWM for variable holding strength.
//    How the four combine (strength levels vs. coil sections) is not yet proven
//    on hardware — treat as on/off until verified (see docs §13 open items).
// ----------------------------------------------------------------------------
static constexpr uint8_t MAGNET_PINS[4] = {19, 22, 21, 23};

// ----------------------------------------------------------------------------
// 3. PIECE-SENSOR MATRIX  [VENDOR]
//    A 10x10 reed/hall grid read through multiplexers. The inner 8x8 is the
//    play area; the outer ring (row/col 0 and 9) is the captured-piece lane.
//    8-bit mux selects pick the group; 16-bit mux selects pick the line; four
//    data-in pins each carry a quarter of the board. The auxiliary multiplexer
//    (battery and charger) shares the select lines 16, 2 and 15. The data-in pins depend on
//    the board version: see BoardPins.h.
// ----------------------------------------------------------------------------
static constexpr uint8_t MUX8_SEL[3]   = {12, 14, 16};        // 8-bit mux select
static constexpr uint8_t MUX16_SEL[3]  = {2, 15, 13};         // 16-bit mux select
static constexpr uint8_t BATTERY_SEL[3]= {16, 2, 15};         // battery mux select

static constexpr uint8_t BOARD_N       = 10;  // full matrix is 10x10
static constexpr uint8_t PLAY_MIN      = 1;   // inclusive first play index
static constexpr uint8_t PLAY_MAX      = 8;   // inclusive last play index

// ----------------------------------------------------------------------------
// 4. KINEMATICS — CoreXY  [VENDOR, confirmed LIVE]
//    With x towards the h-file and y towards rank 8:
//        A = y - x        B = x + y
//    160 steps per millimetre at 32 microsteps, squares of 50 mm. The positions
//    the stock 3.x firmware prints while centring pieces are 8000 steps apart.
// ----------------------------------------------------------------------------
static constexpr float STEPS_PER_SQUARE = 8000.0f;

// Carriage centre at the stops, mm from the board centre. [VENDOR]
static constexpr float STOP_RIGHT_MM = 208.5f, STOP_BOTTOM_MM = -198.5f;
// How far the carriage centre may go in normal moves (just short of the stops).
static constexpr float CARRIAGE_X_MM = 206.0f, CARRIAGE_Y_MM = 197.5f;

// ----------------------------------------------------------------------------
// 5. DRIVE PROFILE (per motion tier)  [LIVE — printed by the stock driver]
//    One "speed class" selects microstepping, RMS current and chopper together.
//    These are the *observed running* values, not the self-test ceiling
//    (the 1200 mA / 128x figure in the strings is only the config self-test).
//    TOFF was 5 and interpolation on for the quiet tiers. [LIVE]
// ----------------------------------------------------------------------------
struct DriveTier {
    uint16_t microsteps;
    uint16_t rms_mA;          // coil current while moving; the driver halves it at rest
    bool     spreadcycle;     // true = SpreadCycle (strong), false = StealthChop (quiet, StallGuard works)
    bool     interpolate;     // to 256 microsteps, inside the driver
};
// One speed setting, as the stock firmware's Bluetooth characteristic SPEED has
// them. Setting up and centring uses one tier, moves in a game may use another.
struct Speed {
    const char* name;
    DriveTier   setup;  float setup_mm_s;     // acceleration is twice this per second
    DriveTier   game;   float game_mm_s;
    float carry_start, carry_rate, carry_mid; // gentle start with a piece, see LineMover.h
};

// 0 is for homing and tests only. Measured on the stock firmware in emulation,
// docs/MOTION-COMPARISON.md.
static constexpr Speed SPEEDS[] = {
    // name      setup: microsteps, mA, spread, interpolate; mm/s   game: the same            start  rate  middle
    { "homing", {  8, 428, false, true  },  60, {  8, 428, false, true  },  60,  14, 21, .42f },
    { "silent", { 64, 428, false, true  },  31, { 64, 428, false, true  },  31,  14, 60, .17f },
    { "slow",   { 64, 428, false, true  },  77, { 64, 428, false, true  },  77,  14, 24, .18f },
    { "medium", { 64, 520, false, true  }, 176, { 64, 520, false, true  }, 183,  14, 21, .42f },
    { "fast",   { 32, 673, true,  false }, 260, { 32, 673, true,  false }, 189,  28, 24, .22f },
    { "blitz",  { 16, 734, true,  false }, 307, {  8, 887, true,  false }, 262, 100, 20, .08f },
};
using SpeedClass = uint8_t;                    // index into SPEEDS
// Default 3 and not 4 as in the stock firmware: 3 is the fastest in StealthChop,
// where a collision can be felt.
static constexpr SpeedClass SPEED_HOMING = 0, SPEED_MIN = 1, SPEED_DEFAULT = 3, SPEED_MAX = 5;

// Placing a piece as the stock firmware does. [LIVE, in emulation]
static constexpr float OVERSHOOT_MM = 3;       // the piece trails its magnet, so go this far beyond
static constexpr uint32_t BLIND_MS  = 150;     // so long without a load reading: stop
static constexpr int   MAX_LOST     = 12;      // centring: so many unseen pieces are looked for, else none
static constexpr float RETREAT_MM   = 10;      // then away from it, towards the board centre: iron still attracts

static constexpr uint8_t  TMC_TOFF        = 5;    // chopper off-time            [LIVE]
static constexpr int8_t   TMC_HSTRT       = 3, TMC_HEND = 3;   // chopper hysteresis [LIVE, register 0x6C]
static constexpr uint8_t  TMC_BLANK       = 36;   // comparator blank time, clocks [LIVE, register 0x6C]
static constexpr uint16_t TMC_REST_mA     = 184;  // between moves; standing still the driver halves it [LIVE]

// ----------------------------------------------------------------------------
// 6. HOMING  (as the stock 3.x firmware does it, MotionCore.cpp)
// ----------------------------------------------------------------------------
static constexpr int   STALL_JUMP       = 80;  // change between two load readings that means: stop
static constexpr float HOMING_BACK_MM   = 20;  // off the stop before touching it again
static constexpr float HOMING_TOLERANCE_MM = 9.6f;  // both touches must agree this well
static constexpr float HOMING_BRAKE_MM  = 14;  // way it takes to brake from homing speed
static constexpr float HOMING_LIFT_MM   = 74;  // from the bottom stop to rank 2

// ----------------------------------------------------------------------------
// 7. BATTERY  (docs/BATTERY.md; the calculation is in BatteryMeter.h)
// ----------------------------------------------------------------------------
static constexpr uint32_t BATTERY_EVERY_MS   = 5000;

// ----------------------------------------------------------------------------
// 8. MISC
// ----------------------------------------------------------------------------
static constexpr uint8_t  BUZZER_PIN         = 25;    // LEDC                        [VENDOR]
static constexpr uint32_t SAFETY_IDLE_MS     = 30000; // switch a forgotten magnet off
static constexpr float    TRAJ_POINT_SPACING = 0.5f;  // squares between path points [STOCK]

// ---------------------------------------------------------------------------
//  Reset without a cable: this many starts in a row, each switched off again
//  within the time, erase settings, network and password. The stock firmware has
//  a similar one. Any other kind of restart breaks the row, so a supply that dips
//  (brownout) does not count.
// ---------------------------------------------------------------------------
static constexpr int      RESET_STARTS       = 5;
static constexpr uint32_t BLUETOOTH_CRASHES  = 3;      // so many crashes in a row lead back to WiFi...
static constexpr uint32_t CRASH_FREE_MS      = 60000;  // ...unless the board ran this long in between
static constexpr uint32_t RESET_START_MS     = 6000;
// Homing by itself waits until the quick starts above are over, and leaves time to press Stop.
static constexpr uint32_t HOME_START_MS      = RESET_START_MS + 1000;
static constexpr uint32_t HOME_START_LATEST_MS = 45000;    // if the network cannot make up its mind

// The only web page that may use the API from another address, besides one on the user's own computer
static constexpr const char* WORKBENCH_ORIGIN = "https://rilke1999.github.io";
