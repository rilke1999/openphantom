// SPDX-License-Identifier: MIT
// ============================================================================
//  PhantomLink.h: the language of the original phone app, without any hardware
// ----------------------------------------------------------------------------
//  The app writes to and reads from Bluetooth "characteristics". What they are for:
//  docs/API.md. How the original firmware answers: docs/BLE-BEHAVIOUR.md.
//
//  Link gets what the app wrote (written) and, about 20 times a second, how the board
//  stands (tick). It answers through Port. Nothing here waits, so everything can be
//  tested on a computer (test/native).
//
//  The board does not know the rules of chess in this mode, just like the original: it
//  reports what a hand did, and the app says whether that was allowed.
// ============================================================================
#pragma once
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>
#include "FamousGames.h"
#include "Position.h"

namespace phantom {

enum class Char : uint8_t { Version, SelectMode, State, Speed, Sound, Rotation, Battery, FactoryReset, Matrix, Diagnostic, Update, Voice,
                            Playlist, PlaylistDb, PlaylistSync, PlaylistDelete, Game, Sculpture, Log, LogControl, SlideDelay, Count };
enum : uint8_t { READ = 1, WRITE = 2, NOTIFY = 4 };
struct CharDef { Char id; const char* uuid; const char* name; uint8_t can; const char* value; };

static constexpr const char* SERVICE = "fd31a840-22e7-11eb-adc1-0242ac120002";
// All of the original's, in its order; same order as enum Char. Those we do not use take
// what is written and give it back, as the original does.
static const CharDef CHARS[] = {
    { Char::Version,        "392d9e66-937a-11ee-b9d1-0242ac120002", "VERSION",  READ | WRITE,          "0.3.3" },
    { Char::SelectMode,     "c08d3691-e60f-4467-b2d0-4a4b7c72777e", "MODE",     READ | WRITE | NOTIFY, "3" },
    { Char::State,          "acb6543c-92ca-11ee-b9d1-0242ac120002", "STATE",    READ | WRITE | NOTIFY, "" },
    { Char::Speed,          "acb646cc-92ca-11ee-b9d1-0242ac120002", "SPEED",    READ | WRITE,          "4" },
    { Char::Sound,          "acb64a32-92ca-11ee-b9d1-0242ac120002", "SOUND",    READ | WRITE,          "32,11110,0" },
    { Char::Rotation,       "b5a650ea-92ca-11ee-b9d1-0242ac120002", "ROTATION", READ | WRITE | NOTIFY, "0" },
    { Char::Battery,        "7b204548-40c4-11eb-adc1-0242ac120002", "BATTERY",  READ | NOTIFY,         "-" },
    { Char::FactoryReset,   "b583ff00-b77a-42f5-a53f-a9bf4c291d80", "RESET",    WRITE | NOTIFY,        "" },       // does nothing
    { Char::Matrix,         "1b034927-77e8-433e-ac4c-27302e5e853f", "MATRIX",   READ | NOTIFY,         "" },
    { Char::Diagnostic,     "1b034928-77e8-433e-ac4c-27302e5e853f", "DIAG",     READ | NOTIFY,         "" },
    // The app would write the original firmware here, over ours. We take nothing.
    { Char::Update,         "93601602-bbc2-4e53-95bd-a3ba326bc04b", "UPDATE",   READ | WRITE | NOTIFY, "" },
    { Char::Voice,          "3e42feb6-7c91-4e17-a1ed-31b51840613f", "VOICE",    READ | WRITE,          "" },
    { Char::Playlist,       "4f1c9720-939a-11ee-b9d1-0242ac120002", "PLAYLIST", READ | WRITE | NOTIFY, "" },
    { Char::PlaylistDb,     "a00125d2-cf9e-494a-b834-6dad6360729c", "PL-DB",    READ | WRITE | NOTIFY, "" },
    { Char::PlaylistSync,   "ea41f202-d149-4a1d-80a7-09b4a613be7f", "PL-SYNC",  READ | WRITE | NOTIFY, "" },
    { Char::PlaylistDelete, "855fce26-94df-4b3f-b5a8-735a85d220fe", "PL-DEL",   WRITE | NOTIFY,        "" },
    { Char::Game,           "cc68a66e-3bfa-4614-a77f-f46954a4c103", "GAME",     READ | WRITE | NOTIFY, "" },
    { Char::Sculpture,      "7eeaef37-1078-4462-9fcc-1a2a1152da45", "SCULPT",   READ | WRITE | NOTIFY, "" },
    { Char::Log,            "250e79ac-f0d7-43cc-ad6a-63544b5c6663", "LOG",      READ | WRITE | NOTIFY, "" },
    { Char::LogControl,     "8214eea7-9748-4b70-809b-5a45b6096ccc", "LOGCTL",   READ | WRITE,          "0" },
    { Char::SlideDelay,     "b5a650ea-92ca-11ee-b9d1-0242ac120004", "SLIDE",    READ | WRITE,          "250" },
};
static_assert(sizeof CHARS / sizeof *CHARS == (size_t)Char::Count, "one line per characteristic");

// The first byte of a GAME message
enum Op : uint8_t { START = 0, END = 1, MOVE = 2, HUMAN = 3, SCREEN = 4, TAKEBACK = 5, ACK = 6, CALIBRATE = 7, REPORT = 8,
                    SOUND = 9, SIDE = 10, ASSIST = 11, DONE = 12, CENTRE = 13, RESYNC = 14 };

// First byte of SCULPTURE, the show of famous games
enum Show : uint8_t { S_SETTINGS = 0, S_RUN = 1, S_PAUSE = 2, S_CHOOSE = 5, S_REPEAT = 6, S_SECONDS = 7, S_AUTOPLAY = 8, S_LIST = 9, S_STEP = 10,
                      S_UPLOADED = 11, S_SOUNDS = 12 };

// Squares as everywhere in this project: file and rank 1 to 8, 0 and 9 are the lane.
struct Step { int8_t ff = 0, fr = 0, tf = 0, tr = 0, cf = 0, cr = 0, rf = 0, rt = 0; };

using pieces::Position;

// "M e7-e5 E", "M f6xe4 E", also without the letters around it. False if it is no move.
inline bool parseStep(const char* t, const Position& p, Step& s) {
    if (*t == 'M') { t++; while (*t == ' ') t++; }
    auto square = [&](int8_t& f, int8_t& r) {
        if (t[0] < 'a' || t[0] > 'h' || t[1] < '1' || t[1] > '8') return false;
        f = (int8_t)(t[0] - 'a' + 1); r = (int8_t)(t[1] - '0'); t += 2; return true;
    };
    Step q;
    if (!square(q.ff, q.fr)) return false;
    const bool takes = *t == 'x';
    if (*t != '-' && *t != 'x') return false;
    t++;
    if (!square(q.tf, q.tr) || (*t && *t != ' ') || (q.ff == q.tf && q.fr == q.tr)) return false;
    const char piece = p.at[q.fr][q.ff];
    if (p.at[q.tr][q.tf]) { q.cf = q.tf; q.cr = q.tr; }                            // whatever the sign says
    else if (takes && (piece | 32) == 'p' && p.at[q.fr][q.tf]) { q.cf = q.tf; q.cr = q.fr; }   // en passant
    if ((piece | 32) == 'k' && q.ff == 5 && q.fr == q.tr && abs(q.tf - q.ff) == 2) {
        const int8_t rook = q.tf > q.ff ? 8 : 1;                                   // castling: the king's move
        if ((p.at[q.fr][rook] | 32) == 'r') { q.rf = rook; q.rt = (int8_t)(q.tf > q.ff ? 6 : 4); }
    }
    s = q;
    return true;
}
inline void apply(Position& p, const Step& s) {
    if (s.cf) p.at[s.cr][s.cf] = 0;
    p.at[s.tr][s.tf] = p.at[s.fr][s.ff]; p.at[s.fr][s.ff] = 0;
    if (s.rf) { p.at[s.fr][s.rt] = p.at[s.fr][s.rf]; p.at[s.fr][s.rf] = 0; }
}

// How the board stands, for tick()
struct World {
    uint32_t now = 0;                                  // ms
    bool     homed = false, busy = false;              // busy: something moves or is about to
    uint32_t doneId = 0;                               // the last finished command...
    bool     ok = true;                                // ...and whether it worked
    bool     seen[10][10] = {};                        // [rank][file]
    int      battery = -1; bool wall = false, charging = false, charged = false;
};

// What Link can ask for. play() and the others return the id that World::doneId will show.
struct Port {
    virtual ~Port() {}
    virtual void     notify(Char c, const std::string& v) = 0;
    virtual void     value(Char c, const std::string& v) = 0;    // what a read returns
    virtual uint32_t play(const Step& s) = 0;
    virtual uint32_t carry(int ff, int fr, int tf, int tr) = 0;  // one piece to a free square, lane included
    virtual uint32_t arrange(const char* fen) = 0;               // without knowing which piece is which
    virtual uint32_t home() = 0;
    virtual uint32_t centre(uint64_t squares, bool onlyUnseen) = 0;
    virtual void     restart() = 0;
    virtual void     toWifi() = 0;                               // change the radio, which restarts the board
    virtual void     speed(int s) = 0;
    virtual void     beep(int kind) = 0;
};

// Finds the move a hand has made by comparing what the sensors see with the position.
// It does not judge: any piece may go anywhere.
class HandMove {
public:
    void reset() { lifted_ = 0; stable_ = 0; last_ = ~0ULL; }
    // 1: a move (in s), 0: nothing or not finished, -1: something at rest that is no move
    int feed(const Position& p, const bool seen[10][10], Step& s) {
        uint64_t now = 0;
        for (int i = 0; i < 64; i++) if (seen[i / 8 + 1][i % 8 + 1]) now |= 1ULL << i;
        const uint64_t want = p.squares();
        lifted_ |= want & ~now;
        if (now != last_) { last_ = now; stable_ = 0; return 0; }
        if (++stable_ < REST) return 0;
        const uint64_t gone = want & ~now, came = now & ~want;
        if (!gone && !came) { if (stable_ > 4 * REST) lifted_ = 0; return 0; }       // all back in place
        const int ng = __builtin_popcountll(gone), nc = __builtin_popcountll(came);
        auto first = [](uint64_t b) -> int { return __builtin_ctzll(b); };
        auto step = [&](int a, int b) { s = Step(); s.ff = (int8_t)(a % 8 + 1); s.fr = (int8_t)(a / 8 + 1); s.tf = (int8_t)(b % 8 + 1); s.tr = (int8_t)(b / 8 + 1); };
        auto piece = [&](int i) { return p.at[i / 8 + 1][i % 8 + 1]; };
        if (ng == 1 && nc == 1) {
            const int a = first(gone), b = first(came), rook = b > a ? a + 3 : a - 4;
            step(a, b);
            // Castling, king first: it counts as soon as the king stands
            if ((a == 4 || a == 60) && abs(b - a) == 2 && (piece(a) | 32) == 'k' && (piece(rook) | 32) == 'r') {
                s.rf = (int8_t)(rook % 8 + 1); s.rt = (int8_t)((a + b) / 2 % 8 + 1);
            }
            return 1;
        }
        // A capture: one square empty, and the piece on another one was lifted meanwhile
        if (ng == 1 && !nc) {
            const uint64_t hit = lifted_ & ~gone;
            int found = -1, n = 0;
            for (int i = 0; i < 64; i++) if (hit >> i & 1 && (piece(i) ^ piece(first(gone))) & 32) { found = i; n++; }
            if (n != 1) return 0;                                                    // it is in a hand, for as long as that likes
            step(first(gone), found); s.cf = s.tf; s.cr = s.tr;
            return 1;
        }
        if (ng == 2 && nc == 2) {                                                    // castling
            for (int k : { 4, 60 }) for (int side : { 1, -1 }) {
                const int rook = side > 0 ? k + 3 : k - 4;
                if (gone == (1ULL << k | 1ULL << rook) && came == (1ULL << (k + 2 * side) | 1ULL << (k + side))
                    && (piece(k) | 32) == 'k' && (piece(rook) | 32) == 'r') {
                    step(k, k + 2 * side); s.rf = (int8_t)(rook % 8 + 1); s.rt = (int8_t)((k + side) % 8 + 1);
                    return 1;
                }
            }
        }
        if (ng == 2 && nc == 1) {                                                    // en passant
            const int to = first(came);
            for (int a : { first(gone), 63 - (int)__builtin_clzll(gone) }) {
                const int b = first(gone ^ 1ULL << a);
                if ((piece(a) | 32) == 'p' && (piece(b) | 32) == 'p' && a / 8 == b / 8 && b % 8 == to % 8 && abs(a % 8 - b % 8) == 1 && abs(to / 8 - a / 8) == 1) {
                    step(a, to); s.cf = (int8_t)(b % 8 + 1); s.cr = (int8_t)(b / 8 + 1);
                    return 1;
                }
            }
        }
        return nc && stable_ > 8 * REST ? -1 : 0;
    }
private:
    static constexpr int REST = 12;                    // ticks without a change: 0.6 s
    uint64_t lifted_ = 0, last_ = ~0ULL;
    int      stable_ = 0;
};

inline std::string stepText(const Step& s) {
    char b[12];
    snprintf(b, sizeof b, "%c%d%c%c%d", 'a' + s.ff - 1, s.fr, s.cf ? 'x' : '-', 'a' + s.tf - 1, s.tr);
    return b;
}

// ---------------------------------------------------------------------------
// The session: what the app may do when, and what it is told. Behaves like the original
// (docs/BLE-BEHAVIOUR.md); where it differs on purpose: docs/BLUETOOTH.md.
// ---------------------------------------------------------------------------
class Link {
public:
    enum class State : uint8_t { Homing, Snapping, Home, Starting, SettingUp, WaitingSide, BoardPlaying, AppPlaying, Mismatch, Calibrating, SnapToCentre, Ending, Recalibrating, Running, Paused, ShowSetup };
    static const char* text(State s) {
        static const char* const T[] = { "Homing", "Snapping Pieces", "HOME", "Starting Game", "Setting Up", "Waiting Side", "Board Playing", "BLE Playing", "Managing Mismatch", "Calibrating", "Snap to Center", "Ending Game", "Recalibration", "Running", "Paused", "Setting Up" };
        return T[(int)s];
    }
    explicit Link(Port& p) : port_(p) { pos_.fromFen(START_FEN); }

