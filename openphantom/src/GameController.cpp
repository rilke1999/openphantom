// SPDX-License-Identifier: MIT
#include "GameController.h"
#include "BoardPins.h"
#include <esp_heap_caps.h>
#include <simon_book_data.h>
#include <esp_timer.h>

using chess::Move;

namespace {
struct Lock {
    explicit Lock(SemaphoreHandle_t h) : h_(h) { xSemaphoreTake(h_, portMAX_DELAY); }
    ~Lock() { xSemaphoreGive(h_); }
    SemaphoreHandle_t h_;
};
// 64 KB and no more: with 108 KB, two pages requested at once used up the rest, and
// the board could not be reached for minutes (docs/HARDWARE-FINDINGS.md).
constexpr size_t ARENA_TARGET = 64 * 1024;     // docs/ENGINE-API.md
constexpr size_t HEAP_RESERVE = 100 * 1024;    // for WiFi, web server and JSON
uint32_t nowUs() { return (uint32_t)esp_timer_get_time(); }

// Simon's settings that have no effect here: we neither let it think on the person's
// time nor use chess clocks, and it cannot resign or be offered a draw yet.
bool usable(const char* name) {
    for (const char* n : {"ponder", "reserve", "resign", "draws"}) if (!strcmp(n, name)) return false;
    return true;
}

// NVS key of an engine setting: at most 15 characters.
String extraKey(const char* name) { return (String("e_") + name).substring(0, 15); }
}

void GameController::begin() {
    // Static memory cannot hold the arena (the linker allows 124 KB in all), and
    // the heap comes in several regions, so take what one block can give.
    const uint32_t caps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
    const size_t largest = heap_caps_get_largest_free_block(caps), total = heap_caps_get_free_size(caps);
    size_t want = min(min(ARENA_TARGET, largest), total > HEAP_RESERVE ? total - HEAP_RESERVE : 0) & ~(size_t)15;
    if (want >= simon_arena_min()) arena_ = heap_caps_malloc(want, caps);
    if (arena_) arenaBytes_ = want;

    simon_set_clock(nowUs);
    engineReady_ = arena_ && op_engine_init(arena_, arenaBytes_) == SIMON_OK;
    if (!engineReady_) engineError_ = arena_ ? "init_failed" : "no_memory";
    if (engineReady_) simon_set_book(simon_book_data, simon_book_data_bytes);    // stays in flash
    for (int i = 0; i < simon_setting_count() && engineSettings_ < MAX_ENGINE_SETTINGS; i++) {
        const simon_setting_t* s = simon_setting(i);
        if (!usable(s->name)) continue;
        const int32_t v = settings_.loadExtra(extraKey(s->name).c_str(), s->preset);
        def_[engineSettings_] = s;
        val_[engineSettings_++] = v < s->min || v > s->max ? s->preset : v;       // stored by an older version
    }
    Serial.printf("Engine: %s, arena %u of %u free bytes (largest block %u)%s%s\n", op_engine_name(),
                  (unsigned)arenaBytes_, (unsigned)total, (unsigned)largest,
                  engineError_ ? ", ERROR " : "", engineError_ ? engineError_ : "");
    resetHistory();
}

void GameController::startTask() {
    // Core 1 below MotionCore: a search never delays a step, and core 0 stays
    // free for the network.
    xTaskCreatePinnedToCore(&GameController::taskTrampoline, "game", 8192, this, 1, nullptr, 1);
}
// Only after switching on or a wanted restart. After a crash or a voltage dip it could
// go on for ever: homing, crash, homing. And only on the board version we have tested.
bool GameController::homeByItself(const MotionState& m) const {
    const esp_reset_reason_t why = esp_reset_reason();
    return !OPENPHANTOM_SAFE_MODE && settings_.get(Set::HomeAtStart)
        && (why == ESP_RST_POWERON || why == ESP_RST_EXT || why == ESP_RST_SW)
        && boardPins().version == TESTED_BOARD_VERSION && core_.driversAnswered()
        && !m.homed && !m.busy && !m.queued && !m.lastCmdId;     // nobody was faster, not even with Stop
}
void GameController::taskTrampoline(void* p) {
    auto* g = static_cast<GameController*>(p);
    bool wasHomed = false, atStart = false;
    for (;;) {
        const MotionState m = g->core_.state();
        if (!atStart && millis() > HOME_START_MS) {
            atStart = true;                                      // once: after a failure a person has to look
            if (g->homeByItself(m)) {
                Command c{}; c.type = CmdType::Home;
                g->core_.enqueue(c);
                continue;
            }
        }
        if (!m.homed) wasHomed = false;
        if (m.homed && !wasHomed && !m.busy && !m.queued) {      // before Simon thinks of moving
            wasHomed = true;
            if (const int how = g->settings_.get(Set::CentreAfterHome)) {
                Command c{}; c.type = CmdType::Centre; c.squares = g->pieces(); c.unseen = how == 1;
                g->core_.enqueue(c);
                continue;
            }
        }
        if (!m.busy && !m.queued) {
            g->watchBoard();
            // Not homed, or no longer after a collision: Simon could not make its move.
            if ((m.homed || OPENPHANTOM_SAFE_MODE) && g->engineTurn()) g->think();
        }
        vTaskDelay(pdMS_TO_TICKS(50));
    }
}

