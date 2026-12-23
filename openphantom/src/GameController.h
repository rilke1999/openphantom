// SPDX-License-Identifier: MIT
// ============================================================================
//  GameController.h — the game: position, person, engine
// ----------------------------------------------------------------------------
//  Keeps the game position, notices moves made by hand on the board, asks the
//  engine for its moves and hands the physical part to MotionCore.
//
//  The engine may only be called from one task. That is the game task; the web
//  handlers never call it, they change state here and the task picks it up.
// ============================================================================
#pragma once
#include "ChessBoard.h"
#include "GameArchive.h"
#include "MotionCore.h"
#include "Lane.h"
#include "Position.h"
#include "Sound.h"
#include "StartSign.h"
#include <simon_clock.h>
#include "Settings.h"
#include "simon.h"
#include <ArduinoJson.h>

class GameController {
public:
    GameController(MotionCore& core, Settings& s) : core_(core), settings_(s) {}

    // Reserve the engine's memory. Call BEFORE WiFi starts: it needs one large
    // block, and there is none left afterwards.
    void begin();
    void startTask();

    // These return nullptr if all is well, else a short error code. Any task.
    const char* newGame(const char* fen, const char* clock = nullptr, bool tidy = true);     // nullptr = normal start; no clock. tidy: the motors set up the pieces
    const char* play(const char* move, bool physical);  // "e2e4" or notation, "Nf3"
    const char* resign(int side);                      // 0 = white, 1 = black, -1 = the person
    const char* engineSet(const char* name, int32_t v, bool dryRun);
    // The motors carry every piece to the other end, and Simon takes the other colour: one
    // plays the other side without turning the board. Again after an interruption: goes on.
    const char* changeSides();
    void sortFrom(const pieces::Position& now);        // the pieces stand like this; put them where the game has them
    void sortLater() { signLeft_ = true; }             // pawns chose the radio, but not every piece was seen: look again after centring
    void sensorTest(bool on) { testFrom_ = on ? millis() | 1 : 0; pause(); }      // a person tries the sensors: no moves, no motors
    bool testing() const { const uint32_t t = testFrom_; return t && millis() - t < 15 * 60000; }
    void pause();                                      // Stop: Simon waits until something happens
    void wake();                                       // settings changed: think again

    Sound&       sound()   { return sound_; }
    GameArchive& archive() { return archive_; }        // the finished games
    RecordPtr record() { return snapshot(true); }      // the running one, or the one just finished

    uint64_t pieces();                                 // squares with a piece, bit 0 = a1
    void gameJson(JsonObject o);
    void engineJson(JsonObject o);

private:
    static constexpr int WORTH_KEEPING = 4;            // half-moves of a game that was broken off
    static constexpr int MAX_ENGINE_SETTINGS = 24;

    MotionCore& core_;
    Settings&   settings_;
    SemaphoreHandle_t lock_ = xSemaphoreCreateMutex(); // guards everything down to gen_

    chess::Board  board_;
    pgn::Record   game_;                               // its start and moves lead to board_
    uint32_t      startMs_ = 0;                        // of the game
    uint64_t      keys_[101];                          // positions since the last pawn move or capture
    int           nkeys_ = 0;
    chess::Result result_ = chess::Result::Ongoing;
    char          last_[6] = "", lastBy_[8] = "";
    const char*   opening_ = nullptr;                  // its name, if Simon knows it
    chess::MoveDetector detector_{12};                 // 12 ticks = 0.6 s at rest
    const char*   engineError_ = nullptr;
    Sound         sound_;
    GameArchive   archive_;                            // has its own lock
    std::atomic<uint32_t> gen_{0};                     // changes whenever a search is out of date
    std::atomic<bool>     thinking_{false};

    // Engine: memory and a copy of its settings table, read once at begin().
    void*   arena_ = nullptr;
    size_t  arenaBytes_ = 0;
    bool    engineReady_ = false;
    int     engineSettings_ = 0, levelSetting_ = -1;
    const simon_setting_t* def_[MAX_ENGINE_SETTINGS];
    std::atomic<int32_t>   val_[MAX_ENGINE_SETTINGS];

    // The chess clock: Simon's own (simon_clock.h). It stands still while the motors run.
    simon_clock_t clock_;
    const simon_time_preset_t* timing_ = nullptr;      // nullptr = no clock
    char          winner_ = 0;                         // 'w', 'b', 0 = nobody (yet)
    enum class King : uint8_t { Calm, Check, Mate, Gone } king_ = King::Calm;    // to be shown, or gone

    // The last move the motors were given, in case it has to be made again
    Command       lastPlay_{};
    uint64_t      before_ = 0;                         // pieces before it
    bool          mayRepeat_ = false, repeat_ = false, checkPlay_ = false;
    uint32_t      nextId_ = 0x40000000;                // of our commands; those of the API count from 1
    bool          away_ = false;                       // in this game the real pieces have left the starting position
    int           setUp_ = 0;                          // how long the pieces have stood as at the start
    uint64_t      seen_ = 0;                           // what the sensors saw last

    // Sorting: one piece at a time from sortNow_ to the position of the game
    enum class Sort : uint8_t { No, Runs, Stopped };
    std::atomic<Sort>     sort_{Sort::No};
    std::atomic<bool>     sortWaits_{false};           // for a person: a piece lies between two squares
    std::atomic<bool>     noCentre_{false};            // whoever ends a sorting early does not expect the centring that was due
    std::atomic<uint32_t> testFrom_{0};
    std::atomic<bool>     paused_{false};
    pieces::Position      sortNow_, sortBefore_;
    int                   sortTries_ = 0;
    bool                  signLeft_ = false;
    bool                  sortOnlyIf_ = false;        // give up quietly if the pieces do not stand as expected
    Lane                  lane_;                       // where the taken pieces are
    bool                  sortLooked_ = false;         // unseen pieces have been searched for

    void commit(const chess::Move& m, const char* by, bool physical);   // holds lock_
    void sortStep();
    void sortSign();
    void repeatMove();
    void runClock(const MotionState& m);
    void keepClock();
    bool showKing();
    bool timeUp();                                     // holds lock_
    int  kingSquare() const;                           // of the side to move
    uint64_t onBoard() const;                          // pieces that should stand there; holds lock_
    bool boardFits() const;                            // holds lock_
    void resetHistory();
    RecordPtr snapshot(bool lock);
    int level() const { return levelSetting_ < 0 ? 0 : val_[levelSetting_].load(); }
    void watchBoard();
    void think();
    bool engineTurn() const;
    static void taskTrampoline(void* self);
};