    State state() const { return state_; }
    const Position& position() const { return pos_; }

    // The pieces do not stand as for a new game: put them there after homing (StartSign.h)
    void startsFrom(const Position& p) { pos_ = p; signed_ = true; }

    void begin() { port_.value(Char::State, text(state_)); phase(P_HOME); }

    // What the original sends as soon as somebody listens, or reads
    void subscribed(Char c) {
        if (c == Char::Sculpture) { tellShow(show_ && !paused_, at_); tellSettings(); }
        if (c == Char::Log) port_.notify(c, std::string(1, '\0'));
        // A lost connection does not end the game. The move the app may have missed comes again.
        if (c == Char::Game && asked_) askApp();
    }
    void wasRead(Char c) {
        if (c == Char::Playlist) for (const char* t : { "START", "1-2-3", "END" }) port_.notify(c, t);
    }

    void written(Char c, const std::string& v) {
        const char* t = v.c_str();
        switch (c) {
            case Char::Game:       if (!v.empty()) game((uint8_t)v[0], t + 1); break;
            case Char::SelectMode:
                if (v == "0") port_.restart();
                else if (v == "wifi") toWifi_ = true;                                     // ours, not the original's
                else if (*t == '3' && show_) leaveShow_ = true;
                else if (*t == '3' && inGame_) { leave(); enter(State::Home); }         // the pieces stay
                else if (*t == '1') startShow();
                else if (*t == '2' && suspended_) { suspended_ = false; enter(after_); }
                else if (*t == '7' && !inGame_ && !show_) fromMenu(State::SnapToCentre);
                else if (*t == '8' && !show_) fromMenu(State::Recalibrating);
                break;
            case Char::Sculpture:  if (!v.empty()) sculpture((uint8_t)v[0], v.substr(1)); break;
            case Char::Speed:      if (*t >= '1' && *t <= '5' && !t[1]) port_.speed(*t - '0'); break;
            case Char::SlideDelay: { const int ms = atoi(t); port_.value(c, std::to_string(ms < 0 ? 0 : ms > 1500 ? 1500 : ms)); break; }
            case Char::State:      port_.value(c, text(state_)); break;
            case Char::Version:    port_.value(c, CHARS[(int)c].value); break;
            case Char::Update:     port_.value(c, std::string(1, '\0')); break;
            default: break;                            // the radio side keeps it as a value
        }
    }