// ---------------------------------------------------------------------------
// The game
// ---------------------------------------------------------------------------
void GameController::resetHistory() {
    moves_ = 0; nkeys_ = 1; keys_[0] = board_.key();
    result_ = board_.result();
    last_[0] = lastBy_[0] = 0; opening_ = nullptr;
    detector_.reset();
}

const char* GameController::newGame(const char* fen) {
    chess::Board b;
    if (fen && !b.setFen(fen)) return "bad_fen";
    {
        Lock l(lock_);
        board_ = start_ = b;
        if (engineReady_) engineError_ = nullptr;
        resetHistory();
        gen_++;
    }
    core_.publish("{\"type\":\"game\",\"event\":\"new\"}");
    return nullptr;
}

const char* GameController::play(const char* text, bool physical) {
    Move m;
    if (!chess::parseMove(text, m)) return "bad_move";
    Lock l(lock_);
    if (result_ != chess::Result::Ongoing) return "game_over";
    if (settings_.get(Set::EngineOn) && engineReady_ && !engineError_ &&
        board_.whiteToMove() == (settings_.get(Set::EngineSide) == 0)) return "engine_turn";
    if (board_.needsPromotion(m) && !m.promo) m.promo = 'q';
    if (!board_.legal(m)) return "illegal_move";
    commit(m, "api", physical);
    return nullptr;
}

void GameController::commit(const Move& m, const char* by, bool physical) {
    Command c{};
    c.type = CmdType::Play; c.speed = 0;
    c.fromFile = chess::fileOf(m.from) + 1; c.fromRank = chess::rankOf(m.from) + 1;
    c.toFile   = chess::fileOf(m.to) + 1;   c.toRank   = chess::rankOf(m.to) + 1;
    const int cap = board_.captureSquare(m);
    if (cap >= 0) { c.capFile = chess::fileOf(cap) + 1; c.capRank = chess::rankOf(cap) + 1; }
    if (board_.isCastling(m)) {
        const Move r = chess::Board::castlingRook(m);
        c.rookFromFile = chess::fileOf(r.from) + 1; c.rookToFile = chess::fileOf(r.to) + 1;
    }

    if (moves_ == HISTORY) { start_ = board_; moves_ = 0; }
    op_move_t& h = hist_[moves_++];
    chess::squareName(m.from, h.from); chess::squareName(m.to, h.to); h.promo = m.promo;
    board_.apply(m);
    if (board_.halfmoves() == 0) nkeys_ = 0;
    if (nkeys_ < 101) keys_[nkeys_++] = board_.key();
    int same = 0;
    for (int i = 0; i < nkeys_; i++) same += keys_[i] == keys_[nkeys_ - 1];
    result_ = board_.result();
    if (result_ == chess::Result::Ongoing && same >= 3) result_ = chess::Result::Repetition;
    chess::moveText(m, last_);
    strlcpy(lastBy_, by, sizeof lastBy_);
    detector_.reset();
    gen_++;

    JsonDocument d;
    d["type"] = "game"; d["event"] = "move"; d["move"] = last_; d["by"] = by;
    if (cap >= 0) d["capture"] = true;
    // The board cannot turn a pawn into a queen; a person has to swap it.
    if (m.promo && physical) d["swap_piece"] = String(m.promo);
    if (result_ != chess::Result::Ongoing) d["result"] = chess::resultName(result_);
    char buf[200]; serializeJson(d, buf); core_.publish(buf);
#if !OPENPHANTOM_SAFE_MODE
    if (physical && !core_.enqueue(c)) core_.publish("{\"type\":\"error\",\"error\":\"queue_full\"}");
#endif
}

// Did the person move a piece? Uses the scans MotionCore makes while idle.
void GameController::watchBoard() {
    const Matrix m = core_.board();
    uint64_t occ = 0;
    for (int s = 0; s < 64; s++) if (m.cell[chess::rankOf(s) + 1][chess::fileOf(s) + 1]) occ |= 1ULL << s;
    Lock l(lock_);
    Move mv;
    if (result_ == chess::Result::Ongoing && detector_.feed(board_, occ, mv)) commit(mv, "hand", false);
}

// ---------------------------------------------------------------------------
// The engine (game task only)
// ---------------------------------------------------------------------------
bool GameController::engineTurn() const {
    return engineReady_ && !engineError_ && settings_.get(Set::EngineOn) &&
           result_ == chess::Result::Ongoing &&
           board_.whiteToMove() == (settings_.get(Set::EngineSide) == 0);
}

