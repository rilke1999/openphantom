// SPDX-License-Identifier: MIT
// ============================================================================
//  test_journal.cpp: the running game in flash, while the power goes at any moment
// ----------------------------------------------------------------------------
//  src/GameJournal.cpp as it is, on a memory that behaves like flash (see test_archive.cpp).
//  Games of random legal moves with a clock, taken pieces, names, moves taken back. After each
//  power cut the game must be there as it was before the last step or after it, never else.
// ============================================================================
#include "GameJournal.h"
#include "GameArchive.h"
#include <random>
#include <string>
using pgn::Record;

static int checks = 0, fails = 0;
#define CHECK(c) do { checks++; if (!(c)) { fails++; if (fails < 20) printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

struct PowerOff {};
static uint8_t flash[128 * 1024];
static long    cut = -1;                          // bytes until the power goes, an erase counts as 8; -1 = not at all
static int     erases = 0;
static std::mt19937 dice(11);
static esp_partition_t part{ sizeof flash };
static constexpr size_t OURS = GameArchive::BYTES;

const esp_partition_t* esp_partition_find_first(int, int, const char*) { return &part; }
int esp_partition_mmap(const esp_partition_t*, size_t, size_t, int, const void** p, int*) { *p = flash; return ESP_OK; }
int esp_partition_read(const esp_partition_t*, size_t at, void* to, size_t n) { CHECK(at + n <= sizeof flash); memcpy(to, flash + at, n); return ESP_OK; }
int esp_partition_erase_range(const esp_partition_t*, size_t at, size_t n) {
    CHECK(at % 4096 == 0 && n == 4096 && at >= OURS && at + n <= sizeof flash); erases++;
    if (cut >= 0 && cut < 8) {
        for (size_t i = 0; i < n; i++) for (int b = 0; b < 8; b++) if ((long)(dice() % 7) < cut) flash[at + i] |= 1 << b;
        cut = -1; throw PowerOff();
    }
    if (cut >= 0) cut -= 8;
    memset(flash + at, 0xFF, n);
    return ESP_OK;
}
int esp_partition_write(const esp_partition_t*, size_t at, const void* from, size_t n) {
    CHECK(at >= OURS && at + n <= sizeof flash);
    const auto* b = static_cast<const uint8_t*>(from);
    for (size_t i = 0; i < n; i++) {
        CHECK(flash[at + i] == 0xFF);
        if (cut == 0) { flash[at + i] &= b[i] | dice(); cut = -1; throw PowerOff(); }
        if (cut > 0) cut--;
        flash[at + i] &= b[i];
    }
    return ESP_OK;
}

static simon_time_control_t control(int kind) {
    simon_time_control_t c = {};
    if (kind == 1) { c.kind = SIMON_TIME_INCREMENT; c.period[0].time_ms = 90 * 60000; c.period[0].bonus_ms = 5000; }
    if (kind == 2) { c.kind = SIMON_TIME_DELAY; c.period[0].time_ms = 900 * 60000; c.period[0].bonus_ms = 3000; }
    if (kind == 3) { c.kind = SIMON_TIME_BRONSTEIN; c.period[0].time_ms = 900 * 60000; c.period[0].bonus_ms = 9000; }
    if (kind == 4) { c.kind = SIMON_TIME_INCREMENT; c.period[0] = { 900 * 60000, 1000, 40 }; c.period[1] = { 60 * 60000, 1000, 0 }; }
    return c;
}
static simon_time_control_t controls[5];

struct Game {
    Record g; chess::Board b; int before = 0; char clockName[24] = ""; simon_clock_t clock = {}; pieces::Position lane;
    uint32_t used[GameJournal::RECENT] = {}; uint32_t now = 0; bool on = false, away = false;

    GameJournal::State state() { return { &g, before, clockName, &clock, &lane, away }; }
    void start(int kind) {
        b = chess::Board(); memset(&g, 0, sizeof g); g.start(b); before = dice() % 4 ? 0 : 400; lane = pieces::Position();
        if (before) g.flags |= Record::CONTINUED;
        g.date = dice(); g.name(true, dice() % 2 ? "Anna" : ""); g.name(false, dice() % 2 ? "Ben" : "");
        clockName[0] = kind ? (char)('0' + kind) : 0; clockName[1] = 0;
        clock = {}; now = dice();
        if (kind) { simon_clock_setup(&clock, &controls[kind], &controls[kind]); simon_clock_start(&clock, 0, now); simon_clock_pause(&clock, now); }
        on = true; away = dice() % 2;
    }
    bool move() {
        chess::Move m[256]; const int n = b.moves(m, 256);
        if (!n || g.count == pgn::MAX_MOVES) return false;
        const chess::Move x = m[dice() % n];
        if (clockName[0]) {
            simon_clock_resume(&clock, now); now += dice() % 9000000; simon_clock_pause(&clock, now);
            simon_clock_resume(&clock, now); now += dice() % 3000000;
            used[(before + g.count + 1) % GameJournal::RECENT] = simon_clock_used(&clock, now);
            CHECK(simon_clock_move(&clock, now) == 1); simon_clock_pause(&clock, now);
        }
        g.add(x, b.whiteToMove(), g.count & 1, (int)(g.count / 150 + 3));
        b.apply(x);
        return true;
    }
    void back(int n) {
        g.count -= n; b.setFen(g.fen);
        for (int i = 0; i < g.count; i++) b.apply(pgn::unpack(g.moves[i]));
        for (int i = 0; clockName[0] && i < n; i++) if (simon_clock_takeback(&clock) < 0) clockName[0] = 0;
    }
    // An entry has whole milliseconds, so each move may lose a part of one
    bool sameTimes(Game& o) {
        for (int k = 0; clockName[0] && k < 2; k++) {
            const int64_t d = (int64_t)simon_clock_left(&clock, k, now) - simon_clock_left(&o.clock, k, 0);
            if (d > 0 || -d > g.count + 1) return false;
        }
        return true;
    }
    std::string text() {
        if (!on || !(g.count || before)) return "none";
        std::string s((const char*)&g + 8, Record::HEAD - 8);
        s.append((const char*)g.moves, 2 * g.count); s.append((const char*)g.names, sizeof g.names);
        s += std::to_string(before) + clockName + (away ? "away" : ""); s += lane.matrix();
        return s;
    }
};
static const simon_time_control_t* find(const char* name, void*) { return &controls[atoi(name)]; }

