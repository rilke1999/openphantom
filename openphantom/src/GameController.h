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
#include "FamousGames.h"
#include "GameArchive.h"
#include "GameJournal.h"
#include "MotionCore.h"
#include "Lane.h"
#include "Position.h"
#include "Sound.h"
#include "StartSign.h"
#include <simon_clock.h>
#include "Settings.h"
#include "simon.h"
#include <simon_coach.h>
#include <ArduinoJson.h>
#include <memory>
#include <vector>

class GameController {
public:
    GameController(MotionCore& core, Settings& s) : core_(core), settings_(s) {}

    // The game that was running when the power went. Before begin(). False if there is none
    bool restore();
    bool standsAs(const Matrix& seen) const;           // exactly the pieces of this game; only before startTask()

    // Reserve the engine's memory. Call BEFORE WiFi starts: it needs one large
    // block, and there is none left afterwards.
    void begin();
    void startTask();

    // These return nullptr if all is well, else a short error code. Any task.
    const char* newGame(const char* fen, const char* clock = nullptr, bool tidy = true, uint8_t kind = 0);     // nullptr = normal start; no clock. tidy: the motors set up the pieces. kind: ONLINE, PRACTICE or 0
    // Back to the starting position with every piece on its own square. False if the board does not know
    // which piece is which, because they do not stand as in the game, or if there is nothing to do.
    bool setUpStart();
    // "e2e4" or notation, "Nf3". at: how many half-moves the caller believes have been made, -1 = does not say. A move that
    // is in the game already at that place is not played again (a client that has lost the answer repeats it), a late one is refused.
    struct Played { int ply = 0; uint32_t id = 0; bool repeated = false; };       // which half-move it is; id: of the movement, 0 = none
    const char* play(const char* move, bool physical, int at, Played& done);
    bool thinking() const { return thinking_; }        // Simon, on his own time; any task
    int ply() const { return ply_; }                   // half-moves made in this game; any task
    // The last moves never happened, and the motors put the pieces back, the taken ones too.
    // 0 = until the person is to move again; tidy = false: a person puts them back.
    const char* takeback(int halfMoves, bool tidy, int at = -1);       // at: as in play()
    // The show: the board plays famous games by itself (FamousGames.h). Everything in it is optional.
    struct ShowOrder { const char* action = nullptr; const uint8_t* list = nullptr; int count = 0, position = 0, repeat = -1, seconds = -1, autoplay = -1; };
    const char* show(const ShowOrder& o);
    void showJson(JsonObject o);
    // A game to be replayed. On "bad_pgn" where says which move
    const char* load(const char* pgnText, String& where);
    const char* resign(int side);                      // 0 = white, 1 = black, -1 = the person
    void players(const char* white, const char* black);     // their names, for this game and the next; nullptr = as before, "" = unknown
    // A game on a server: Simon neither plays nor helps, and the server says when it is over
    const char* finish(const char* result, const char* winner);
    const char* draw();                                // two people agree on it; Simon says yes or "draw_declined"
    const char* review(uint32_t id);                   // Simon judges every move, a little at a time: of the finished game (0) or of a kept one
    const char* playOn();                              // no, the blunder stays: Simon need not wait
    const char* hint();                                // Simon looks for the best move at full strength; the answer is in gameJson()
    const char* engineSet(const char* name, int32_t v, bool dryRun);
    // The motors carry every piece to the other end, and Simon takes the other colour: one
    // plays the other side without turning the board. Again after an interruption: goes on.
    const char* changeSides();
    void sortFrom(const pieces::Position& now);        // the pieces stand like this; put them where the game has them
    void sortLater() { signLeft_ = true; }             // pawns chose the radio, but not every piece was seen: look again after centring
    void sensorTest(bool on) { testFrom_ = on ? millis() | 1 : 0; pause(); }      // a person tries the sensors: no moves, no motors
    bool testing() const { const uint32_t t = testFrom_; return t && millis() - t < 15 * 60000; }
    void networkReady(bool yes) { if (!yes) joinedAt_ = 0; else if (!joinedAt_) joinedAt_ = millis() | 1; }     // homing at start waits for it
    void pause();                                      // Stop: Simon waits until something happens
    void wake();                                       // settings changed: think again

    Sound&       sound()   { return sound_; }
    GameArchive& archive() { return archive_; }        // the finished games
    RecordPtr record() { return snapshot(true); }      // the running one, or the one just finished

