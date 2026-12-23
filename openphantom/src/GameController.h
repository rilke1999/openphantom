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
#include "MotionCore.h"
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
    const char* newGame(const char* fen);              // nullptr = normal start
    const char* play(const char* move, bool physical);
    const char* engineSet(const char* name, int32_t v, bool dryRun);
    void wake();                                       // settings changed: think again

    uint64_t pieces();                                 // squares with a piece, bit 0 = a1
    void gameJson(JsonObject o);
    void engineJson(JsonObject o);

private:
    static constexpr int HISTORY = 400;                // half-moves replayed to the engine
    static constexpr int MAX_ENGINE_SETTINGS = 24;

    MotionCore& core_;
    Settings&   settings_;
    SemaphoreHandle_t lock_ = xSemaphoreCreateMutex(); // guards everything down to gen_

    chess::Board  board_, start_;                      // start_ + hist_ = board_
    op_move_t     hist_[HISTORY];
    int           moves_ = 0;
    uint64_t      keys_[101];                          // positions since the last pawn move or capture
    int           nkeys_ = 0;
    chess::Result result_ = chess::Result::Ongoing;
    char          last_[6] = "", lastBy_[8] = "";
    const char*   opening_ = nullptr;                  // its name, if Simon knows it
    chess::MoveDetector detector_{12};                 // 12 ticks = 0.6 s at rest
    const char*   engineError_ = nullptr;
    std::atomic<uint32_t> gen_{0};                     // changes whenever a search is out of date
    std::atomic<bool>     thinking_{false};

    // Engine: memory and a copy of its settings table, read once at begin().
    void*   arena_ = nullptr;
    size_t  arenaBytes_ = 0;
    bool    engineReady_ = false;
    int     engineSettings_ = 0;
    const simon_setting_t* def_[MAX_ENGINE_SETTINGS];
    std::atomic<int32_t>   val_[MAX_ENGINE_SETTINGS];

    void commit(const chess::Move& m, const char* by, bool physical);   // holds lock_
    void resetHistory();
    void watchBoard();
    void think();
    bool engineTurn() const;
    bool homeByItself(const MotionState& m) const;
    static void taskTrampoline(void* self);
};