static std::string loaded(GameJournal& j, Game& to) {
    to = Game(); auto s = to.state();
    j.begin();
    to.on = j.load(s, find, nullptr); to.before = s.before; to.away = s.away;
    if (to.on) { to.b.setFen(to.g.fen); for (int i = 0; i < to.g.count; i++) to.b.apply(pgn::unpack(to.g.moves[i])); }
    return to.text();
}

int main() {
    for (int k = 0; k < 5; k++) controls[k] = control(k);
    long cuts = 0, lostStep = 0;
    for (int before = 0; before < 3; before++) {                  // empty, something else, all zero
        for (uint8_t& b : flash) b = before == 0 ? 0xFF : before == 1 ? dice() : 0;
        auto j = std::make_unique<GameJournal>(); Game now, back;
        CHECK(loaded(*j, back) == "none");
        for (int round = 0; round < 60; round++) {
            now.start(round % 5);
            bool anew = true;
            const int length = round % 7 == 0 ? pgn::MAX_MOVES : dice() % 90 + 1;
            std::string was = "none";                 // in flash
            for (int step = 0; step < length; step++) {
                const int what = dice() % 40;
                for (int n = dice() % 12 ? 1 : dice() % 12; n > 0; n--) if (!now.move()) break;      // sometimes many before anybody writes
                if (what == 0 && now.g.count > 3) { now.back(1 + dice() % 3); anew = true; }
                if (what == 1) { now.g.name(true, "Another"); anew = true; }
                if (what < 8) { const int f = dice() % 2 * 9, r = dice() % 8 + 1; now.lane.at[r][f] = "QRp\0"[dice() % 4]; now.lane.at[f][r] = "Nb\0"[dice() % 3]; }
                const std::string is = now.text();
                cut = dice() % 6 ? -1 : dice() % (anew ? 1200 : 20);
                bool off = false;
                try { j->keep(now.state(), now.used, anew); anew = false; } catch (PowerOff&) { off = true; }
                cut = -1;
                std::string stays = is;
                if (off || dice() % 50 == 0) {
                    cuts += off;
                    j = std::make_unique<GameJournal>();
                    const std::string there = loaded(*j, back);
                    // Several entries can be due at once, moves first; a cut may fall between them
                    bool part = false;
                    if (off && there != is && there != was) {
                        part = back.on && back.g.count <= now.g.count && !memcmp(back.g.moves, now.g.moves, 2 * back.g.count);
                    }
                    CHECK(there == is || (off && (there == was || part)));
                    if (there == is) CHECK(now.sameTimes(back)); else lostStep++;
                    // Goes on from what is there, or from the game itself
                    if (off && there != is) { anew = true; stays = there; }
                }
                was = stays;
                if (now.b.result() != chess::Result::Ongoing || now.g.count == pgn::MAX_MOVES) break;
            }
            // Over: never comes back, not even its older states
            cut = dice() % 5 ? -1 : dice() % 8;
            bool off = false;
            try { j->close(); } catch (PowerOff&) { off = true; }
            cut = -1;
            j = std::make_unique<GameJournal>();
            const std::string there = loaded(*j, back);
            CHECK(there == "none" || (off && there == was));
            if (there != "none") { j->close(); j = std::make_unique<GameJournal>(); CHECK(loaded(*j, back) == "none"); }
        }
    }
    // An exercise comes back before its first move, any other game does not
    for (const bool practice : { true, false }) {
        memset(flash, 0xFF, sizeof flash);
        GameJournal a, b; Game g, back; loaded(a, g); g.start(0); if (practice) g.g.flags |= Record::PRACTICE;
        a.keep(g.state(), g.used, true); auto s = (back = Game()).state(); b.begin();
        CHECK(b.load(s, find, nullptr) == practice); if (practice) CHECK(back.g.count == 0 && back.g.flags & Record::PRACTICE && !strcmp(back.g.fen, g.g.fen));
    }
    // One block for a whole game: nothing is erased from the first move to the last
    memset(flash, 0xFF, sizeof flash);
    GameJournal j; Game g; loaded(j, g); g.start(1); g.move(); j.keep(g.state(), g.used, true);
    erases = 0;
    while (g.g.count < 300 && g.b.result() == chess::Result::Ongoing && g.move()) j.keep(g.state(), g.used, false);
    CHECK(erases <= 3);                               // Simon's lowest level does not change here
    part.size *= 2; memset(flash, 0x55, sizeof flash);            // another partition table: nothing is touched
    GameJournal other; Game none; CHECK(loaded(other, none) == "none"); other.keep(g.state(), g.used, true); other.close();
    CHECK(flash[OURS] == 0x55);
    printf("journal: %d checks, %d failed (%ld power cuts, %ld lost the last step)\n", checks, fails, cuts, lostStep);
    return fails ? 1 : 0;
}