    Command centring();                                // for the motors: every piece to the middle of its square
    void gameJson(JsonObject o);
    void movesJson(JsonObject o);
    static String moveList(const pgn::Record& g);      // "e2e4 e7e5"
    void reviewJson(JsonObject o);
    void engineJson(JsonObject o);

private:
    static constexpr int WORTH_KEEPING = 4;            // half-moves of a game that was broken off
    static constexpr int MAX_ENGINE_SETTINGS = 24;

    MotionCore& core_;
    Settings&   settings_;
    SemaphoreHandle_t lock_ = xSemaphoreCreateMutex(); // guards everything down to gen_

    chess::Board  board_;
    pgn::Record   game_{};                             // its start and moves lead to board_
    std::atomic<int> ply_{0};                          // like game_.count, but goes on when the record is full
    struct Moved { int ply; uint32_t id; } moved_[4] = {};   // the movements of the last half-moves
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
    GameJournal   journal_;                            // the running game in flash
    uint32_t      used_[GameJournal::RECENT] = {};     // time for each of the last half-moves
    bool          anew_ = true;                        // more has changed than a move can tell
    bool          resumed_ = false;                    // this game comes from the journal, and nobody has moved since
    void save();                                       // motion task, motors at rest
    std::atomic<uint32_t> gen_{0};                     // changes whenever a search is out of date
    std::atomic<bool>     thinking_{false};

    // Engine: memory and a copy of its settings table, read once at begin().
    void*   arena_ = nullptr;
    size_t  arenaBytes_ = 0;
    bool    engineReady_ = false;
    int     engineSettings_ = 0, levelSetting_ = -1;
    const simon_setting_t* def_[MAX_ENGINE_SETTINGS];
    std::atomic<int32_t>   val_[MAX_ENGINE_SETTINGS];

    struct { uint32_t nodes = 0, micros = 0; int depth = 0, score = 0; bool book = false; } searched_;     // the last search; guarded by lock_
    bool        drawOk_ = false;                       // Simon would take a draw now, by its last move
    // A hint for the person: asked for, and the answer as long as nobody has moved
    struct Hint { bool wanted = false, there = false; chess::Move move; char san[8] = ""; char why[3][48]; int reasons = 0, score = 0, mate = 0; } hint_;
    // The review of a finished game: what Simon says about each move so far
    struct Judged { uint16_t better = 0; int16_t score = 0; char verdict = '-'; };     // score: after the move, for White
    struct Review { bool running = false; int done = 0; uint32_t id = 0; RecordPtr game; std::unique_ptr<Judged[]> moves; } review_;
    bool reviewStep(const MotionState& m);
    bool mayThink(const MotionState& m) const;         // it is Simon's turn, and he can; holds lock_
    int  judge(const char* fen, int halfMoves, uint32_t gen, simon_judge_t& j);     // the last of them; 1 = done, 0 = interrupted; game task only
    // The coach: the person has blundered, and Simon waits for a while before he answers
    struct Warning { int ply = 0; bool on = false; uint16_t better = 0; uint32_t since = 0; } warning_;
    bool warned();
    int  hopeless_ = 0;                                // Simon's moves in a row that he made in a lost position
    int  tellGame(const char* fen, int halfMoves);      // to Simon, from hist; game task only
    // Thinking on the person's time: what he expects the person to play, and his answer to it. Game task only.
    struct Ponder { bool on = false; uint32_t gen = 0, since = 0, sum = 0; int n = 0; char guess[6] = ""; } ponder_;
    bool ponder();                                     // for about 45 ms; false = there is nothing to think about
    uint32_t gameSum(const char* fen, int halfMoves) const;     // of the game in hist and of his settings
    std::atomic<int> gameOver_{2};                     // how the game against Simon ended for the person, 2 = nothing to tell
    void tellSimon();

    // The chess clock: Simon's own (simon_clock.h). It stands still while the motors run.
    simon_clock_t clock_;
    const simon_time_preset_t* timing_ = nullptr;      // nullptr = no clock
    const simon_time_preset_t* timingFor(const char* clock);        // by name, or a clock as "10+5"; nullptr = there is no such; holds lock_
    simon_time_preset_t ownTiming_{};                  // a clock as "10+5"; its name and title:
    char          ownName_[16] = "", ownTitle_[40] = "";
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
    std::atomic<uint32_t> joinedAt_{0};
    uint32_t              blindAt_ = 0;                // when homing was repeated because no load could be read...
    bool                  blindTried_ = false;         // ...and it has not succeeded since
    bool homeAgain(const MotionState& m);
    std::atomic<bool>     paused_{false};
    pieces::Position      sortNow_, sortBefore_;
    int                   sortTries_ = 0;
    bool                  signLeft_ = false;
    bool                  sortOnlyIf_ = false;        // give up quietly if the pieces do not stand as expected
    bool                  laneSeen_ = false;
    Lane                  lane_;                       // where the taken pieces are
    // Taken pieces the motors are to carry away: which command, which piece. Moves can be queued.
    struct OnTheWay { uint32_t id; char piece; };
    std::vector<OnTheWay> onTheWay_;
    uint32_t              takenSeen_ = 0;
    void noteTaken();                                  // holds lock_
    bool                  sortLooked_ = false;         // unseen pieces have been searched for