    // About every 50 ms
    void tick(const World& w) {
        const World was = w_;
        w_ = w;
        lane(was);
        if (w.now - batteryAt_ >= 5000 || !batteryAt_) battery();
        if (state_ == State::Home && w.now - homeAt_ >= 1000) { homeAt_ = w.now; port_.notify(Char::State, text(state_)); }
        if (state_ == State::WaitingSide && w.now - askedAt_ >= 600) { askedAt_ = w.now; ack(P_SIDE); }
        if (waiting_) {
            if (waiting_ != REFUSED && w.doneId != waiting_) return;
            const bool ok = waiting_ != REFUSED && w.ok;
            waiting_ = 0;
            finished(ok);
            return;
        }
        if (w.busy) return;
        if (toWifi_) { toWifi_ = false; port_.notify(Char::State, "Switching to WiFi"); port_.toWifi(); return; }
        if (w.now < pauseTo_) return;
        switch (state_) {
            case State::Homing:
                if (!w.homed) break;
                port_.notify(Char::State, "");
                enter(State::Snapping);
                if (signed_ && matches()) { signed_ = false; goal_.fromFen(START_FEN); nextTidy(Doing::Pawns); }
                else run(Doing::Snap, port_.centre(pos_.squares(), true));
                break;
            case State::Starting:
                port_.notify(Char::State, "Idle");
                enter(State::SettingUp);
                tidy(Doing::Arrange);
                break;
            case State::Mismatch: mismatch(was); break;
            case State::BoardPlaying: handTurn(); break;
            case State::AppPlaying:   appTurn(); break;
            case State::Running:
            case State::Paused:       showTurn(); break;
            default: break;
        }
    }

private:
    static constexpr const char* START_FEN = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR";
    static constexpr uint32_t REFUSED = 0xFFFFFFFF;    // the motion side did not take the command
    static constexpr size_t   MAX_MOVES = 8;           // sent by the app ahead of its turn
    // First number in the value of GAME; some are also sent after opcode 6, as a byte
    enum Phase : uint8_t { P_HOME = 0, P_ENDING = 1, P_SIDE = 3, P_PLAYING = 4, P_MISMATCH = 6, P_CENTRING = 7, P_TAKEBACK = 8, P_STARTED = 9, P_RESYNC = 10 };
    enum class Doing : uint8_t { Nothing, Pawns, Snap, Calibrate, Rehome, Centre, Arrange, Return, Play, Screen, Promote, Repair, Rook, Menu, ShowCentre, ShowMove, ShowTidy };
    enum class Why   : uint8_t { Start, TakeBack, Resync };        // what the pieces are arranged for
    enum class Next  : uint8_t { Nothing, Start, Return };         // waits for the running command

