// SPDX-License-Identifier: MIT
// ============================================================================
//  MotionCore.h — the single owner of all motion, safety and board state
// ----------------------------------------------------------------------------
//  Everything that physically moves the board goes through here, and ONLY here.
//  Everybody else (REST, the game, later BLE) pushes Command structs into a
//  thread-safe queue; one FreeRTOS task executes them one at a time. So
//    * no two moves ever overlap (which would corrupt the carriage position);
//    * there is one place to enforce safety (safe mode, homed, stop);
//    * the sensors are scanned by one task only.
//
//  Stop is the exception: it interrupts the running command at once and empties
//  the queue. The carriage may lose steps then, so it must be homed again.
//
//  Coordinates and CoreXY mixing: Kinematics.h. Routes: PathPlanner.h.
// ============================================================================
#pragma once
#include "config.h"
#include "HardwareTMC.h"
#include "Kinematics.h"
#include "PathPlanner.h"
#include "Sensors.h"
#include "Settings.h"
#include <AccelStepper.h>
#include <atomic>
#include <functional>

using kinematics::BoardPos;

enum class CmdType : uint8_t { Home, MoveSquare, Play, GotoXY, Magnet, SetSpeed, AutoSetup, Calibrate, Stop,
                               Jog, DriverInfo, RawScan };   // bring-up, see Console.h

struct Command {
    CmdType type;
    int8_t  fromFile, fromRank, toFile, toRank;   // MoveSquare, Play (0..9)
    int8_t  capFile, capRank;                     // Play: piece to clear first, 0 = none
    int8_t  rookFromFile, rookToFile;             // Play: castling, same rank, 0 = none
    float   x, y;                                 // GotoXY; Jog: how far (squares)
    int8_t  magnet;                               // Magnet: 1..4, 0 = off
    bool    blind;                                // MoveSquare: do not ask the sensors
    SpeedClass speed;                             // SetSpeed, moves
    char    target[92];                           // AutoSetup: "startpos" or a FEN
    uint32_t id;                                  // to match results over the API
};

struct MotionState {
    bool      homed = false;
    bool      busy  = false;
    BoardPos  pos   = {0, 0};
    const char* phase = "idle";    // idle, homing, moving, snapping, calibrating
    const char* error = nullptr;   // why the last command failed
    uint32_t  lastCmdId = 0;
    int       queued = 0;
};

class MotionCore {
public:
    explicit MotionCore(Settings& s);

    bool begin();          // drivers, sensors, magnet. False: a driver is silent.
    void startTask();      // call after onEvent()

    bool enqueue(const Command& c);     // any task; false if the queue is full
    MotionState state();
    Matrix board();                     // last scan, in board orientation
    bool driversAnswered() const { return tmc_.answered(); }

    // Event sink (WebSocket). publish() lets other modules use the same stream.
    using EventFn = std::function<void(const char* json)>;
    void onEvent(EventFn fn) { eventFn_ = fn; }
    void onConsole(EventFn fn) { consoleFn_ = fn; }
    void publish(const char* json) { if (eventFn_) eventFn_(json); if (consoleFn_) consoleFn_(json); }

private:
    struct Seek { bool stalled; float squares; int freeLoad; };

    // All of these run inside the motion task and report problems with fail().
    bool home();
    bool calibrate();
    bool jog(float dx, float dy);
    void driverInfo();
    bool playMove(const Command& c);
    bool carry(int ff, int fr, int tf, int tr, SpeedClass s, bool blind = false);
    bool haul(float x, float y, const path::Point* p, int n);
    bool clearToLane(int f, int r, SpeedClass s);
    bool autoSetup(const char* target);
    bool gotoBoard(const BoardPos& p);
    bool run();                                // to the targets already set
    Seek seekToStall(int dx, int dy);
    bool findStop(int dx, int dy);
    bool shift(float dx, float dy);            // relative, homed or not
    void setTier(SpeedClass s);
    void halt();
    bool cruising(float speed) { return max(fabsf(stepA_.speed()), fabsf(stepB_.speed())) > 0.97f * speed; }
    void setMagnet(int m);                     // 1..4, 0 = all off
    void idle();
    Matrix scanBoard();
    void refreshBoard();
    void setPhase(const char* p);
    bool fail(const char* why) { if (!error_) error_ = why; return false; }

    float stepsPerSquare() const { return settings_.get(Set::StepsPerSquare) * (float)microsteps_ / 32.0f; }

    Settings&    settings_;
    HardwareTMC  tmc_;
    AccelStepper stepA_{AccelStepper::DRIVER, MOTOR_A_STEP_PIN, MOTOR_A_DIR_PIN};
    AccelStepper stepB_{AccelStepper::DRIVER, MOTOR_B_STEP_PIN, MOTOR_B_DIR_PIN};
    Sensors      sensors_;

    MotionState  state_;                       // guarded by lock_
    Matrix       board_;                       // guarded by lock_
    const char*  error_ = nullptr;
    int          microsteps_ = 32;             // step positions count these
    SpeedClass   speed_ = SPEED_MID;
    uint32_t     lastActivityMs_ = 0, lastScanMs_ = 0;
    bool         holding_ = false;
    std::atomic<bool> abort_{false};

    QueueHandle_t     queue_ = nullptr;
    SemaphoreHandle_t lock_  = nullptr;
    EventFn           eventFn_, consoleFn_;

    static void taskTrampoline(void* self);
    void taskLoop();
    void execute(const Command& c);
};
