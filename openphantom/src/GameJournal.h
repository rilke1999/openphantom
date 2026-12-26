// SPDX-License-Identifier: MIT
// ============================================================================
//  GameJournal.h: the running game, so that it goes on after the power was off
// ----------------------------------------------------------------------------
//  The last two blocks of the data partition "spiffs", behind the finished games
//  (GameArchive.h). A block has a head (where the game starts, players, clock,
//  taken pieces) and room for 448 entries of 8 bytes, one for each half-move.
//  So a move costs 8 bytes and no erasing. Whatever does not fit into an entry
//  (moves taken back, other names) is written anew into the other block, its head
//  last: until then the old one counts, and a power cut does no harm.
//
//  The clock is kept exactly: an entry has the time used for the move, and Simon's
//  clock is taken through the game again when it is read.
//
//  No lock of its own: one task at a time. Writing stops both cores, so keep() and
//  close() only while the motors rest.
// ============================================================================
#pragma once
#include "Pgn.h"
#include "Position.h"
#include <Arduino.h>
#include <esp_partition.h>
#include <simon_clock.h>

class GameJournal {
public:
    static constexpr uint32_t SECTOR = 4096, SECTORS = 2;

    // Everything that belongs to a game
    struct State {
        pgn::Record*         game;
        int                  before;                  // half-moves before this record: a very long game has several
        char*                clockName;               // [24], "" = no clock
        simon_clock_t*       clock;                   // paused
        pieces::Position*    lane;                    // the taken pieces that are known, on ranks and files 0 and 9
        bool                 away;            // the real pieces take part, not only those on the page
    };
    // Finds the time controls that belong to a name; nullptr = not known any more
    using Control = const simon_time_control_t* (*)(const char* name, void* self);

    void begin();
    bool load(State& s, Control control, void* self); // false: there is no game to go on with, and s means nothing
    // used: the time for each of the last RECENT half-moves, [number of the half-move % RECENT], counted from 1
    static constexpr int RECENT = 8;
    void keep(const State& s, const uint32_t used[RECENT], bool anew);      // anew: more than moves and taken pieces has changed
    void close();                                     // the game is over

private:
    static constexpr uint32_t MAGIC = 0x4E55524F;     // "ORUN"
    static constexpr int PLACES = 36;                 // of the lane
    struct Head {
        uint32_t magic, crc;                          // crc: of all behind it
        uint32_t number;                              // the higher one of the two blocks counts
        int32_t  before;
        uint16_t count, away;                         // count: so many moves are contained in `clock`
        char     clockName[24];
        simon_clock_t clock;
        char     lane[PLACES];
        uint8_t  record[pgn::Record::HEAD];
        char     names[2][pgn::Record::NAME];
    };
    struct Entry { uint32_t used; uint16_t what, check; };      // used: 24 bits of milliseconds, 8 bits Simon's level or a piece
    enum : uint16_t { OVER = 0x6000, LANE = 0x7000 };           // no move is packed like that
    static constexpr uint32_t ENTRIES = 512;                    // where they begin
    static constexpr int ROOM = (SECTOR - ENTRIES) / sizeof(Entry);
    static_assert(sizeof(Head) <= ENTRIES && ROOM >= pgn::MAX_MOVES + PLACES, "one game per block");

    const esp_partition_t* part_ = nullptr;
    uint32_t start_ = 0;                              // of the two blocks
    uint32_t number_ = 0;
    int      at_ = 0;                                 // the block that counts
    int      next_ = 0;                               // its next entry
    int      count_ = 0;                              // moves in it
    uint8_t  low_ = 0;                                // Simon's lowest level so far, as in pgn::Record
    bool     open_ = false, torn_ = false;            // torn: its next entry is not empty
    char     lane_[PLACES] = {};

    bool readHead(int sector, Head& h) const;
    bool readEntry(int sector, int i, Entry& e) const;          // false: not written, or not wholly
    bool blank(const Entry& e) const { return e.used == UINT32_MAX && e.what == UINT16_MAX && e.check == UINT16_MAX; }
    static uint16_t check(const Entry& e, uint32_t number, int i);
    static Entry entry(uint32_t used, uint8_t extra, uint16_t what);
    bool append(Entry e);
    bool rewrite(const State& s);
    static void places(const pieces::Position& p, char out[PLACES]);
    static void place(int i, int& f, int& r);
};