    // --- telling the app -----------------------------------------------------
    void enter(State s, bool always = false) {
        if (s == state_ && !always) return;
        state_ = s;
        homeAt_ = w_.now;
        port_.value(Char::State, text(s));
        port_.notify(Char::State, text(s));
    }
    void send(uint8_t op, const std::string& v = "") { port_.notify(Char::Game, std::string(1, (char)op) + v); }
    void phase(uint8_t p) { phase_ = p; port_.value(Char::Game, std::to_string(p) + "," + flags_); }
    void ack(uint8_t p) { phase(p); send(ACK, std::string(1, (char)p)); }
    void mode(const char* m) { port_.value(Char::SelectMode, m); port_.notify(Char::SelectMode, m); }
    void askApp() { send(HUMAN, "M 1 " + stepText(step_)); }
    void battery() {
        batteryAt_ = w_.now | 1;
        if (w_.battery < 0) return;
        char b[24];
        snprintf(b, sizeof b, "%d,%d,%d,%d", w_.battery, w_.wall, w_.charging, w_.charged);
        port_.value(Char::Battery, b); port_.notify(Char::Battery, b);
    }
    bool matches() const {
        for (int r = 1; r <= 8; r++) for (int f = 1; f <= 8; f++) if ((pos_.at[r][f] != 0) != w_.seen[r][f]) return false;
        return true;
    }
    // If all is well there are no pieces and no sensors, only the commas. In the sensor part
    // '0' is a piece and '1' an empty square.
    void report() {
        reportAt_ = w_.now;
        if (matches()) { send(REPORT, "CLEAN: Match.,,"); return; }
        send(REPORT, "ERROR: Chessboard and sensor matrix do not match.," + pos_.matrix() + "," + bits());
    }
    std::string bits() const {
        std::string b(100, '1');
        for (int i = 0; i < 100; i++) if (w_.seen[9 - i % 10][i / 10]) b[i] = '0';
        return b;
    }

    // --- what stands where ---------------------------------------------------
    // A taken piece appears on the lane, put there by the motors or by a hand: remember which
    // one it is, so that it can go back to its own square.
    void lane(const World& was) {
        for (int r = 0; r < 10; r++) for (int f = 0; f < 10; f++) {
            if (r % 9 && f % 9) continue;
            if (!w_.seen[r][f]) { if (!waiting_) pos_.at[r][f] = 0; }
            else if (!was.seen[r][f] && !pos_.at[r][f] && taken_) { pos_.at[r][f] = taken_; taken_ = 0; }
        }
    }
    void done(const Step& s) {
        apply(pos_, s);
        lane(World());                                 // it may stand on the lane already
        hand_.reset();
    }
    Position withLane(Position p) const {
        for (int r = 0; r < 10; r++) for (int f = 0; f < 10; f++) if (!(r % 9 && f % 9)) p.at[r][f] = pos_.at[r][f];
        return p;
    }

    // --- commands to the motion side -----------------------------------------
    void run(Doing d, uint32_t id) { doing_ = d; waiting_ = id ? id : REFUSED; }
    void announce(char piece, int ff, int fr, int tf, int tr) {
        auto file = [](int f) { return f % 9 ? (char)('a' + f - 1) : '?'; };           // ? is the lane at the rim
        auto rank = [](int r) { return r % 9 ? (char)('0' + r) : '?'; };
        char b[12]; snprintf(b, sizeof b, "%c %c%c-%c%c", piece, file(ff), rank(fr), file(tf), rank(tr));
        port_.notify(Char::State, b);
    }
    // Nothing the app has sent or asked before counts any more. A command that runs is
    // finished, so that every piece stands on a square and the carriage knows where it is.
    void leave() { asked_ = false; verdict_ = 0; appMoves_.clear(); screenMoves_.clear(); fixes_ = 0; stuck_ = false; inGame_ = false; suspended_ = false; show_ = false; next_ = Next::Nothing; }

    void newGame() {
        if (waiting_) { next_ = Next::Start; return; }
        pauseTo_ = w_.now + 350;
    }
    void end() {
        leave();
        enter(State::Ending);
        ack(P_ENDING);
        if (waiting_) next_ = Next::Return; else putBack();
    }
    void putBack() { goal_.fromFen(START_FEN); tidy(Doing::Return); }

    // --- the players' turns --------------------------------------------------
    void turn(bool hand, bool always = false) { phase(P_PLAYING); hand_.reset(); enter(hand ? State::BoardPlaying : State::AppPlaying, always); }
    bool autoCorrect() const {                         // the fourth flag
        int n = 0;
        for (char c : flags_) if (c != ',' && ++n == 4) return c != '0';
        return true;
    }

    void handTurn() {
        if (rook_) { bringRook(); return; }
        if (asked_) return;
        if (!screenMoves_.empty()) {                   // the player has moved on the phone's screen
            if (!ready()) return;
            verdict_ = 0;                              // the app's yes to its own move
            if (!play(screenMoves_, Doing::Screen)) accepted();
            return;
        }
        const int r = hand_.feed(pos_, w_.seen, step_);
        if (r < 0) { misfit(); return; }
        if (!r) return;
        const bool black = pos_.at[step_.fr][step_.ff] & 32;
        if (black != handBlack_) { takeBack(); return; }                // not the hand's piece: no message
        asked_ = true;
        askApp();
        if (verdict_) { const char v = verdict_; verdict_ = 0; judged(v); }           // it was here before the move
    }
    void judged(char v) {
        asked_ = false;
        if (v == '2') { takeBack(); return; }
        taken_ = step_.cf ? pos_.at[step_.cr][step_.cf] : 0;
        done(step_);
        // Castling is reported when the king stands. If no hand brings the rook, the board does.
        rook_ = step_.rf != 0;
        if (rook_) pauseTo_ = w_.now + 1500;
        else if (!promote(v, Doing::Nothing)) accepted();
    }
    void accepted() {
        rook_ = false;
        if (side_ == 0) { handBlack_ = !handBlack_; turn(true, true); }
        else turn(false);
    }

