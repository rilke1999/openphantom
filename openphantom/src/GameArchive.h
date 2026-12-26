// SPDX-License-Identifier: MIT
// ============================================================================
//  GameArchive.h: finished games, kept in flash
// ----------------------------------------------------------------------------
//  A ring of 1 KB slots in the data partition "spiffs", without a file system:
//  the last 116 to 120 games. The two blocks behind them belong to the
//  running game (GameJournal.h). Flash is erased in blocks of four slots, so the
//  four oldest games go at once.
//
//  Each record has a checksum. After a power cut while writing, that one game is
//  missing (while erasing: up to four of the oldest), nothing else.
//
//  Writing and erasing stop both cores, and with them the step pulses. So add()
//  only takes the game, and flush(), called by the motion task at rest, stores it.
//  Reading does not disturb the motors: the partition is mapped into memory.
// ============================================================================
#pragma once
#include "Pgn.h"
#include <Arduino.h>
#include <bitset>
#include <esp_partition.h>
#include <memory>

struct RecordFree { void operator()(pgn::Record* r) const { free(r); } };
using RecordPtr = std::unique_ptr<pgn::Record, RecordFree>;
RecordPtr copyRecord(const pgn::Record& r);           // with room for any other; empty if there is no memory

class GameArchive {
public:
    void begin();
    void add(RecordPtr r);                            // any task, returns at once
    void flush();                                     // motion task only, motors at rest

    static constexpr uint32_t SLOT = 1024, SLOTS = 120, BYTES = SLOT * SLOTS;
    static constexpr uint32_t NEWEST = UINT32_MAX;
    // Any task. The game with the highest id below `id`, or the lowest above it.
    RecordPtr before(uint32_t id) { return find(id, true); }
    RecordPtr after(uint32_t id)  { return find(id, false); }
    bool next(pgn::Record& r);                        // replaces r by the game after it, needs no memory

private:
    static constexpr uint32_t SECTOR = 4096, MAGIC = 0x4E47504F;   // "OPGN"
    static_assert(sizeof(pgn::Record) <= SLOT, "one record per slot");

    const esp_partition_t* part_ = nullptr;
    const uint8_t* flash_ = nullptr;                  // nullptr: no games are kept
    std::bitset<SLOTS> kept_;                         // slots with a valid game
    uint32_t       lastId_ = 0, next_ = 0;            // slot to write
    SemaphoreHandle_t lock_ = xSemaphoreCreateMutex();              // guards all above
    QueueHandle_t  waiting_ = xQueueCreate(4, sizeof(pgn::Record*)); // finished, not yet stored

    const pgn::Record* slot(uint32_t i) const { return reinterpret_cast<const pgn::Record*>(flash_ + i * SLOT); }
    static bool valid(const pgn::Record* r);
    static uint32_t checksum(const pgn::Record* r);
    bool blank(uint32_t i) const;
    bool store(pgn::Record& r);
    const pgn::Record* look(uint32_t id, bool below) const;       // holds lock_
    RecordPtr find(uint32_t id, bool below);
};
