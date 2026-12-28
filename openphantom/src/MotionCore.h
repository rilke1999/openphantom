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
#include "BatteryMeter.h"
#include "LineMover.h"
#include "StallDetector.h"
#include "Kinematics.h"
#include "PathPlanner.h"
#include "Sensors.h"
#include "Settings.h"
#include <atomic>
#include <functional>

using kinematics::BoardPos;

enum class CmdType : uint8_t { Home, MoveSquare, Play, GotoXY, Magnet, SetSpeed, AutoSetup, Centre, Find, King, Stop,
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
    char    target[92];                           // AutoSetup: "startpos" or a FEN. Find: the squares in this order, a1 = 1, 0 at the end
    uint64_t squares;                             // Centre, Play: pieces the game expects before it, bit 0 = a1. Play: 0 = do not look. Find: what the sensors see
    bool    mate;                                 // King: shake it more, and take it off the board
    bool    unseen;                               // Centre: only those no sensor sees
    struct Trip { int8_t from, to; } trips[2];    // Centre: the last moves, a1 = 0; from == to: none. See centrePieces()
    int     ply;                                  // Play: which half-move of the game it is, from 1; 0 = none
    uint32_t id;                                  // to match results over the API
};

struct MotionState {
    bool      homed = false;
    bool      busy  = false;
    BoardPos  pos   = {0, 0};
    const char* phase = "idle";    // idle, homing, moving, snapping, centring, searching
    const char* error = nullptr;   // why the last command failed
    uint32_t  lastCmdId = 0;
    int       queued = 0;
    int       battery = -1;        // percent, -1 = unknown
    bool      wall = false, charging = false, charged = false;   // external power, and the charger
};

class MotionCore {
public:
    Matrix look();                                       // the board as the game sees it; from outside only before startTask()
    explicit MotionCore(Settings& s);

    bool begin();          // drivers, sensors, magnet. False: a driver is silent.
    void startTask();      // call after onEvent()

    bool enqueue(const Command& c);     // any task; false if the queue is full
    MotionState state();
    Matrix board();                     // last scan, in board orientation
    // Where a Play or King command has put the taken piece, in the squares of the game. Commands can be
    // queued, so several may be on their way at once. `from` counts what has been fetched already.
    struct Taken { uint32_t id = 0; int8_t f = 0, r = 0; };
    bool taken(uint32_t& from, Taken& out);
    String lastHit() ;                    // the last stop by load in a move, as JSON
    String lastHome();                    // each contact of the last homing, and what the sensor said
    bool driversAnswered() const { return tmc_.answered(); }
    bool mayHomeByItself();             // after this kind of start, on this board, and nobody was faster

    // Event sink (WebSocket). publish() lets other modules use the same stream.
    using EventFn = std::function<void(const char* json)>;
    void onEvent(EventFn fn) { eventFn_ = fn; }
    void onConsole(EventFn fn) { consoleFn_ = fn; }
    void onRest(std::function<void()> fn) { restFn_ = fn; }      // called again and again while nothing moves: may write to flash
    void publish(const char* json) { if (eventFn_) eventFn_(json); if (consoleFn_) consoleFn_(json); }

private:
    // All of these run inside the motion task and report problems with fail().
    // Distances are in mm from the board centre unless they say squares.
    enum class End : uint8_t { Arrived, Hit, Failed };

    bool home();
    bool homeSide(int dx, int dy, int magnet, int file, int rank, bool sure);
    bool magnetSeen(int magnet, int file, int rank);
    bool jog(float dx, float dy);
    void driverInfo();
    bool playMove(const Command& c);
    bool centrePieces(const Command& c);
    bool findPiece(const Command& c);
    bool pullTo(float px, float py, bool seen);
    bool pullFromCorners(int magnet, float cx, float cy);
    bool pullAlongLane(int f, int r);
    bool kingInTrouble(int f, int r, bool mate, uint32_t id);
    int  magnetFor(float px, float py) const;
    bool carry(int ff, int fr, int tf, int tr, SpeedClass s, bool game, bool blind = false);
    bool haul(float x, float y, const path::Point* p, int n, SpeedClass s, bool game);
    bool clearToLane(int f, int r, SpeedClass s, bool game, uint32_t id = 0);
    bool autoSetup(const char* target);

    // Moving. travel() and shift() stop at an obstacle and report "blocked";
    // seek() expects one. Each raises the current first; rest() lowers it.
    bool travel(float x, float y, float mm_s, float gain);           // homed only
    bool shift(float dx, float dy, float mm_s, float gain);
    End  seek(float dx, float dy, float mm_s);
    End  run(StallDetector::Rule rule = StallDetector::Rule::Move);                                // what line_ has been given
    linemover::Leg leg(float dx, float dy) const;
    bool hitSomething(const long from[2], StallDetector::Rule rule);     // called all the time while moving
    void setTier(const DriveTier& t);
    void power();                              // full current of the tier
    void rest();                               // low current, for standing still
    void setPosition(float x, float y);
    float x() const { return (pos_[1] - pos_[0]) / 2.0f / perMm(); }
    float y() const { return (pos_[1] + pos_[0]) / 2.0f / perMm(); }
    void setMagnet(int m);                     // 1..4, 0 = all off
    void idle();
    Matrix scanBoard();
    void refreshBoard();
    void readPower();
    void setPhase(const char* p);
    bool fail(const char* why) { if (!error_) error_ = why; return false; }

    float stepsPerSquare() const { return settings_.get(Set::StepsPerSquare) * (float)tier_.microsteps / 32.0f; }
    float perMm() const { return stepsPerSquare() / magnets::SQUARE_MM; }
    SpeedClass speed() const { return (SpeedClass)settings_.get(Set::Speed); }

    Settings&    settings_;
    HardwareTMC  tmc_;
    linemover::LineMover line_;
    long         pos_[2] = {0, 0};             // steps of motors A and B, 0 at the board centre
    Sensors      sensors_;

    MotionState  state_;                       // guarded by lock_
    Taken        taken_[16]; uint32_t takenCount_ = 0;      // guarded by lock_
    char         lastHit_[160] = "";           // guarded by lock_
    char         lastHome_[200] = "";          // likewise
    Matrix       board_;                       // guarded by lock_
    const char*  error_ = nullptr;
    DriveTier    tier_ = SPEEDS[SPEED_HOMING].setup;   // as set in the drivers
    bool         resting_ = true;
    StallDetector stall_[2] = { StallDetector(STALL_JUMP), StallDetector(STALL_JUMP) };
    LoadDip dip_;
    uint32_t     loadSeq_ = 0, heardMs_ = 0;   // the last load reading, and when it came
    bool         blind_ = false;               // the readings have stopped
    uint32_t     lastActivityMs_ = 0, lastScanMs_ = 0, lastPowerMs_ = 0;
    BatteryMeter battery_;
    std::atomic<bool> abort_{false};

    QueueHandle_t     queue_ = nullptr;
    SemaphoreHandle_t lock_  = nullptr;
    EventFn           eventFn_, consoleFn_;
    std::function<void()> restFn_;

    static void taskTrampoline(void* self);
    void taskLoop();
    void execute(const Command& c);
    void turn(Command& c) const;
};