    // A pawn on the last rank becomes the piece of this letter, if one lies on the lane: the pawn goes there,
    // the piece comes from there. False: nothing to do, the pawn stays a pawn, as in the original.
    bool promote(char letter, Doing then) {
        const int f = step_.tf, r = step_.tr;
        const char pawn = pos_.at[r][f];
        if ((pawn | 32) != 'p' || r % 7 != 1 || !letter || !strchr("QBNRqbnr", letter)) return false;
        const char piece = (char)((letter | 32) - (pawn & 32 ? 0 : 32));
        bool there = false;
        goal_ = pos_;
        for (int q = 0; q < 10; q++) for (int g = 0; g < 10; g++)
            if (!(q % 9 && g % 9) && pos_.at[q][g] == piece) { goal_.at[q][g] = 0; there = true; }
        if (!there) return false;
        goal_.at[r][f] = piece;
        then_ = then; carries_ = 0;
        return nextOfTwo();
    }
    bool nextOfTwo() {
        int ff, fr, tf, tr;
        if (carries_++ >= 2 || !pieces::nextCarry(pos_, goal_, w_.seen, ff, fr, tf, tr)) return false;
        step_ = Step(); step_.ff = (int8_t)ff; step_.fr = (int8_t)fr; step_.tf = (int8_t)tf; step_.tr = (int8_t)tr;
        run(Doing::Promote, port_.carry(ff, fr, tf, tr));
        return true;
    }

    void bringRook() {
        const int r = step_.fr;
        const State then = side_ == 0 ? State::BoardPlaying : State::AppPlaying;
        if (matches()) accepted();
        else if (w_.seen[r][step_.rf] && !w_.seen[r][step_.rt]) { if (ready()) run(Doing::Rook, port_.carry(step_.rf, r, step_.rt, r)); }
        else if (w_.now - pauseTo_ > 10000) { rook_ = false; misfit(then); }           // it is in a hand, for a long time
    }

    // A failed move loses the zero point. Homes at most once: not again if that fails too.
    bool ready() {
        if (w_.homed) return true;
        run(Doing::Rehome, port_.home());
        return false;
    }

    void appTurn() {
        if (appMoves_.empty() || !ready()) return;
        if (!play(appMoves_, Doing::Play)) { send(DONE); turn(true); }                 // counts as played, as in the original
    }
    // The first move of a queue; false if it is no move
    bool play(std::vector<std::string>& queue, Doing d) {
        const std::string t = queue.front();
        queue.erase(queue.begin());
        Step s;
        // "M e7-e5 E": three words. The original takes any third word, not only E, but without
        // one it does not play the move.
        const size_t a = t.find_first_not_of(' ', 1), b = t.find(' ', a), c = t.find_first_not_of(' ', b);
        const bool complete = t.compare(0, 2, "M ") == 0 && b != std::string::npos && c != std::string::npos;
        if (!complete || !parseStep(t.c_str(), pos_, s) || !pos_.at[s.fr][s.ff]) return false;
        step_ = s;
        letter_ = t[c];
        taken_ = s.cf ? pos_.at[s.cr][s.cf] : 0;                        // now: it will be on the lane before the move is done
        run(d, port_.play(s));
        return true;
    }

    // --- board and position differ -------------------------------------------
    // The magnet takes a hand's move back; what it cannot, for example a taken piece, waits for the hand.
    void takeBack() {
        after_ = State::BoardPlaying;
        phase(P_MISMATCH);
        enter(State::Mismatch);
        fixes_ = 0;
        if (autoCorrect()) {
            const Step& s = step_;
            announce(pos_.at[s.fr][s.ff], s.tf, s.tr, s.ff, s.fr);
            if (s.rf && w_.seen[s.fr][s.rt]) fix_[fixes_++] = { s.rt, s.fr, s.rf, s.fr };
            fix_[fixes_++] = { s.tf, s.tr, s.ff, s.fr };
        }
        if (!fixes_) report();
    }
    void misfit(State then = State::BoardPlaying) {
        after_ = then;
        phase(P_MISMATCH);
        enter(State::Mismatch);
        report();
    }
    void mismatch(const World& was) {
        if (fixes_) {
            if (!ready()) return;
            const Carry c = fix_[--fixes_];
            if (w_.seen[c.fr][c.ff] && !w_.seen[c.tr][c.tf]) run(Doing::Repair, port_.carry(c.ff, c.fr, c.tf, c.tr));
            return;
        }
        if (matches()) {
            port_.notify(Char::State, text(State::Snapping));
            if (show_) { reportShow(); showAt_ = w_.now + 1000; enter(State::Running, true); return; }
            if (stuck_) { stuck_ = false; arranged(); return; }
            report();
            turn(after_ == State::BoardPlaying, true);
            return;
        }
        if (w_.now - reportAt_ >= 5000 || memcmp(was.seen, w_.seen, sizeof was.seen)) report();
    }

    // -----------------------------------------------------------------------
    // Every piece to its own square, one after the other
    // -----------------------------------------------------------------------
    void tidy(Doing d) {
        doing_ = d; carries_ = 0;
        // After a failed move the carriage may be anywhere: find zero again first
        homing_ = !w_.homed;
        if (homing_) { run(d, port_.home()); return; }
        fitted_ = d == Doing::Arrange && !matches();
        if (fitted_) { run(d, port_.arrange(goal_.fen().c_str())); return; }           // we do not know which piece is which
        if (d == Doing::Return && !matches()) { settled(d, false); return; }           // leave it to the person
        nextTidy(d);
    }
    void nextTidy(Doing d) {
        int ff, fr, tf, tr;
        if (carries_++ >= 100 || !pieces::nextCarry(pos_, goal_, w_.seen, ff, fr, tf, tr)) { settled(d, true); return; }
        announce(pos_.at[fr][ff], ff, fr, tf, tr);
        step_ = Step(); step_.ff = (int8_t)ff; step_.fr = (int8_t)fr; step_.tf = (int8_t)tf; step_.tr = (int8_t)tr;
        run(d, port_.carry(ff, fr, tf, tr));
    }
    void settled(Doing d, bool ok) {
        doing_ = Doing::Nothing;
        hand_.reset();
        if (d == Doing::Pawns) { run(Doing::Snap, port_.centre(pos_.squares(), true)); return; }
        if (d == Doing::Return) {
            ack(P_HOME);
            port_.notify(Char::State, "Idle");
            mode("3");
            port_.notify(Char::State, text(State::Ending));
            enter(State::Home);
            return;
        }
        pos_ = withLane(goal_);
        if (ok && matches()) { arranged(); return; }
        stuck_ = true;                                 // a person has to help
        misfit();
    }
    void arranged() {
        report();
        send(DONE);
        switch (why_) {
            case Why::Start:    ack(P_SIDE); askedAt_ = w_.now; enter(State::WaitingSide); break;
            case Why::TakeBack: ack(P_PLAYING); turn(handNext_); break;
            case Why::Resync:   port_.notify(Char::State, text(State::WaitingSide)); turn(true); break;
        }
    }
    // Another position during a game (opcodes 5 and 14); nonsense keeps the one there is
    void rearrange(const std::string& fen, Why why) {
        Position p;
        goal_ = p.fromFen(fen.c_str()) ? p : pos_;
        appMoves_.clear(); screenMoves_.clear();       // the new position has them already
        why_ = why; asked_ = false; verdict_ = 0; fixes_ = 0; rook_ = false; stuck_ = false;
        phase(why == Why::TakeBack ? P_TAKEBACK : P_RESYNC);
        port_.notify(Char::State, "Idle");
        enter(State::SettingUp);
        tidy(Doing::Arrange);
    }

