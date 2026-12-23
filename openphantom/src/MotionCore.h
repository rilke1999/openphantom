// SPDX-License-Identifier: MIT
// ============================================================================
//  MotionCore.h — the single owner of all motion, safety and board state
// ----------------------------------------------------------------------------
//  Everything that physically moves the board goes through here, and ONLY here.
//  Protocol adapters (REST, and later BLE) never touch the hardware directly;
//  they push Command structs into a thread-safe queue, and one FreeRTOS task
//  drains that queue and executes commands one at a time. This guarantees:
//    * no two moves ever overlap (which would corrupt carriage position);
//    * a consistent place to enforce safety (battery, homed, e-stop);
//    * a clean seam for unit-testing the geometry without hardware.
//
//  Coordinate system and CoreXY mixing live in Kinematics.h.
// ============================================================================
#pragma once
#include "config.h"
#include "Kinematics.h"
#include "HardwareTMC.h"
#include "Sensors.h"
#include <AccelStepper.h>
#include <functional>

using kinematics::BoardPos;

// --- Commands the adapters can enqueue -------------------------------------
enum class CmdType : uint8_t { Home, MoveSquare, GotoXY, Magnet, SetSpeed, AutoSetup, Stop };

struct Command {
    CmdType type;
    int     fromFile, fromRank;   // MoveSquare
    int     toFile, toRank;       // MoveSquare
    float   x, y;                 // GotoXY (board units)
    bool    magnetOn;             // Magnet
    uint8_t magnetPower;          // Magnet (0..100 %)
    SpeedClass speed;             // SetSpeed / per-move override
    char    target[72];           // AutoSetup ("startpos" or a FEN)
    uint32_t id;                  // for result correlation over the API
};

// --- Observable state (read by the adapters for /status, /board) -----------
struct MotionState {
    bool      homed = false;
    bool      busy  = false;
    BoardPos  pos   = {0, 0};
    SpeedClass speed = SPEED_MID;
    int       batteryPct = -1;
    const char* phase = "idle";   // "idle","homing","moving","snapping","safety"
    uint32_t  lastCmdId = 0;
};

class MotionCore {
public:
    MotionCore();

    // Bring up drivers, steppers, sensors, magnet pins. Call once from setup().
    bool begin();

    // Start the background motion task (pinned to core 1, away from WiFi/BT).
    void startTask();

    // Thread-safe: enqueue a command from any task/adapter. Returns false if the
    // queue is full. The command runs asynchronously; watch MotionState / events.
    bool enqueue(const Command& c);

    // Snapshot of current state (safe to call from other tasks).
    MotionState state();

    // Latest sensor occupancy (cached; refreshed after each settle).
    Matrix board();

    // Optional event sink: called from the motion task on phase changes and
    // detected board changes, so the REST WebSocket can push them live.
    using EventFn = std::function<void(const char* json)>;
    void onEvent(EventFn fn) { eventFn_ = fn; }

private:
    // --- primitives (run only inside the motion task) ----------------------
    bool home();                                   // StallGuard homing + sensor zero
    bool moveSquare(int ff,int fr,int tf,int tr,SpeedClass s); // transport a piece
    bool gotoBoard(const BoardPos& p, SpeedClass s, bool magnet); // raw carriage move
    void setMagnet(bool on, uint8_t power = 100);
    bool autoSetup(const char* target);            // diff vs target, snap pieces
    void applySafetyIdle();                        // disable magnet/motors when idle

    // CoreXY coordinated move to an absolute board position (blocking in-task).
    bool runTo(const BoardPos& p);

    // Seek one direction until StallGuard reports the end stop; returns steps moved.
    long seekToStall(int dirA, int dirB);

    void emit(const char* json);
    void refreshBoard();

    HardwareTMC tmc_;
    AccelStepper stepA_{AccelStepper::DRIVER, MOTOR_A_STEP_PIN, MOTOR_A_DIR_PIN};
    AccelStepper stepB_{AccelStepper::DRIVER, MOTOR_B_STEP_PIN, MOTOR_B_DIR_PIN};
    Sensors sensors_;

    MotionState state_;
    Matrix      board_;
    SpeedClass  speed_ = SPEED_MID;
    uint32_t    lastActivityMs_ = 0;

    QueueHandle_t queue_   = nullptr;
    SemaphoreHandle_t lock_ = nullptr;   // guards state_/board_ snapshots
    EventFn eventFn_;

    static void taskTrampoline(void* self);
    void taskLoop();
    void execute(const Command& c);
};
