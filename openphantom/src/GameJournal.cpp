// SPDX-License-Identifier: MIT
#include "GameJournal.h"
#include "GameArchive.h"
#include <algorithm>
#include <esp32/rom/crc.h>

using pgn::Record;

static_assert(sizeof(simon_clock_t) >= 100, "its history is part of it");

void GameJournal::begin() {
    part_ = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, "spiffs");
    if (part_ && part_->size != GameArchive::BYTES + SECTORS * SECTOR) part_ = nullptr;      // see GameArchive::begin()
    start_ = GameArchive::BYTES;
}

// The lane: 0 to 7 below the board, 8 to 15 above it, then left and right
void GameJournal::place(int i, int& f, int& r) {
    const int n = i % 8 + 1;
    switch (i / 8) { case 0: f = n; r = 0; break; case 1: f = n; r = 9; break; case 2: f = 0; r = n; break; case 3: f = 9; r = n; break; default: f = i & 1 ? 9 : 0; r = i & 2 ? 9 : 0; }
}
void GameJournal::places(const pieces::Position& p, char out[PLACES]) {
    for (int i = 0; i < PLACES; i++) { int f, r; place(i, f, r); out[i] = p.at[r][f]; }
}

// The number of the block is in it: an entry that an erase has left behind does not fit
uint16_t GameJournal::check(const Entry& e, uint32_t number, int i) {
    struct { uint32_t number, i, used, what; } all = { number, (uint32_t)i, e.used, e.what };
    const uint32_t c = crc32_le(0, reinterpret_cast<const uint8_t*>(&all), sizeof all);
    return (uint16_t)(c ^ c >> 16);
}
GameJournal::Entry GameJournal::entry(uint32_t used, uint8_t extra, uint16_t what) {
    return { (used < 0xFFFFFF ? used : 0xFFFFFF) << 8 | extra, what, 0 };
}

bool GameJournal::readHead(int sector, Head& h) const {
    return esp_partition_read(part_, start_ + sector * SECTOR, &h, sizeof h) == ESP_OK && h.magic == MAGIC && h.count <= pgn::MAX_MOVES
        && h.crc == crc32_le(0, reinterpret_cast<const uint8_t*>(&h.number), sizeof h - offsetof(Head, number));
}
bool GameJournal::readEntry(int sector, int i, Entry& e) const {
    return esp_partition_read(part_, start_ + sector * SECTOR + ENTRIES + i * sizeof e, &e, sizeof e) == ESP_OK && !blank(e) && e.check == check(e, number_, i);
}

bool GameJournal::load(State& s, Control control, void* self) {
    open_ = false;
    if (!part_) return false;
    std::unique_ptr<Head> h(new (std::nothrow) Head);
    if (!h) return false;
    int found = -1;
    for (int k = 0; k < (int)SECTORS; k++) if (readHead(k, *h) && (found < 0 || h->number > number_)) { found = k; number_ = h->number; }
    if (found < 0 || !readHead(found, *h)) return false;
    at_ = found;

    Record& g = *s.game;
    memset(&g, 0, sizeof g);
    memcpy(&g, h->record, sizeof h->record); memcpy(g.names, h->names, sizeof g.names);
    g.count = 0; g.fen[sizeof g.fen - 1] = 0;
    for (auto& n : g.names) n[Record::NAME - 1] = 0;
    s.before = h->before; s.away = h->away;
    *s.lane = pieces::Position();
    memcpy(lane_, h->lane, sizeof lane_);

    chess::Board b;
    if (!b.setFen(g.fen)) return false;
    h->clockName[sizeof h->clockName - 1] = 0;
    const simon_time_control_t* c = h->clockName[0] ? control(h->clockName, self) : nullptr;
    simon_clock_t clock = h->clock; clock.control[0] = clock.control[1] = c;
    uint32_t now = 0;
    simon_clock_pause(&clock, now);

    Entry e;
    for (next_ = 0; next_ < ROOM && readEntry(at_, next_, e); next_++) {
        const uint8_t extra = e.used & 0xFF;
        if (e.what == OVER) return false;
        if ((e.what & 0xF000) == LANE) { if ((e.what & 0xFFF) < PLACES) lane_[e.what & 0xFFF] = (char)extra; continue; }
        const chess::Move m = pgn::unpack(e.what);
        if (g.count == pgn::MAX_MOVES || !b.legal(m)) return false;
        if (c && g.count >= h->count) {
            simon_clock_resume(&clock, now);
            // Looked at now and then: its counter goes round after 71 minutes
            for (uint32_t used = e.used >> 8, was = simon_clock_used(&clock, now); was < used; ) {
                now += std::min<uint32_t>(used - was, 1800000) * 1000;
                const uint32_t is = simon_clock_used(&clock, now);
                if (is <= was) break;                 // the flag has fallen
                was = is;
            }
            if (simon_clock_move(&clock, now) != 1) c = nullptr;
            simon_clock_pause(&clock, now);
        }
        g.add(m, b.whiteToMove(), e.what & pgn::BY_SIMON, extra);
        b.apply(m);
    }
    if (g.count < h->count) return false;             // the head was written last, so this cannot be
    torn_ = next_ < ROOM && !blank(e);
    count_ = g.count; low_ = g.level[0]; open_ = true;
    for (int i = 0; i < PLACES; i++) { int f, r; place(i, f, r); s.lane->at[r][f] = lane_[i]; }
    strcpy(s.clockName, c ? h->clockName : ""); *s.clock = clock;
    return g.count > 0 || s.before > 0 || g.flags & Record::PRACTICE;
}