    // --- opcodes ---------------------------------------------------------------
    void game(uint8_t op, const char* t) {
        const bool playing = state_ == State::BoardPlaying || state_ == State::AppPlaying || state_ == State::Mismatch;
        switch (op) {
            case START: {
                Position p;
                if (strlen(t) < 100 || !p.fromMatrix(t)) return;
                leave();
                inGame_ = true; rook_ = false;
                goal_ = p; why_ = Why::Start;
                handBlack_ = strstr(t + 100, ",B") != nullptr;
                mode("2");
                phase(P_STARTED);
                enter(State::Starting, true);
                newGame();
                break;
            }
            case END:  if (inGame_) end(); break;
            case MOVE:
            case SCREEN: {
                std::vector<std::string>& queue = op == MOVE ? appMoves_ : screenMoves_;
                if (inGame_ && *t && queue.size() < MAX_MOVES) queue.push_back(std::string(t).substr(0, 40));
                break;
            }
            case HUMAN:
                if (!*t || !strchr("12QBNRqbnr", *t)) return;              // a letter: yes, and the pawn becomes that piece
                if (asked_) judged(*t); else if (playing) verdict_ = *t;
                break;
            case SIDE:
                if (state_ != State::WaitingSide) { send(ACK, std::string(1, (char)P_PLAYING)); return; }
                ack(P_PLAYING);
                side_ = *t == '0' ? 0 : *t == '1' ? 1 : 2;
                asked_ = false; rook_ = false;
                turn(side_ != 2);
                break;
            case TAKEBACK: {                           // number, position, 1 = the hand is next
                if (!playing || waiting_) return;
                const std::string v = t;
                const size_t a = v.find(','), b = v.rfind(',');
                handNext_ = state_ != State::AppPlaying;
                std::string fen;
                if (a != std::string::npos && b > a) { fen = v.substr(a + 1, b - a - 1); handNext_ = v[b + 1] != '0'; }
                rearrange(fen, Why::TakeBack);
                break;
            }
            case RESYNC: {
                Position p;
                if (playing && !waiting_) rearrange(t, Why::Resync);
                else if (!inGame_ && p.fromFen(t)) { pos_ = withLane(p); phase(P_RESYNC); }      // nothing moves
                break;
            }
            case CALIBRATE:
                if (waiting_ || (inGame_ && !playing)) return;
                after_ = state_;
                enter(State::Calibrating);
                port_.notify(Char::State, text(State::Homing));
                run(Doing::Calibrate, port_.home());
                break;
            case CENTRE:
                if (waiting_ || (inGame_ && !playing)) return;
                after_ = state_; oldPhase_ = phase_;
                phase(P_CENTRING);
                enter(State::SnapToCentre);
                port_.notify(Char::State, text(State::Snapping));
                run(Doing::Centre, port_.centre(pos_.squares(), false));
                break;
            case ASSIST: flags_ = std::string(t).substr(0, 40); phase(phase_); break;
            case SOUND:  port_.beep(*t == '2' ? 2 : 1); break;
            case REPORT: send(REPORT, bits()); break;                                 // the app asks what the sensors see
            default: break;
        }
    }

    // --- a command has ended -----------------------------------------------------
    void finished(bool ok) {
        const Doing d = doing_;
        const bool homed = homing_, arrange = d == Doing::Arrange || d == Doing::Return || d == Doing::Pawns || d == Doing::Promote || d == Doing::ShowTidy;
        doing_ = Doing::Nothing; homing_ = false;
        // First what it changed on the board
        if (arrange && !homed && ok) { if (fitted_) pos_ = withLane(goal_); else apply(pos_, step_); }
        if (d == Doing::Play || d == Doing::Screen || d == Doing::ShowMove) done(step_);             // even if it failed: the app counts it as played, a person has to finish it
        if (toWifi_) return;                           // no further piece, tick() changes the radio
        // Then, if the app wanted something else meanwhile, that
        const Next n = next_;
        next_ = Next::Nothing;
        if (n == Next::Start)  { if (arrange && fitted_ && !ok) pos_ = Position(); pauseTo_ = w_.now + 50; return; }
        if (n == Next::Return) { putBack(); return; }
        if (!inGame_ && state_ == State::Home) return; // left with SELECT_MODE 3
        switch (d) {
            case Doing::Snap:      enter(State::Home); break;                          // as tidy as it gets
            case Doing::Rehome:    if (!ok) { leave(); enter(State::Homing); } break;
            case Doing::Calibrate:
                if (!ok) { leave(); enter(State::Homing); break; }                     // no game without a zero point
                port_.notify(Char::State, "");
                enter(after_ == State::Homing ? State::Home : after_);
                break;
            case Doing::Centre:    phase(oldPhase_); hand_.reset(); enter(after_); break;
            case Doing::Pawns:
            case Doing::Arrange:
            case Doing::Return:
                if (homed)        { if (ok && w_.homed) tidy(d); else settled(d, false); }
                else if (fitted_) settled(d, ok);
                else if (ok)      nextTidy(d);
                else              settled(d, false);
                break;
            case Doing::Play:
            case Doing::Screen:    if (!ok || !promote(letter_, d)) played(d, ok); break;
            case Doing::Promote:   if (!ok || !nextOfTwo()) played(then_, ok); break;
            case Doing::Menu:
                if (!ok) { leave(); enter(State::Homing); break; }
                if (state_ == State::Recalibrating) port_.notify(Char::State, "");
                mode("3");
                suspended_ = inGame_;                                                  // SELECT_MODE 2 goes on with the game
                enter(State::Home);
                break;
            case Doing::ShowCentre: chosen_ = false; tidyShow(Then::Begin); break;
            case Doing::ShowMove:
                if (ok && promote(letter_, d)) break;
                played(d, ok);
                break;
            case Doing::ShowTidy:
                if (!ok) { misfit(State::Running); break; }
                if (!homed) reportShow();
                carryShow();
                break;
            case Doing::Repair:    if (!ok) fixes_ = 0; break;                         // mismatch() goes on
            case Doing::Rook:      if (ok) accepted(); else { rook_ = false; misfit(side_ == 0 ? State::BoardPlaying : State::AppPlaying); } break;
            default: break;
        }
    }

