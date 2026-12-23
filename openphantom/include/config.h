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
//  to NVS via the REST /config + /calibrate endpoints (see RestAdapter).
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
//    data-in pins read four quadrants in parallel. The battery sense shares the
//    low select lines (hence the overlap on 16/2/15). The data-in pins depend on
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

// Carriage centre at the left and bottom stops, mm from the board centre. [VENDOR]
static constexpr float HOME_X_MM = -210.0f, HOME_Y_MM = -198.5f;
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
    const char* name;
    uint16_t    microsteps;   // 8 / 16 / 32 / 64 ...
    uint16_t    rms_mA;       // RMS coil current
    bool        spreadcycle;  // true = SpreadCycle (fast/strong), false = StealthChop (quiet)
    bool        interpolate;  // TMC microstep interpolation to 256
};

// Index with SpeedClass below.
static constexpr DriveTier DRIVE_TIERS[] = {
    // name      micro  mA    spread  interp
    {  "slow",     8,   428,  false,  true  },  // quiet transport / homing      [LIVE]
    {  "mid",     32,   673,  true,   false },  // normal play (tolerance phase) [LIVE]
    {  "fast",    64,   520,  true,   false },  // rapid repositioning           [LIVE]
};
enum SpeedClass : uint8_t { SPEED_SLOW = 0, SPEED_MID = 1, SPEED_FAST = 2 };

static constexpr uint8_t  TMC_TOFF        = 5;    // chopper off-time            [LIVE]
static constexpr uint16_t TMC_HOLD_mA     = 400;  // hold current between moves  [VENDOR/STOCK]

// ----------------------------------------------------------------------------
// 6. HOMING (sensorless StallGuard + sensor cross-check)  [LIVE/STOCK]
//    Routine: drive into the bottom stop, then the left stop, detect TMC stall,
//    back off, then refine against the sensor grid, then zero.
//    SGTHRS/TCOOLTHRS are load- and voltage-dependent — the stock firmware
//    measures them; start mid-range and tune on the unit.
// ----------------------------------------------------------------------------
static constexpr uint8_t  HOMING_SGTHRS      = 30;   // TUNE: StallGuard sensitivity (0..255)
static constexpr uint32_t HOMING_TCOOLTHRS   = 0xFFFFF; // TUNE: speed below which SG is active
static constexpr int32_t  HOMING_BACKOFF     = 75;   // 1/32 steps off the hard stop [STOCK]
static constexpr int32_t  HOMING_TOLERANCE_M = 384;  // position-match tolerance    [LIVE]
// Stock crosses 119 mm in 2.4 s while homing: 50 mm/s. [LIVE] 1/32 steps per second.
static constexpr int32_t  HOMING_SEEK_SPEED  = 8000;

// ----------------------------------------------------------------------------
// 7. BATTERY  [LIVE — "RAW VBAT" vs "Max Battery: 3200"]
//    12-bit ADC read via the battery mux; percent = raw / BATTERY_FULL_RAW.
//    Reads are rate-limited/smoothed by the firmware; we do the same.
// ----------------------------------------------------------------------------
static constexpr uint16_t BATTERY_FULL_RAW   = 3200;  // raw counts at full charge   [LIVE]
static constexpr uint16_t BATTERY_EMPTY_RAW  = 2100;  // TUNE: raw counts at empty
static constexpr uint16_t BATTERY_MIN_MOVE_PCT = 10;  // refuse motion below this %

// ----------------------------------------------------------------------------
// 8. MISC
// ----------------------------------------------------------------------------
static constexpr uint8_t  BUZZER_PIN         = 25;    // LEDC                        [VENDOR]
static constexpr uint32_t SAFETY_IDLE_MS     = 30000; // disable magnet+motors idle  [STOCK]
static constexpr float    TRAJ_POINT_SPACING = 0.5f;  // squares between path points [STOCK]