bool GameJournal::append(Entry e) {
    if (torn_ || next_ >= ROOM - (e.what != OVER)) return false;      // there is always room for the end
    e.check = check(e, number_, next_);
    const uint32_t to = start_ + at_ * SECTOR + ENTRIES + next_ * sizeof e;
    Entry back;
    if (esp_partition_write(part_, to, &e, sizeof e) != ESP_OK || !readEntry(at_, next_, back)) { torn_ = true; return false; }
    next_++;
    return true;
}

bool GameJournal::rewrite(const State& s) {
    std::unique_ptr<Head> h(new (std::nothrow) Head);
    if (!h) return false;
    const Record& g = *s.game;
    const int to = open_ || number_ ? 1 - at_ : 0;
    memset(h.get(), 0, sizeof *h);
    h->magic = MAGIC; h->number = number_ + 1; h->before = s.before; h->count = g.count; h->away = s.away;
    strncpy(h->clockName, s.clockName, sizeof h->clockName - 1);
    if (h->clockName[0]) { h->clock = *s.clock; h->clock.control[0] = h->clock.control[1] = nullptr; }
    places(*s.lane, h->lane);
    memcpy(h->record, &g, sizeof h->record);
    if (g.flags & Record::NAMED) memcpy(h->names, g.names, sizeof h->names);
    h->crc = crc32_le(0, reinterpret_cast<const uint8_t*>(&h->number), sizeof *h - offsetof(Head, number));

    const uint32_t from = start_ + to * SECTOR;
    if (esp_partition_erase_range(part_, from, SECTOR) != ESP_OK) return false;
    Entry some[16];
    for (int i = 0; i < g.count; ) {
        const int first = i; int n = 0;
        for (; n < 16 && i < g.count; n++, i++) {
            const uint8_t level = g.level[1] ? g.level[1] - 1 : 0;       // the range of levels is in the head
            some[n] = entry(0, level, g.moves[i]);
            some[n].check = check(some[n], h->number, i);
        }
        if (esp_partition_write(part_, from + ENTRIES + first * sizeof(Entry), some, n * sizeof(Entry)) != ESP_OK) return false;
    }
    if (esp_partition_write(part_, from, h.get(), sizeof *h) != ESP_OK) return false;
    const uint32_t number = h->number;
    if (!readHead(to, *h) || h->number != number) return false;
    at_ = to; number_ = number; next_ = count_ = g.count; low_ = g.level[0]; open_ = true; torn_ = false;
    memcpy(lane_, h->lane, sizeof lane_);
    return true;
}

void GameJournal::keep(const State& s, const uint32_t used[RECENT], bool anew) {
    if (!part_) return;
    const Record& g = *s.game;
    // An entry tells Simon's highest level; a lower one than before is in the head only
    if (anew || !open_ || torn_ || g.count < count_ || g.count - count_ > RECENT || (low_ && g.level[0] < low_)) { rewrite(s); return; }
    for (; count_ < g.count; count_++) {
        const uint16_t m = g.moves[count_];
        const uint8_t level = g.level[1] ? g.level[1] - 1 : 0;
        if (!append(entry(used[(s.before + count_ + 1) % RECENT], level, m))) { rewrite(s); return; }
    }
    low_ = g.level[0];
    char lane[PLACES]; places(*s.lane, lane);
    for (int i = 0; i < PLACES; i++) {
        if (lane[i] == lane_[i]) continue;
        if (!append(entry(0, (uint8_t)lane[i], (uint16_t)(LANE | i)))) { rewrite(s); return; }
        lane_[i] = lane[i];
    }
}

void GameJournal::close() {
    if (!open_) return;
    // It cannot be written: then both blocks must go, the older one first, or its game would come back
    if (!append(entry(0, 0, OVER)))
        for (const int k : { 1 - at_, at_ }) if (esp_partition_erase_range(part_, start_ + k * SECTOR, SECTOR) != ESP_OK) return;
    open_ = false;
}