    // A move is over, promotion included
    void played(Doing d, bool ok) {
        switch (d) {
            case Doing::Play:
                report();
                send(DONE);
                if (ok) turn(true); else misfit();     // a quick hand may already be moving, so matches() is not asked
                break;
            case Doing::Screen:                        // no DONE, as in the original
                report();
                if (ok) accepted(); else misfit(side_ == 0 ? State::BoardPlaying : State::AppPlaying);
                break;
            case Doing::ShowMove:
                ply_++; showAt_ = w_.now + seconds_ * 1000;
                if (ok) reportShow(); else misfit(State::Running);
                break;
            default:                                   // the hand's own move
                if (ok) accepted(); else misfit(side_ == 0 ? State::BoardPlaying : State::AppPlaying);
        }
    }

    // Chosen in the app's menu: centre the pieces, or find zero again. Afterwards HOME.
    void fromMenu(State s) {
        if (waiting_) return;
        after_ = state_;
        enter(s);
        port_.notify(Char::State, text(s == State::Recalibrating ? State::Homing : State::Snapping));
        run(Doing::Menu, s == State::Recalibrating ? port_.home() : port_.centre(pos_.squares(), false));
    }

    // -----------------------------------------------------------------------
    // The show of famous games ("sculpture"). Everything as measured on the original, its
    // swapped texts included: on pause it notifies "Running", when it goes on "Paused".
    // -----------------------------------------------------------------------
    enum class Then : uint8_t { Begin, Back, Leave, Stay };            // when the pieces stand where they should

    void tell(uint8_t op, const std::string& v) { port_.notify(Char::Sculpture, std::string(1, (char)op) + v); }
    void tellShow(bool runs, size_t at) { tell(S_RUN, (runs ? "1," : "0,") + std::to_string(at)); }
    void tellSettings() { tell(S_SETTINGS, std::to_string(repeat_) + "," + std::to_string(seconds_) + "," + std::to_string(autoplay_) + "," + std::to_string(sounds_)); }
    size_t following() const { return repeat_ == 2 || list_.empty() ? at_ : (at_ + 1) % list_.size(); }
    // Position and sensors after each half-move
    void reportShow() {
        const std::string v = "CLEAN: Match.," + pos_.matrix() + "," + bits();
        send(REPORT, v);
        port_.value(Char::Matrix, v); port_.notify(Char::Matrix, v);
    }

    void sculpture(uint8_t op, const std::string& v) {
        const int n = atoi(v.c_str());
        switch (op) {
            case S_SETTINGS: tellSettings(); break;
            case S_RUN:      if (show_ && paused_) { paused_ = false; stepOnce_ = 0; showAt_ = w_.now; showText(State::Paused); } paused_ = false; break;
            case S_PAUSE:    if (show_ && !paused_) showText(State::Running); paused_ = show_; break;
            case S_CHOOSE:   if (n >= 0 && (size_t)n < list_.size()) { at_ = (size_t)n; chosen_ = show_; } break;
            case S_REPEAT:   if (n >= 0 && n <= 2) repeat_ = n; break;
            case S_SECONDS:  if (n >= 0 && n <= 3600) seconds_ = n; break;
            case S_AUTOPLAY: autoplay_ = n != 0; break;
            case S_SOUNDS:   sounds_ = n != 0; break;                  // kept, but we do not beep in the show
            case S_LIST:                                               // "count,1-2-3", in parts: 1 = more follows, 2 = the last one
                if (v.empty()) { std::string l; for (int g : list_) l += (l.empty() ? "" : "-") + std::to_string(g); tell(S_LIST, "\2" + l); break; }
                listText_ += v.substr(1);
                if (listText_.size() > 1000) listText_.clear();
                if (v[0] == 2) { readList(); listText_.clear(); }
                break;
            case S_STEP:     if (show_ && paused_) stepOnce_ = n ? 1 : -1; break;
            case S_UPLOADED: if (v.empty()) tell(S_UPLOADED, "\2"); break;            // none: we do not keep games sent by the app
            default: break;
        }
    }
    void readList() {
        std::vector<int> l;
        const char* t = strchr(listText_.c_str(), ',');
        for (t = t ? t + 1 : listText_.c_str(); *t; ) {
            const int g = atoi(t);
            if (g >= 1 && g <= famous::COUNT && l.size() < 100) l.push_back(g);
            while (*t && *t != '-') t++;
            if (*t) t++;
        }
        list_ = l;
        if (at_ >= list_.size()) at_ = 0;
    }
    // The state's name and its text are the same here, but the text is told even if it does not change
    void showText(State s) { if (state_ == State::Running || state_ == State::Paused) enter(s, true); else shown_ = s; }

