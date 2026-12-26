// SPDX-License-Identifier: MIT
// ============================================================================
//  test_archive.cpp: the store of finished games against a flash that loses power
// ----------------------------------------------------------------------------
//  src/GameArchive.cpp as it is, on a memory that behaves like flash: writing only
//  clears bits, and the power goes at any byte of a record or in any phase of an
//  erase. After such an erase a block may look empty without being so. Stand-ins
//  for the headers of the ESP32 are in stub/.
// ============================================================================
#include "GameArchive.h"
#include <map>
#include <random>
#include <string>
using pgn::Record;

static int checks = 0, fails = 0;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

struct PowerOff {};
static constexpr int ERASE_PHASES = 8;            // 0 not begun ... 5 most bits, 6 looks empty, 7 done
static uint8_t flash[128 * 1024];
static bool    weak[32];                          // an erase was cut short, whatever it looks like
static long    cut = -1;                          // where the power goes, -1 = not at all
static bool    erased, badWrite;
static std::mt19937 dice(7);
static esp_partition_t part{ sizeof flash };

const esp_partition_t* esp_partition_find_first(int, int, const char*) { return &part; }
int esp_partition_mmap(const esp_partition_t*, size_t, size_t, int, const void** p, int*) { *p = flash; return ESP_OK; }
static void off() { cut = -1; held = 0; throw PowerOff(); }

int esp_partition_erase_range(const esp_partition_t*, size_t at, size_t n) {
    CHECK(at % 4096 == 0 && n == 4096); erased = true;
    if (cut >= 0 && cut < ERASE_PHASES) {
        for (size_t i = 0; i < n; i++) for (int b = 0; b < 8; b++) if ((long)(dice() % 6) < cut) flash[at + i] |= 1 << b;
        weak[at / 4096] = cut && cut < ERASE_PHASES - 1;
        off();
    }
    if (cut >= 0) cut -= ERASE_PHASES;
    memset(flash + at, 0xFF, n); weak[at / 4096] = false;
    return ESP_OK;
}
int esp_partition_write(const esp_partition_t*, size_t at, const void* from, size_t n) {
    bool empty = !weak[at / 4096];
    for (size_t i = 0; i < n; i++) empty &= flash[at + i] == 0xFF;
    CHECK(empty && at % 1024 == 0 && n <= 1024 && at < GameArchive::BYTES);
    const auto* b = static_cast<const uint8_t*>(from);
    for (size_t i = 0; i < n; i++) {
        if (cut == (long)i) { flash[at + i] &= b[i] | dice(); off(); }
        flash[at + i] &= b[i];
    }
    if (cut >= 0) off();
    if (badWrite) flash[at + 20] ^= 1;
    badWrite = false;
    return ESP_OK;
}

using Games = std::map<uint32_t, std::string>;
static std::string body(const Record& r) { return { (const char*)&r + 12, r.bytes() - 12 }; }     // all behind the id
static Games all(GameArchive& a) {
    Games up, down;
    if (RecordPtr r = a.after(0)) do up[r->id] = body(*r); while (a.next(*r));
    for (uint32_t id = GameArchive::NEWEST; RecordPtr r = a.before(id); id = r->id) down[r->id] = body(*r);
    CHECK(up == down);
    return up;
}
static RecordPtr game() {
    static Record r; r.start(chess::Board());
    r.count = dice() % 5 ? dice() % (pgn::MAX_MOVES + 1) : dice() % 4; r.date = dice();
    for (int i = 0; i < r.count; i++) r.moves[i] = dice();
    r.name(true, dice() % 2 ? "Anna" : ""); r.name(false, dice() % 2 ? "Ben" : "");
    return copyRecord(r);
}
static uint32_t newest(const Games& g) { return g.empty() ? 0 : g.rbegin()->first; }

int main() {
    for (int before = 0; before < 3; before++) {                  // empty, something else, all zero
        for (uint8_t& b : flash) b = before == 0 ? 0xFF : before == 1 ? dice() : 0;
        auto a = std::make_unique<GameArchive>(); a->begin();
        Games want = all(*a); CHECK(want.empty());
        for (int n = 0; n < 700; n++) {
            RecordPtr r = game(); const std::string text = body(*r);
            const bool cutNow = dice() % 3 == 0;
            cut = !cutNow ? -1 : dice() % 2 ? dice() % ERASE_PHASES : dice() % 990;
            erased = false; badWrite = !cutNow && dice() % 20 == 0;
            a->add(std::move(r));
            try { a->flush(); } catch (PowerOff&) { a = std::make_unique<GameArchive>(); a->begin(); }
            cut = -1;
            Games now = all(*a); const uint32_t last = newest(want);
            if (!cutNow || now.count(last + 1)) CHECK(now.count(last + 1) && now[last + 1] == text);
            size_t lost = 0;
            for (auto& [id, t] : want) if (now.count(id)) CHECK(now[id] == t); else lost++;
            CHECK(lost <= (erased ? 4 : 0)); CHECK(!last || now.count(last)); CHECK(newest(now) <= last + 1);
            want = now;
        }
    }
    memset(flash, 0xFF, sizeof flash);
    GameArchive a; a.begin();
    for (size_t n = 1; n <= 400; n++) { a.add(game()); a.flush(); const size_t k = all(a).size(); CHECK(n <= 120 ? k == n : k >= 117 && k <= 120); }
    for (int i = 0; i < 6; i++) a.add(game());                    // four can wait
    for (int i = 0; i < 6; i++) a.flush();
    CHECK(newest(all(a)) == 404);
    part.size *= 2; memset(flash, 0x55, sizeof flash);            // another partition table: nothing is touched
    GameArchive other; other.begin(); other.add(game()); other.flush();
    CHECK(all(other).empty() && flash[0] == 0x55);
    printf("archive: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