    // The show. It plays its moves through commit() like everybody else
    static constexpr int SHOW_MAX = 50;
    struct Show {
        bool on = false, paused = false, autoplay = true, over = false;    // over: the game has ended, the next one waits
        uint8_t repeat = 1;                            // 0 the list once, 1 again and again, 2 the same game
        uint8_t list[SHOW_MAX]; int count = 0, at = 0;
        int seconds = 2, step = 0;                     // step: moves to make although it is paused
        uint32_t next = 0;                             // millis() of the next move
        int game() const { return list[at]; }          // 1 to famous::COUNT, 0 = the one that was sent as PGN
    } show_;
    pgn::Reader   sent_;                               // that one
    int  showLength() const;                           // half-moves of the game
    bool showMove(int n, chess::Move& m) const;
    chess::Board showBoard() const { return show_.game() ? chess::Board() : sent_.start; }
    const char* showTitle() const { return show_.game() ? famous::GAMES[show_.game() - 1].who : sent_.title; }
    void showStep();
    void showEvent(const char* what);
    char          promo_ = 0; int promoOn_ = 0;        // a pawn that the motors have to exchange for this piece, and its square
    bool          pawnThere_ = false;                  // the last move, by hand, was a promotion, and nobody has exchanged the pawn that we know of
    bool fetchPiece();
    void correctMove();
    void findPiece();                                  // a move by hand of which only the beginning has been seen; holds lock_
    uint32_t      findId_ = 0;                         // the search that is under way...
    uint64_t      findSeen_ = 0;                       // ...and what the sensors saw before it
    char          findFrom_[3] = "";
    pieces::Position standing() const;                 // the pieces of the game and the known ones in the lane; holds lock_
    const char* startGame(const chess::Board& b, const simon_time_preset_t* timing, bool tidy, uint8_t kind = 0);     // holds lock_
    const char* undo(int halfMoves, bool tidy);        // holds lock_
    void sortTo(const pieces::Position& now, const pieces::Position& before, bool onlyIf);          // holds lock_

    void commit(const chess::Move& m, const char* by, bool physical);   // holds lock_
    void sortStep();
    void sortSign();
    void repeatMove();
    void runClock();
    void stopClock();
    void keepClock();
    bool showKing();
    bool timeUp();                                     // holds lock_
    int  kingSquare() const;                           // of the side to move
    uint64_t onBoard() const;                          // pieces that should stand there; holds lock_
    bool boardFits(uint64_t seen) const;               // holds lock_
    bool boardFits() const { return boardFits(seen_); }
    void resetHistory();
    void playRecord();                                 // board_ and what belongs to it from game_
    void startRecord(uint8_t flags);
    bool online() const { return game_.flags & pgn::Record::ONLINE; }
    bool practice() const { return game_.flags & pgn::Record::PRACTICE; }     // an exercise: Simon keeps out, and it is not kept
    bool simonOn() const { return settings_.get(Set::EngineOn) && !online() && !practice(); }
    void keep() { if (!practice()) archive_.add(snapshot(false)); }
    bool goesOn() const { return game_.flags & pgn::Record::CONTINUED; }
    bool begun() const { return game_.count || goesOn(); }
    RecordPtr snapshot(bool lock);
    int32_t own(const char* name) const;               // one of the engine's settings
    int level() const { return levelSetting_ < 0 ? 0 : val_[levelSetting_].load(); }
    void watchBoard();
    void think(bool hint = false);
    void changed() { gen_++; hint_ = Hint(); warning_ = Warning(); if (!review_.id) review_ = Review(); }           // whatever was thought about is out of date; holds lock_
    void end(chess::Result why, char winner, const char* event);        // by word of mouth; holds lock_
    bool engineTurn() const;
    static void taskTrampoline(void* self);
};