    void startShow() {
        if (show_ || waiting_ || list_.empty() || state_ == State::Homing || state_ == State::Snapping) return;
        const bool wasPaused = paused_;
        leave();
        show_ = true; paused_ = wasPaused; leaveShow_ = chosen_ = false; stepOnce_ = 0; shown_ = State::Running;
        enter(State::Snapping, true);
        run(Doing::ShowCentre, port_.centre(pos_.squares(), false));
    }
    void showTurn() {
        if (!ready()) return;
        if (leaveShow_) { leaveShow_ = false; tidyShow(Then::Leave); return; }
        if (chosen_)    { chosen_ = false; tellOnce_ = true; tidyShow(Then::Begin); return; }
        if (paused_ && !stepOnce_) return;
        if (stepOnce_ < 0) { stepOnce_ = 0; if (ply_) { ply_--; tidyShow(Then::Back); } return; }
        if (!stepOnce_ && w_.now < showAt_) return;
        const bool one = stepOnce_ != 0;
        stepOnce_ = 0;
        if (showMove(famous::GAMES[list_[at_] - 1].moves, ply_, pos_, step_)) {
            taken_ = step_.cf ? pos_.at[step_.cr][step_.cf] : 0;
            run(Doing::ShowMove, port_.play(step_));
        } else if (one) return;                        // at the end already
        else if (autoplay_ && (repeat_ || at_ + 1 < list_.size())) { at_ = following(); tellOnce_ = false; tidyShow(Then::Begin); }
        else { paused_ = true; tellShow(false, at_); } // the original repeats this 50 times a second
    }
    // Half-move number n of a game, as the step from this position; also its letter. False: the game is over.
    bool showMove(const char* t, int n, const Position& p, Step& s) {
        for (;; n--) {
            if (!*t) return false;
            const bool letter = t[4] && !(t[5] >= '1' && t[5] <= '8') ;
            if (!n) { letter_ = letter ? t[4] : 0; break; }
            t += letter ? 5 : 4;
        }
        const char piece = p.at[t[1] - '0'][t[0] - 'a' + 1];
        char b[12]; snprintf(b, sizeof b, "%c%c%c%c%c", t[0], t[1], (piece | 32) == 'p' && t[0] != t[2] ? 'x' : '-', t[2], t[3]);
        return parseStep(b, p, s);
    }
    // Carry every piece to where the game has it at half-move ply_, or to the start
    void tidyShow(Then then) {
        thenShow_ = then; carries_ = 0;
        if (then != Then::Back) ply_ = 0;
        goal_ = Position(); goal_.fromFen(START_FEN);
        const char* moves = famous::GAMES[list_[at_] - 1].moves;
        Step s;
        for (int i = 0; i < ply_ && showMove(moves, i, goal_, s); i++) {
            apply(goal_, s);
            const char pawn = goal_.at[s.tr][s.tf];
            if (letter_) goal_.at[s.tr][s.tf] = (char)((letter_ | 32) - (pawn & 32 ? 0 : 32));
        }
        if (then != Then::Back && !matchesGoal()) enter(State::ShowSetup, true);
        carryShow();
    }
    bool matchesGoal() const { for (int r = 1; r <= 8; r++) for (int f = 1; f <= 8; f++) if (pos_.at[r][f] != goal_.at[r][f]) return false; return true; }
    void carryShow() {
        if (!w_.homed) { homing_ = true; run(Doing::ShowTidy, port_.home()); return; }
        int ff, fr, tf, tr;
        if (carries_++ < 100 && pieces::nextCarry(pos_, goal_, w_.seen, ff, fr, tf, tr)) {
            step_ = Step(); step_.ff = (int8_t)ff; step_.fr = (int8_t)fr; step_.tf = (int8_t)tf; step_.tr = (int8_t)tr;
            run(Doing::ShowTidy, port_.carry(ff, fr, tf, tr));
            return;
        }
        showAt_ = w_.now + seconds_ * 1000;
        switch (thenShow_) {
            case Then::Begin:
                if (state_ == State::ShowSetup) { tellShow(true, at_); if (!tellOnce_) tellShow(true, at_); }
                tellOnce_ = false;
                if (state_ != State::ShowSetup) reportShow();
                enter(shown_, true); shown_ = State::Running;
                break;
            case Then::Leave: {
                at_ = following();
                tellShow(false, at_); tellShow(false, at_);
                leave(); paused_ = false;
                enter(State::Home);
                break;
            }
            default: break;
        }
    }

    struct Carry { int8_t ff, fr, tf, tr; };

    Port&       port_;
    World       w_;
    Position    pos_, goal_;                           // what stands where, and what the tidying aims at
    HandMove    hand_;
    Step        step_;
    State       state_ = State::Homing, after_ = State::Home;
    Doing       doing_ = Doing::Nothing;
    Why         why_ = Why::Start;
    Next        next_ = Next::Nothing;
    uint32_t    waiting_ = 0;                          // the command we wait for
    uint32_t    pauseTo_ = 0, homeAt_ = 0, batteryAt_ = 0, askedAt_ = 0, reportAt_ = 0;
    int         side_ = 1, carries_ = 0;
    uint8_t     phase_ = P_HOME, oldPhase_ = P_HOME;
    char        taken_ = 0;                            // a taken piece that has not appeared on the lane yet
    char        verdict_ = 0;                          // the app's answer, here before the question
    bool        inGame_ = false, handBlack_ = false, handNext_ = true;
    bool        asked_ = false;                        // a hand's move awaits the app's verdict
    char        letter_ = 0;                           // the last word of a move: the piece a pawn becomes
    Doing       then_ = Doing::Nothing;                // what a promotion belongs to
    bool        suspended_ = false;                    // a game waits in the menu for SELECT_MODE 2
    // The show. Settings as in the original when nothing was ever set
    bool        show_ = false, paused_ = false, leaveShow_ = false, chosen_ = false, tellOnce_ = false, autoplay_ = true, sounds_ = true;
    int         repeat_ = 1, seconds_ = 0, stepOnce_ = 0, ply_ = 0;
    std::vector<int> list_ = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 };
    std::string listText_;
    size_t      at_ = 1;                               // position in the list
    uint32_t    showAt_ = 0;
    Then        thenShow_ = Then::Begin;
    State       shown_ = State::Running;
    bool        signed_ = false;                       // pawns in the middle chose this mode
    bool        toWifi_ = false;                       // asked for, waits until nothing moves
    bool        rook_ = false;                         // castling accepted, the rook is still missing
    bool        fitted_ = false, homing_ = false, stuck_ = false;
    Carry       fix_[2] = {};  int fixes_ = 0;         // carries that take a hand's move back, last one first
    std::vector<std::string> appMoves_, screenMoves_;  // still to be played: the app's, and the player's on the screen
    std::string flags_ = "1,1,1,1,0,0,1,0";            // assistance, given back as the app wrote it
};

} // namespace phantom