void GameController::think() {
    static op_move_t hist[HISTORY];
    char fen[90]; int n; uint32_t gen;
    {
        Lock l(lock_);
        if (!engineTurn()) return;                     // changed since the caller looked
        start_.fen(fen, sizeof fen); n = moves_; memcpy(hist, hist_, sizeof(op_move_t) * n);
        gen = gen_;
    }
    thinking_ = true;
    core_.publish("{\"type\":\"engine\",\"event\":\"thinking\"}");
    // Set up everything afresh. With the whole game replayed the engine also
    // sees repetitions, which a FEN cannot express.
    for (int i = 0; i < engineSettings_; i++) simon_set(def_[i]->name, val_[i]);
    int r = op_engine_set_position_fen(fen);
    for (int i = 0; i < n && r >= 0; i++) r = simon_make_move(&hist[i]);
    op_move_t out = {};
    if (r >= 0) {
        simon_limits_t lim = {};
        lim.base.max_millis = (uint32_t)settings_.get(Set::EngineMillis);
        lim.base.skill = SIMON_SKILL_FROM_SETTINGS;
        r = simon_begin(&lim);
        // Anything more urgent interrupts a slice; the pause lets idle work run.
        if (r == 1) while ((r = op_engine_step(10000, &out)) == 0) {
            if (gen_ != gen) { simon_abort(&out); break; }
            vTaskDelay(1);
        }
    }
    thinking_ = false;
    const char* opening = r == 1 ? simon_opening() : nullptr;

    Lock l(lock_);
    if (gen_ != gen) return;                           // the game moved on meanwhile
    if (opening) opening_ = opening;                   // the text lies in the book, in flash
    Move m; m.promo = out.promo;
    const int from = chess::parseSquare(out.from), to = chess::parseSquare(out.to);
    if (r == 1 && from >= 0 && to >= 0) {
        m.from = (uint8_t)from; m.to = (uint8_t)to;
        if (board_.legal(m)) { commit(m, "engine", true); return; }
    }
    // Never drive the motors on a doubtful answer.
    engineError_ = r == 1 ? "illegal_move" : "search_failed";
    char buf[96]; snprintf(buf, sizeof buf, "{\"type\":\"engine\",\"event\":\"error\",\"error\":\"%s\",\"code\":%d}", engineError_, r);
    core_.publish(buf);
}

void GameController::wake() {
    Lock l(lock_);
    if (engineReady_) engineError_ = nullptr;
    gen_++;
}

const char* GameController::engineSet(const char* name, int32_t v, bool dryRun) {
    for (int i = 0; i < engineSettings_; i++) {
        if (strcmp(def_[i]->name, name)) continue;
        if (v < def_[i]->min || v > def_[i]->max) return "out_of_range";
        if (!dryRun && val_[i] != v) { val_[i] = v; settings_.saveExtra(extraKey(name).c_str(), v); }
        return nullptr;
    }
    return "unknown_setting";
}

// ---------------------------------------------------------------------------
// JSON
// ---------------------------------------------------------------------------
uint64_t GameController::pieces() { Lock l(lock_); return board_.occupancy(); }

void GameController::gameJson(JsonObject o) {
    Lock l(lock_);
    char fen[90]; board_.fen(fen, sizeof fen);
    o["fen"] = fen;
    o["turn"] = board_.whiteToMove() ? "white" : "black";
    o["check"] = board_.inCheck();
    o["result"] = chess::resultName(result_);
    o["moves"] = moves_;
    if (last_[0]) { o["last_move"] = String(last_); o["last_by"] = String(lastBy_); }
    if (opening_) o["opening"] = opening_;
    o["board_matches"] = detector_.synced();
    o["engine_thinking"] = thinking_.load();
}
void GameController::engineJson(JsonObject o) {
    o["name"] = op_engine_name();                      // static string, safe from any task
    o["ready"] = engineReady_;
    o["arena_bytes"] = arenaBytes_;
    o["thinking"] = thinking_.load();
    { Lock l(lock_); if (engineError_) o["error"] = engineError_; }
    JsonArray a = o["settings"].to<JsonArray>();
    for (int i = 0; i < engineSettings_; i++) {
        JsonObject s = a.add<JsonObject>();
        s["name"] = def_[i]->name; s["title"] = def_[i]->title;
        s["min"] = def_[i]->min; s["max"] = def_[i]->max; s["default"] = def_[i]->preset; s["value"] = val_[i].load();
        if (def_[i]->kind == SIMON_CHOICE && def_[i]->choices)
            for (int k = 0; k <= def_[i]->max - def_[i]->min; k++) s["choices"].add(def_[i]->choices[k]);
    }
}
