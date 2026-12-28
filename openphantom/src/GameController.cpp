// SPDX-License-Identifier: MIT
#include "GameController.h"
#include "Lock.h"
#include "BoardPins.h"
#include <esp_heap_caps.h>
#include <simon_book_data.h>
#include <esp_timer.h>
#include <sys/time.h>

using chess::Move;

namespace {
// 64 KB and no more: with 108 KB, two pages requested at once used up the rest, and
// the board could not be reached for minutes (docs/HARDWARE-FINDINGS.md).
constexpr size_t ARENA_TARGET = 64 * 1024;     // docs/ENGINE-API.md
constexpr size_t HEAP_RESERVE = 100 * 1024;    // for WiFi, web server and JSON
constexpr uint32_t PONDER_MS = 120000;         // on the person's time at most: the board may run from its battery
constexpr uint32_t HINT_MS = 2000;
// For each of the two searches that judge a move: a number of positions, so that the same game always
// gets the same review. About 0.3 s on the chip; the time is only a limit for the unforeseen
constexpr int WATCH_MS = 50;                    // so often the game task looks at the pieces
constexpr uint32_t COACH_MS = 20000;            // so long Simon waits after a blunder
constexpr uint32_t JUDGE_NODES = 20000, JUDGE_MS = 2000;
uint16_t hist[pgn::MAX_MOVES];                 // the game as the engine gets it; game task only
uint32_t nowUs() { return (uint32_t)esp_timer_get_time(); }

// Simon's settings that have no effect here: the time per move ends the search before
// any depth or number of nodes would.
bool usable(const char* name) {
    for (const char* n : {"reserve", "depth", "nodes"}) if (!strcmp(n, name)) return false;
    return true;
}

// As delivered Simon plays as well as it can. Its own preset is a casual player who
// overlooks things; the page offers that and weaker ones under "New game".
// It does not give up either: many want to give mate.
int32_t standard(const simon_setting_t* s) { return !strcmp(s->name, "level") ? s->max : !strcmp(s->name, "resign") ? 0 : s->preset; }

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
        const int32_t v = settings_.loadExtra(extraKey(s->name).c_str(), standard(s));
        if (!strcmp(s->name, "level")) levelSetting_ = engineSettings_;
        def_[engineSettings_] = s;
        val_[engineSettings_++] = v < s->min || v > s->max ? standard(s) : v;       // stored by an older version
    }
    Serial.printf("Engine: %s, arena %u of %u free bytes (largest block %u)%s%s\n", op_engine_name(),
                  (unsigned)arenaBytes_, (unsigned)total, (unsigned)largest,
                  engineError_ ? ", ERROR " : "", engineError_ ? engineError_ : "");
    archive_.begin();
    sound_.begin(settings_);
    core_.onRest([this]() { archive_.flush(); save(); });
    // Pawns in the middle stand for the start of a game: the one before is over
    if (resumed_ && (sort_ != Sort::No || signLeft_)) {
        if (game_.count >= WORTH_KEEPING || goesOn()) keep();
        resumed_ = false; board_ = chess::Board(); timing_ = nullptr; lane_ = Lane();
    }
    if (!resumed_) resetHistory();
    else Serial.printf("The game goes on after %d half-moves\n", ply());
}

void GameController::startTask() {
    // Core 1 below MotionCore: a search never delays a step, and core 0 stays
    // free for the network.
    xTaskCreatePinnedToCore(&GameController::taskTrampoline, "game", 8192, this, 1, nullptr, 1);
}
void GameController::taskTrampoline(void* p) {
    auto* g = static_cast<GameController*>(p);
    bool wasHomed = false, atStart = false;
    for (;;) {
        const MotionState m = g->core_.state();
        g->runClock();
        // Not while the board is still joining the WiFi: that disturbs the motor load readings
        const uint32_t joined = g->joinedAt_;
        if (!atStart && millis() > HOME_START_MS && ((joined && millis() - joined > 1500) || millis() > HOME_START_LATEST_MS)) {
            atStart = true;                                      // once: after a failure a person has to look
            if (g->settings_.get(Set::HomeAtStart) && g->core_.mayHomeByItself()) {
                Command c{}; c.type = CmdType::Home;
                g->core_.enqueue(c);
                continue;
            }
        }
        if (!m.homed) wasHomed = false;
        if (m.busy || m.queued) { vTaskDelay(pdMS_TO_TICKS(50)); continue; }
        g->watchBoard();
        bool asked;
        { Lock l(g->lock_); asked = g->hint_.wanted && g->sort_ == Sort::No; }
        if (asked) { g->think(true); continue; }             // needs no motors, so it works even if the board is not homed
        if (g->testing()) { vTaskDelay(pdMS_TO_TICKS(50)); continue; }
        if (g->homeAgain(m)) continue;
        if (g->sort_ == Sort::Runs) {
            if (m.homed) g->sortStep();                          // centring comes after it
        } else if (m.homed && !wasHomed) {                       // before Simon thinks of moving
            wasHomed = true;
            { Lock l(g->lock_); g->repeat_ = g->mayRepeat_; }
            const int how = g->settings_.get(Set::CentreAfterHome);
            if (how && !g->noCentre_.exchange(false)) {
                Command c = g->centring(); c.unseen = how == 1;
                g->core_.enqueue(c);
            }
        } else if (g->repeat_) g->repeatMove();
        else if (m.homed && g->fetchPiece()) {}
        else if (g->signLeft_ && m.homed) g->sortSign();
        else if (m.homed && g->showKing()) {}
        else if (g->gameOver_ != 2) g->tellSimon();
        else if (g->reviewStep(m)) {}
        else if (g->show_.on) g->showStep();
        // Not homed, or no longer after a collision: Simon could not make its move.
        else if (m.homed || OPENPHANTOM_SAFE_MODE) {
            bool go;
            { Lock l(g->lock_); go = g->mayThink(m); }
            if (go && !g->warned()) g->think();
            else if (!go && g->ponder()) continue;       // has taken as long as the pause below
        }
        vTaskDelay(pdMS_TO_TICKS(50));
    }
}

// The motors stopped because their load could not be read for a moment: nothing was in the way, but the
// carriage does not know its place any more. Home again by itself, but only once in a while.
bool GameController::homeAgain(const MotionState& m) {
    if (m.homed) { blindTried_ = false; return false; }
    if (OPENPHANTOM_SAFE_MODE || !m.error || strcmp(m.error, "no_load_reading") || paused_ || !settings_.get(Set::HomeAtStart)
        || boardPins().version != TESTED_BOARD_VERSION) return false;
    if (blindTried_ || (blindAt_ && millis() - blindAt_ < 120000)) return false;
    blindAt_ = millis() | 1; blindTried_ = true;
    vTaskDelay(pdMS_TO_TICKS(1000));
    Command c{}; c.type = CmdType::Home;
    return core_.enqueue(c);
}

// ---------------------------------------------------------------------------
// The game
// ---------------------------------------------------------------------------
// A new record; the players are the same as before
void GameController::startRecord(uint8_t flags) {
    const uint32_t date = flags & pgn::Record::CONTINUED ? game_.date : 0;
    game_.start(board_, flags | (game_.names[0][0] || game_.names[1][0] ? pgn::Record::NAMED : 0));
    game_.date = date; anew_ = true;
}

void GameController::resetHistory() {
    startRecord(0); startMs_ = millis(); keepClock(); ply_ = 0;
    for (auto& m : moved_) m = {};
    nkeys_ = 1; keys_[0] = board_.key();
    result_ = board_.result(); winner_ = result_ != chess::Result::Checkmate ? 0 : board_.whiteToMove() ? 'b' : 'w';
    last_[0] = lastBy_[0] = 0; opening_ = nullptr;
    detector_.reset(); away_ = pawnThere_ = false; promo_ = 0;
}

const simon_time_preset_t* GameController::timingFor(const char* clock) {
    for (int i = 0; i < simon_time_preset_count(); i++) if (!strcmp(simon_time_preset(i)->name, clock)) return simon_time_preset(i);
    uint32_t time = 0, bonus = 0;
    if (strlen(clock) >= sizeof ownName_ || !pgn::readClock(clock, time, bonus)) return nullptr;
    if (clock != ownName_) strlcpy(ownName_, clock, sizeof ownName_);
    char m[12], b[12];
    dtostrf(time / 60000.0, 1, time % 60000 ? 1 : 0, m); dtostrf(bonus / 1000.0, 1, bonus % 1000 ? 1 : 0, b);
    snprintf(ownTitle_, sizeof ownTitle_, bonus ? "%s min + %s s a move" : "%s min", m, b);
    ownTiming_ = {}; ownTiming_.name = ownName_; ownTiming_.title = ownTitle_;
    ownTiming_.control.kind = SIMON_TIME_INCREMENT;
    ownTiming_.control.period[0].time_ms = time; ownTiming_.control.period[0].bonus_ms = bonus;
    return &ownTiming_;
}

// ---------------------------------------------------------------------------
// The running game in flash (GameJournal.h)
// ---------------------------------------------------------------------------
bool GameController::restore() {
    char name[24]; pieces::Position lane;
    GameJournal::State s{ &game_, 0, name, &clock_, &lane, false };
    journal_.begin();
    if (journal_.load(s, [](const char* clock, void* self) -> const simon_time_control_t* {
            auto* g = static_cast<GameController*>(self);
            g->timing_ = g->timingFor(clock);
            return g->timing_ ? &g->timing_->control : nullptr;
        }, this)) {
        if (!name[0]) timing_ = nullptr;
        ply_ = s.before + game_.count;
        playRecord();
        result_ = board_.result();
        resumed_ = result_ == chess::Result::Ongoing;
    }
    if (!resumed_) { game_ = {}; board_ = chess::Board(); timing_ = nullptr; ply_ = 0; return false; }
    for (int r = 0; r < 10; r++) for (int f = 0; f < 10; f++) if (lane.at[r][f]) lane_.put(lane.at[r][f], f, r);
    startMs_ = millis(); anew_ = false;
    away_ = s.away;                                    // then all pieces at home mean: a person wants a new game
    return true;
}

bool GameController::standsAs(const Matrix& seen) const {
    for (int s = 0; s < 64; s++) if (seen.cell[chess::rankOf(s) + 1][chess::fileOf(s) + 1] != (board_.at(s) != 0)) return false;
    return true;
}

void GameController::save() {
    if (xSemaphoreTake(lock_, 0) != pdTRUE) return;    // the next time will do
    // An exercise from its set-up on, which takes minutes: afterwards nobody could tell which piece is which
    if (show_.on || result_ != chess::Result::Ongoing || !(begun() || (practice() && away_))) journal_.close();
    else {
        char name[24]; strlcpy(name, timing_ ? timing_->name : "", sizeof name);
        simon_clock_t clock = clock_;
        if (timing_) simon_clock_pause(&clock, micros());
        pieces::Position lane; lane_.addTo(lane);
        timeval now; gettimeofday(&now, nullptr);
        if (!game_.date && (uint32_t)now.tv_sec > pgn::CLOCK_SET) { game_.date = (uint32_t)(now.tv_sec - (millis() - startMs_) / 1000); anew_ = true; }
        journal_.keep({ &game_, ply_ - game_.count, name, &clock, &lane, away_ }, used_, anew_);
        anew_ = false;
    }
    xSemaphoreGive(lock_);
}

const char* GameController::newGame(const char* fen, const char* clock, bool tidy, uint8_t kind) {
    chess::Board b;
    if (fen && !b.setFen(fen)) return "bad_fen";
    Lock l(lock_);
    const simon_time_preset_t* timing = nullptr;
    if (clock && *clock && strcmp(clock, "none") && !(timing = timingFor(clock))) return "bad_clock";
    const bool shown = show_.on;
    startGame(b, timing, tidy, kind);
    if (shown) { show_.on = false; showEvent("ended"); }
    return nullptr;
}

bool GameController::setUpStart() {
    if (OPENPHANTOM_SAFE_MODE) return false;
    const MotionState now = core_.state();
    char clock[24] = "";
    {
        Lock l(lock_);
        const uint64_t want = onBoard();
        if (!now.homed || now.busy || now.queued || sort_ != Sort::No || testing() || board_.occupancy() == chess::Board().occupancy()
            || (seen_ & ~want) || __builtin_popcountll(want & ~seen_) > 2) return false;
        if (timing_) strlcpy(clock, timing_->name, sizeof clock);
    }
    return !newGame(nullptr, clock);
}

pieces::Position GameController::standing() const {
    const uint64_t want = onBoard();
    pieces::Position p;
    for (int s = 0; s < 64; s++) if (want >> s & 1) p.at[chess::rankOf(s) + 1][chess::fileOf(s) + 1] = board_.at(s);
    lane_.addTo(p);
    return p;
}
void GameController::sortTo(const pieces::Position& now, const pieces::Position& before, bool onlyIf) {
    sortNow_ = now; sortBefore_ = before; sortTries_ = 0; sortLooked_ = false; sortOnlyIf_ = onlyIf;
    sort_ = Sort::Runs;
}

const char* GameController::startGame(const chess::Board& b, const simon_time_preset_t* timing, bool tidy, uint8_t kind) {
    // A finished game has been handed over with its last move. The show is nobody's game.
    if (!show_.on && result_ == chess::Result::Ongoing && (game_.count >= WORTH_KEEPING || goesOn())) keep();
    // The motors put the pieces back, the taken ones too, if they stand as in the game that ends
    noteTaken();
    const Matrix m = core_.board();
    const MotionState now = core_.state();
    const uint64_t want = onBoard();
    const bool sorting = sort_ != Sort::No && !sortWaits_;         // already carrying pieces: go on from there
    const pieces::Position p = sorting ? sortNow_ : standing(), before = sorting ? sortBefore_ : p;
    const bool moving = now.busy || now.queued;
    tidy = tidy && !OPENPHANTOM_SAFE_MODE
        && (sorting || (sort_ == Sort::No && now.homed && (moving || (b.occupancy() != seen_ && !(seen_ & ~want) && __builtin_popcountll(want & ~seen_) <= 2))));
    lane_.reset(m.cell);
    noCentre_ = sort_ != Sort::No && !tidy;
    board_ = b; resumed_ = false;
    timing_ = timing; king_ = King::Calm;
    if (timing_) {
        simon_clock_setup(&clock_, &timing_->control, &timing_->control);
        simon_clock_start(&clock_, !b.whiteToMove(), micros()); simon_clock_pause(&clock_, micros());     // runs from the first move on
    }
    mayRepeat_ = repeat_ = checkPlay_ = paused_ = false;
    sort_ = Sort::No; sortWaits_ = false;
    if (tidy) sortTo(p, before, !sorting);
    if (engineReady_) engineError_ = nullptr;
    if (online() && !(kind & pgn::Record::ONLINE)) memset(game_.names, 0, sizeof game_.names);      // those of a server mean nothing here
    resetHistory();
    game_.flags |= kind & (pgn::Record::ONLINE | pgn::Record::PRACTICE);
    changed(); drawOk_ = false; hopeless_ = 0; warning_ = Warning();
    core_.publish("{\"type\":\"game\",\"event\":\"new\",\"ply\":0}");
    return nullptr;
}

const char* GameController::takeback(int n, bool tidy, int at) {
    Lock l(lock_);
    if (at >= 0 && at != ply_) return "stale_move";
    if (show_.on) return "show_runs";
    if (testing()) return "sensor_test";
    if (result_ != chess::Result::Ongoing) return "game_over";      // it is in the archive already
    if (n <= 0) n = simonOn() && engineReady_ && !engineTurn() ? 2 : 1;
    return undo(n, tidy);
}

const char* GameController::undo(int n, bool tidy) {
    if (n > game_.count) return "no_moves";
    const MotionState now = core_.state();
    if (now.busy || now.queued || sort_ != Sort::No || promo_) return "busy";
    if (tidy && !OPENPHANTOM_SAFE_MODE) {
        if (!now.homed) return "not_homed";
        if (!boardFits()) return "board_differs";
    } else tidy = false;
    pieces::Position p = standing();
    // In an exercise a move goes back at once: a pawn that a hand has pushed to the last rank is still a pawn
    if (practice() && n == 1 && pawnThere_) p.at[chess::rankOf(promoOn_) + 1][chess::fileOf(promoOn_) + 1] = chess::rankOf(promoOn_) ? 'P' : 'p';
    pawnThere_ = false;
    // Play the game again up to there
    game_.count -= n; ply_ = ply_ - n; anew_ = true; resumed_ = false;
    for (auto& m : moved_) if (m.ply > ply_) m = {};
    playRecord();
    for (int i = 0; timing_ && i < n; i++) if (simon_clock_takeback(&clock_) < 0) timing_ = nullptr;      // too long ago: no clock from here on
    result_ = chess::Result::Ongoing; winner_ = 0; king_ = King::Calm; opening_ = nullptr;
    mayRepeat_ = repeat_ = checkPlay_ = paused_ = false;
    detector_.reset(); changed(); drawOk_ = false; hopeless_ = 0; warning_ = Warning();
    if (tidy) sortTo(p, p, false);
    char buf[80]; snprintf(buf, sizeof buf, "{\"type\":\"game\",\"event\":\"takeback\",\"moves\":%d,\"ply\":%d}", n, ply());
    core_.publish(buf);
    return nullptr;
}

void GameController::playRecord() {
    board_.setFen(game_.fen);
    nkeys_ = 1; keys_[0] = board_.key();
    last_[0] = lastBy_[0] = 0;
    for (int i = 0; i < game_.count; i++) {
        const Move m = pgn::unpack(game_.moves[i]);
        board_.apply(m);
        if (board_.halfmoves() == 0) nkeys_ = 0;
        if (nkeys_ < 101) keys_[nkeys_++] = board_.key();
        if (i < game_.count - 1) continue;
        chess::moveText(m, last_);
        strlcpy(lastBy_, show_.on ? "show" : game_.moves[i] & pgn::BY_SIMON ? "engine" : "hand", sizeof lastBy_);
    }
}

// ---------------------------------------------------------------------------
// The show: famous games, one after the other
// ---------------------------------------------------------------------------
int GameController::showLength() const { return show_.game() ? famous::length(famous::GAMES[show_.game() - 1].moves) : (int)sent_.moves.size(); }
bool GameController::showMove(int n, Move& m) const {
    if (!show_.game()) { if (n >= (int)sent_.moves.size()) return false; m = pgn::unpack(sent_.moves[n]); return true; }
    char letter;
    const char* t = famous::move(famous::GAMES[show_.game() - 1].moves, n, letter);
    if (!t) return false;
    m.from = (uint8_t)chess::parseSquare(t); m.to = (uint8_t)chess::parseSquare(t + 2); m.promo = letter;
    return true;
}

const char* GameController::load(const char* text, String& where) {
    pgn::Reader r;
    if (!r.read(text)) { where = r.bad; return "bad_pgn"; }
    Lock l(lock_);
    if (show_.on && !show_.game()) return "show_runs";             // it is being played
    sent_ = std::move(r);
    return nullptr;
}

void GameController::showEvent(const char* what) {
    char buf[96];
    snprintf(buf, sizeof buf, "{\"type\":\"show\",\"event\":\"%s\",\"position\":%d,\"game\":%d}", what, show_.at + 1, show_.game());
    core_.publish(buf);
}

const char* GameController::show(const ShowOrder& o) {
    const char* const a = o.action ? o.action : "";
    auto is = [a](const char* t) { return !strcmp(a, t); };
    bool known = !*a;
    for (const char* t : { "start", "stop", "pause", "resume", "next", "previous", "forward", "back" }) known |= is(t);
    if (!known) return "bad_action";
    Lock l(lock_);
    if (!show_.count) for (int i = 0; i < famous::COUNT; i++) show_.list[show_.count++] = (uint8_t)(i + 1);
    const int count = o.count ? o.count : show_.count;
    if (o.position < 0 || o.position > count) return "bad_position";
    // Refuse before anything is changed
    if (*a && !is("start") && !show_.on) return "show_off";
    if ((is("forward") || is("back")) && !show_.paused) return "not_paused";
    if (is("start")) {
        if (testing()) return "sensor_test";
        if (!OPENPHANTOM_SAFE_MODE && !core_.state().homed) return "not_homed";
    }
    if (is("back")) { const char* e = undo(1, true); if (e) return e; show_.over = false; }

    for (int i = 0; i < o.count; i++) if (!o.list[i] && sent_.moves.empty()) return "no_pgn";
    const int was = show_.game();
    if (o.count) { memcpy(show_.list, o.list, o.count); show_.count = o.count; if (show_.at >= o.count) show_.at = 0; }
    if (o.repeat >= 0) show_.repeat = (uint8_t)o.repeat;
    if (o.seconds >= 0) show_.seconds = o.seconds;
    if (o.autoplay >= 0) show_.autoplay = o.autoplay;
    if (o.position) show_.at = o.position - 1;
    else if (is("next")) show_.at = (show_.at + 1) % show_.count;
    else if (is("previous")) show_.at = (show_.at + show_.count - 1) % show_.count;

    const bool jump = show_.on && (o.position || is("next") || is("previous") || was != show_.game());
    if (is("start") || jump) {
        startGame(showBoard(), nullptr, true);         // before `on` is set: the person's game goes into the archive
        const bool paused = show_.paused && !is("start");          // another game while paused: it waits as well
        show_.on = true; show_.paused = paused; show_.over = false; show_.step = 0;
        show_.next = millis() + 1000;
        showEvent("game");
    } else if (is("stop")) {
        startGame(chess::Board(), nullptr, true);
        show_.on = show_.paused = false;
        showEvent("ended");
    } else if (is("pause")) { if (!show_.paused) { show_.paused = true; showEvent("paused"); } }
    else if (is("resume")) {
        show_.paused = paused_ = false; show_.next = millis();
        if (sort_ == Sort::Stopped) { sortTries_ = 0; sort_ = Sort::Runs; }
        showEvent("resumed");
    } else if (is("forward")) { paused_ = false; show_.step = 1; }
    return nullptr;
}

// Game task, motors at rest
void GameController::showStep() {
    Lock l(lock_);
    if (!show_.on || paused_ || (show_.paused && !show_.step) || (!show_.step && (int32_t)(millis() - show_.next) < 0)) return;
    if (!OPENPHANTOM_SAFE_MODE && !(core_.state().homed && boardFits())) return;        // a person has to look
    Move m;
    if (!show_.over && showMove(game_.count, m)) {
        show_.step = 0;
        if (!board_.legal(m)) { show_.on = false; showEvent("ended"); return; }          // cannot happen: tested on the desktop
        commit(m, "show", true);
        show_.next = millis() + show_.seconds * 1000;
        return;
    }
    if (!show_.over) {                                 // let it be looked at for a moment
        show_.over = true; show_.step = 0;
        show_.next = millis() + max(show_.seconds, 5) * 1000;
        showEvent("over");
        return;
    }
    if (!show_.autoplay || (!show_.repeat && show_.at + 1 >= show_.count)) { show_.paused = true; show_.step = 0; showEvent("paused"); show_.over = false; return; }
    if (show_.repeat != 2) show_.at = (show_.at + 1) % show_.count;
    startGame(showBoard(), nullptr, true);
    show_.over = false; show_.next = millis() + 1000;
    showEvent("game");
}

void GameController::showJson(JsonObject o) {
    static const char* const REPEAT[] = { "off", "all", "one" };
    Lock l(lock_);
    o["on"] = show_.on; o["paused"] = show_.paused;
    o["position"] = show_.at + 1;
    JsonArray list = o["list"].to<JsonArray>();
    const int count = show_.count ? show_.count : famous::COUNT;
    for (int i = 0; i < count; i++) list.add(show_.count ? show_.list[i] : i + 1);
    if (show_.on) { o["game"] = show_.game(); o["title"] = String(showTitle()); o["half_move"] = game_.count; o["half_moves"] = showLength(); }
    if (!sent_.moves.empty()) { JsonObject p = o["pgn"].to<JsonObject>(); p["title"] = String(sent_.title); p["half_moves"] = sent_.moves.size(); }
    o["repeat"] = REPEAT[show_.repeat]; o["seconds"] = show_.seconds; o["autoplay"] = show_.autoplay;
    JsonArray games = o["games"].to<JsonArray>();
    for (int i = 0; i < famous::COUNT; i++) {
        JsonObject g = games.add<JsonObject>();
        g["game"] = i + 1; g["title"] = famous::GAMES[i].who; g["half_moves"] = famous::length(famous::GAMES[i].moves);
    }
}

// ---------------------------------------------------------------------------
// A promoted pawn: the motors take it to the lane and bring the piece from there, if the board
// knows one. After a move by hand only if the setting `promote` says so; otherwise the person has done it.
// ---------------------------------------------------------------------------
bool GameController::fetchPiece() {
    Lock l(lock_);
    if (!promo_ || paused_ || sort_ != Sort::No || !boardFits()) return false;
    pieces::Position p = standing();
    char& there = p.at[chess::rankOf(promoOn_) + 1][chess::fileOf(promoOn_) + 1];
    const char piece = promo_;
    promo_ = 0;
    if (there != piece || !lane_.has(piece)) return false;
    there = piece < 'a' ? 'P' : 'p';
    sortTo(p, p, false);
    return true;
}

// A move by hand that is not legal: put it back, if a piece stands where none should be
void GameController::correctMove() {
    if (OPENPHANTOM_SAFE_MODE || !settings_.get(Set::Correct) || !core_.state().homed || !(seen_ & ~onBoard())) return;
    Command c{}; c.type = CmdType::AutoSetup; c.id = nextId_++;
    board_.fen(c.target, sizeof c.target);
    core_.enqueue(c);
}

// A piece has left its square, and nothing has arrived anywhere: it may stand too far off the middle to
// be seen. Or the person still has it in the hand; then pulling does no harm, and we do it only once.
void GameController::findPiece() {
    if (OPENPHANTOM_SAFE_MODE || paused_ || sort_ != Sort::No || engineTurn() || !core_.state().homed) return;
    Move likely[2]; int n = 0;
    if (hint_.there) likely[n++] = hint_.move;
    if (ponder_.gen == gen_ && chess::parseMove(String(ponder_.guess).substring(0, 4).c_str(), likely[n])) n++;
    static uint8_t at[chess::MoveDetector::MAX_SEARCH];
    const int count = detector_.search(board_, seen_, likely, n, at);
    if (!count) return;
    Command c{}; c.type = CmdType::Find; c.id = findId_ = nextId_++; c.squares = findSeen_ = seen_;
    for (int i = 0; i < count; i++) c.target[i] = at[i] + 1;
    const uint64_t missing = onBoard() & ~seen_;
    for (int s = 0; s < 64; s++) if (missing >> s & 1 && (board_.at(s) < 'a') == board_.whiteToMove()) { chess::squareName(s, findFrom_); break; }
    char buf[96]; snprintf(buf, sizeof buf, "{\"type\":\"game\",\"event\":\"looks_for\",\"from\":\"%s\",\"squares\":%d}", findFrom_, count);
    if (core_.enqueue(c)) core_.publish(buf); else findId_ = 0;
}

static uint64_t squares(const Matrix& m) {
    uint64_t occ = 0;
    for (int s = 0; s < 64; s++) if (m.cell[chess::rankOf(s) + 1][chess::fileOf(s) + 1]) occ |= 1ULL << s;
    return occ;
}

const char* GameController::play(const char* text, bool physical, int at, Played& done) {
    done = Played();
    Move m;
    Lock l(lock_);
    done.ply = ply_;
    if (at >= 0 && at != ply_) {
        // Made already, and only the answer was lost? Others may have followed: Simon answers fast
        if (!pgn::isMove(game_, at - (ply_ - game_.count), text)) return "stale_move";
        done.ply = at + 1; done.repeated = true;
        const auto& last = moved_[done.ply & 3];
        if (last.ply == done.ply) done.id = last.id;
        return nullptr;
    }
    if (!chess::parseMove(text, m)) {
        const int n = pgn::readSan(board_, text, m);
        if (n != 1) return n ? "ambiguous_move" : "bad_move";
    }
    if (result_ != chess::Result::Ongoing || timeUp()) return "game_over";
    if (testing()) return "sensor_test";
    if (show_.on) return "show_runs";
    if (simonOn() && engineReady_ && !engineError_ &&
        board_.whiteToMove() == (settings_.get(Set::EngineSide) == 0)) return "engine_turn";
    if (board_.needsPromotion(m) && !m.promo) m.promo = 'q';
    if (!board_.legal(m)) return "illegal_move";
#if !OPENPHANTOM_SAFE_MODE
    // A move that the motors cannot even begin must not count
    if (physical) {
        const MotionState now = core_.state();
        if (sort_ == Sort::Runs) return "busy";
        if (!now.homed) return "not_homed";
        if (!now.busy && !now.queued) {
            const Matrix b = core_.board();
            auto there = [&](int s) { return b.cell[chess::rankOf(s) + 1][chess::fileOf(s) + 1]; };
            if (!there(m.from)) return "no_piece";
            if (there(m.to) && board_.captureSquare(m) != m.to) return "occupied";
            if (!boardFits(squares(b))) return "board_differs";        // else the motors would work among pieces that the game does not know
        }
    }
#endif
    commit(m, "api", physical);
    if (ply_ == done.ply) return "game_over";           // the time was up this very moment
    done.ply = ply_;
    if (physical && !OPENPHANTOM_SAFE_MODE) done.id = lastPlay_.id;
    return nullptr;
}

const char* GameController::resign(int side) {
    Lock l(lock_);
    if (show_.on) return "show_runs";
    if (result_ != chess::Result::Ongoing) return "game_over";
    if (!begun()) return "no_moves";
    if (side < 0) side = simonOn() ? !settings_.get(Set::EngineSide) : !board_.whiteToMove();
    end(chess::Result::Resigned, side ? 'w' : 'b', "resigned");
    return nullptr;
}

const char* GameController::finish(const char* result, const char* winner) {
    const char w = !strcmp(winner, "white") ? 'w' : !strcmp(winner, "black") ? 'b' : 0;
    chess::Result why = chess::Result::Ongoing;
    for (const auto r : { chess::Result::Repetition, chess::Result::FiftyMoves, chess::Result::Material, chess::Result::Time, chess::Result::Resigned, chess::Result::Agreed })
        if (!strcmp(result, chess::resultName(r))) why = r;
    if (why == chess::Result::Ongoing) return "bad_result";
    if ((why == chess::Result::Resigned && !w) || (w && why != chess::Result::Resigned && why != chess::Result::Time) || (!w && *winner)) return "bad_winner";
    Lock l(lock_);
    if (!online()) return "not_online";
    if (result_ != chess::Result::Ongoing) return "game_over";
    if (!begun()) return "no_moves";
    end(why, w, why == chess::Result::Time ? "time_up" : w ? "resigned" : "draw");
    return nullptr;
}

void GameController::players(const char* white, const char* black) {
    Lock l(lock_);
    if (white) game_.name(true, white);
    if (black) game_.name(false, black);
    anew_ = true;
    core_.publish("{\"type\":\"game\",\"event\":\"players\"}");
}

const char* GameController::draw() {
    Lock l(lock_);
    if (show_.on) return "show_runs";
    if (result_ != chess::Result::Ongoing) return "game_over";
    if (!begun()) return "no_moves";
    if (simonOn()) {
        if (engineTurn()) return "engine_turn";         // it answers with its next move on the board
        if (!drawOk_) return "draw_declined";
    }
    end(chess::Result::Agreed, 0, "draw");
    return nullptr;
}

void GameController::end(chess::Result why, char winner, const char* event) {
    result_ = why; winner_ = winner;
    keep();
    changed();                                         // ends a search
    char buf[48]; snprintf(buf, sizeof buf, "{\"type\":\"game\",\"event\":\"%s\"}", event);
    core_.publish(buf);
}

const char* GameController::hint() {
    Lock l(lock_);
    if (show_.on) return "show_runs";
    if (testing()) return "sensor_test";
    if (result_ != chess::Result::Ongoing) return "game_over";
    if (online()) return "online_game";
    if (practice()) return "practice_game";
    if (!engineReady_) return "no_engine";
    if (engineTurn()) return "engine_turn";
    if (!hint_.there) hint_.wanted = true;
    return nullptr;
}

void GameController::commit(const Move& m, const char* by, bool physical) {
    const uint32_t used = timing_ ? simon_clock_used(&clock_, micros()) : 0;
    if (timing_ && !simon_clock_move(&clock_, micros())) { timeUp(); return; }       // too late
    resumed_ = false;
    Command c{};
    c.type = CmdType::Play; c.speed = 0;
    c.fromFile = chess::fileOf(m.from) + 1; c.fromRank = chess::rankOf(m.from) + 1;
    c.toFile   = chess::fileOf(m.to) + 1;   c.toRank   = chess::rankOf(m.to) + 1;
    const int cap = board_.captureSquare(m);
    // Taken by a hand: it turns up in the lane. By the motors: they will say where they have put it
    noteTaken();
    const char takes = cap >= 0 ? board_.at(cap) : 0;
    const bool byMotors = physical && !OPENPHANTOM_SAFE_MODE;
    lane_.moved(byMotors ? 0 : takes, core_.board().cell);
    if (cap >= 0) { c.capFile = chess::fileOf(cap) + 1; c.capRank = chess::rankOf(cap) + 1; }
    if (board_.isCastling(m)) {
        const Move r = chess::Board::castlingRook(m);
        c.rookFromFile = chess::fileOf(r.from) + 1; c.rookToFile = chess::fileOf(r.to) + 1;
    }

    c.ply = ply_ + 1;
    c.squares = before_ = board_.occupancy(); lastPlay_ = c; mayRepeat_ = checkPlay_ = physical && !OPENPHANTOM_SAFE_MODE; repeat_ = false;
    paused_ = false;

    if (!begun()) startMs_ = millis();
    if (game_.count == pgn::MAX_MOVES) {               // full: go on in a second record
        RecordPtr r = snapshot(false);
        if (r) r->flags |= pgn::Record::GOES_ON;
        if (!show_.on && !practice()) archive_.add(std::move(r));
        startRecord(pgn::Record::CONTINUED | (game_.flags & (pgn::Record::ONLINE | pgn::Record::PRACTICE))); keepClock();
    }
    game_.add(m, board_.whiteToMove(), !strcmp(by, "engine"), level());
    ply_++;
    used_[ply_ % GameJournal::RECENT] = used;
    board_.apply(m);
    if (board_.halfmoves() == 0) nkeys_ = 0;
    if (nkeys_ < 101) keys_[nkeys_++] = board_.key();
    int same = 0;
    for (int i = 0; i < nkeys_; i++) same += keys_[i] == keys_[nkeys_ - 1];
    result_ = board_.result();
    if (result_ == chess::Result::Ongoing && same >= (online() ? 5 : 3)) result_ = chess::Result::Repetition;
    if (result_ == chess::Result::Checkmate) winner_ = board_.whiteToMove() ? 'b' : 'w';
    if (result_ != chess::Result::Ongoing && !show_.on) keep();
    king_ = !simonOn() || show_.on ? King::Calm          // in games against Simon
          : result_ == chess::Result::Checkmate ? King::Mate : board_.inCheck() ? King::Check : King::Calm;
    chess::moveText(m, last_);
    strlcpy(lastBy_, by, sizeof lastBy_);
    detector_.reset();
    changed(); drawOk_ = false;

    JsonDocument d;
    d["type"] = "game"; d["event"] = "move"; d["move"] = last_; d["by"] = by; d["ply"] = ply();
#if !OPENPHANTOM_SAFE_MODE
    lastPlay_.id = c.id = nextId_++;
    if (physical) { d["id"] = c.id; moved_[c.ply & 3] = { c.ply, c.id }; }         // of the `motion` event that follows
#endif
    if (cap >= 0) d["capture"] = true;
    // The motors exchange the pawn if the board knows such a piece in the lane; else a person has to
    pawnThere_ = false;
    if (m.promo) {
        const char piece = board_.at(m.to);
        const bool fetch = !OPENPHANTOM_SAFE_MODE && lane_.has(piece) && (physical || (!strcmp(by, "hand") && settings_.get(Set::Promote)));
        promo_ = fetch ? piece : 0; promoOn_ = m.to; pawnThere_ = !fetch && !physical;
        if (!fetch && physical) d["swap_piece"] = String(m.promo);
    }
    if (result_ != chess::Result::Ongoing) d["result"] = chess::resultName(result_);
    d["at_ms"] = (uint32_t)millis();
    char buf[240]; serializeJson(d, buf); core_.publish(buf);
#if !OPENPHANTOM_SAFE_MODE
    if (takes && byMotors) onTheWay_.push_back({ c.id, takes });
    // At once: while the carriage travels, the game task gets no time to see that the motors run
    if (physical) stopClock();
    if (physical && !core_.enqueue(c)) core_.publish("{\"type\":\"error\",\"error\":\"queue_full\"}");
#endif
}

// The game as it stands, for the archive or a download.
RecordPtr GameController::snapshot(bool lock) {
    if (!lock && result_ != chess::Result::Ongoing && !show_.on && simonOn() && game_.level[0])
        gameOver_ = !winner_ ? 0 : (winner_ == 'w') == (settings_.get(Set::EngineSide) == 1) ? 1 : -1;
    if (lock) xSemaphoreTake(lock_, portMAX_DELAY);
    RecordPtr r = copyRecord(game_);
    const chess::Result why = result_;
    const char winner = winner_;
    if (lock) xSemaphoreGive(lock_);
    if (!r) return r;
    r->reason = why;
    r->score = why == chess::Result::Ongoing ? pgn::Score::Open : winner == 'w' ? pgn::Score::White : winner == 'b' ? pgn::Score::Black : pgn::Score::Draw;
    // A side that has not moved yet: whoever would do it
    for (int s = 0; s < 2; s++) {
        if (r->seats[s]) continue;
        const bool simon = simonOn() && settings_.get(Set::EngineSide) == s;
        r->seats[s] = simon ? pgn::Record::SIMON : pgn::Record::HUMAN;
        if (simon && !r->level[0]) r->level[0] = r->level[1] = (uint8_t)(level() + 1);
    }
    // When it began, even if the clock has been set only later
    // In milliseconds, or it would be a second more or less each time, and one day around midnight
    if (r->date) return r;                             // known already, perhaps from before a restart
    timeval now; gettimeofday(&now, nullptr);
    r->date = (uint32_t)now.tv_sec > pgn::CLOCK_SET ? (uint32_t)((now.tv_sec * 1000LL + now.tv_usec / 1000 - (millis() - startMs_)) / 1000) : 0;
    return r;
}

// What the motors have carried to the lane since the last call
void GameController::noteTaken() {
    MotionCore::Taken t;
    while (core_.taken(takenSeen_, t)) for (size_t i = 0; i < onTheWay_.size(); i++) {
        if (onTheWay_[i].id != t.id) continue;
        lane_.put(onTheWay_[i].piece, t.f, t.r);
        // A new game has been asked for meanwhile: it belongs to the pieces to be put back
        if (sort_ != Sort::No) sortNow_.at[t.r][t.f] = sortBefore_.at[t.r][t.f] = onTheWay_[i].piece;
        onTheWay_.erase(onTheWay_.begin() + i);
        break;
    }
}

// Did the person move a piece? Uses the scans MotionCore makes while idle.
void GameController::watchBoard() {
    const Matrix m = core_.board();
    const MotionState now = core_.state();
    const uint64_t occ = squares(m);
    char clock[24] = "";
    {
        Lock l(lock_);
        seen_ = occ;
        noteTaken();
        if (now.busy || now.queued || sort_ == Sort::Runs) { setUp_ = 0; return; }
        if (testing()) { setUp_ = 0; detector_.reset(); return; }
        if (millis() > 3000) {                         // right after the start the sensors may not see everything yet
            lane_.look(m.cell);
            // What lies there already is not the next piece taken
            if (!laneSeen_) { laneSeen_ = true; lane_.moved(0, m.cell); }
        }
        if (checkPlay_ && now.lastCmdId == lastPlay_.id) {  // our move is over
            checkPlay_ = false;
            if (!now.error) { mayRepeat_ = false; detector_.trust(); }
        }
        if (findId_ && now.lastCmdId == findId_) {
            findId_ = 0;
            if (!now.error && occ == findSeen_) {
                sound_.play(Sound::WrongMove);
                char buf[72]; snprintf(buf, sizeof buf, "{\"type\":\"game\",\"event\":\"not_found\",\"from\":\"%s\"}", findFrom_); core_.publish(buf);
            }
        }
        // The motors have given up, so a hand has to take these away
        if (!mayRepeat_ && !onTheWay_.empty()) { for (const OnTheWay& t : onTheWay_) lane_.moved(t.piece, m.cell); onTheWay_.clear(); }
        if (show_.on) { setUp_ = 0; return; }          // nobody else moves during the show
        if (result_ == chess::Result::Ongoing) {
            Move mv;
            if (detector_.feed(board_, occ, mv)) {
                if (mv.promo) mv.promo = "qqrbn"[settings_.get(Set::Promote)];
                commit(mv, "hand", false);
            } else if (detector_.wrong()) {
                sound_.play(Sound::WrongMove); core_.publish("{\"type\":\"game\",\"event\":\"wrong_move\"}");
                correctMove();
            } else if (const int s = settings_.get(Set::FindMove); s && detector_.rested(s * 1000 / WATCH_MS)) findPiece();
        }
        // All pieces are back where a game starts, for 3 s, and this game is somewhere else
        constexpr uint64_t START = 0xFFFF00000000FFFFULL;
        if (occ != START && !away_) away_ = anew_ = true;      // else somebody plays on the page only, and the pieces never moved
        setUp_ = away_ && occ == START && board_.occupancy() != START ? setUp_ + 1 : 0;
        if (setUp_ < 60) return;
        setUp_ = 0;
        if (timing_) strlcpy(clock, timing_->name, sizeof clock);
    }
    newGame(nullptr, clock);
}

// Good enough for the motors to make a move: no piece where none should be, the last move has arrived,
// and at most two others stand too far off the middle to be seen.
bool GameController::boardFits(uint64_t seen) const {
    const uint64_t want = onBoard(), missing = want & ~seen;
    const int to = last_[0] ? chess::parseSquare(String(last_).substring(2, 4).c_str()) : -1;
    return !(seen & ~want) && __builtin_popcountll(missing) <= 2 && !(to >= 0 && missing >> to & 1);
}

// ---------------------------------------------------------------------------
// The chess clock. It stands still before the first move, while the motors run, while
// pieces are sorted and after Stop: nobody pays for what the board does.
// ---------------------------------------------------------------------------
void GameController::runClock() {
    Lock l(lock_);
    const MotionState m = core_.state();               // now, not before the lock: a move may have been given to the motors meanwhile
    if (result_ != chess::Result::Ongoing) stopClock();      // so that the last times stay
    if (!timing_ || result_ != chess::Result::Ongoing || timeUp()) return;
    // After a restart it waits for the next move: perhaps nobody sits at the board yet
    const bool run = begun() && !resumed_ && !m.busy && !m.queued && sort_ == Sort::No && !paused_
                  && (OPENPHANTOM_SAFE_MODE ? boardFits() : m.homed);
    if (run == (clock_.running != 0)) return;
    if (run) simon_clock_resume(&clock_, micros()); else simon_clock_pause(&clock_, micros());
    core_.publish("{\"type\":\"clock\"}");
}

// Holds lock_
void GameController::stopClock() {
    if (timing_ && clock_.running) simon_clock_pause(&clock_, micros());
}

// Has a flag fallen? Then the game is over. Whoever has only the king left cannot win.
bool GameController::timeUp() {
    const int flag = timing_ && result_ == chess::Result::Ongoing ? simon_clock_flag(&clock_, micros()) : SIMON_FLAG_NONE;
    if (flag == SIMON_FLAG_NONE) return false;
    const bool whiteWins = flag == SIMON_FLAG_BLACK;
    int pieces = 0;
    for (int s = 0; s < 64; s++) if (board_.at(s) && (board_.at(s) < 'a') == whiteWins) pieces++;
    result_ = chess::Result::Time;
    winner_ = pieces < 2 ? 0 : whiteWins ? 'w' : 'b';
    keep();
    changed();
    sound_.play(Sound::TimeUp);
    core_.publish("{\"type\":\"game\",\"event\":\"time_up\"}");
    return true;
}

// For the PGN, if it is a plain one: minutes for the whole game, seconds for a move
void GameController::keepClock() {
    if (!timing_) return;
    const simon_time_control_t& c = timing_->control;
    if ((c.kind != SIMON_TIME_INCREMENT && c.period[0].bonus_ms) || c.kind == SIMON_TIME_PER_MOVE || c.period[1].time_ms || c.period[0].time_ms / 60000 > 255
        || c.period[0].time_ms % 60000 || c.period[0].bonus_ms % 1000 || c.period[0].bonus_ms > 255000) return;
    game_.minutes = c.period[0].time_ms / 60000; game_.bonus = c.period[0].bonus_ms / 1000;
}

// ---------------------------------------------------------------------------
// Check and mate, shown by the king itself once the move has arrived
// ---------------------------------------------------------------------------
int GameController::kingSquare() const {
    for (int s = 0; s < 64; s++) if (board_.at(s) == (board_.whiteToMove() ? 'K' : 'k')) return s;
    return -1;
}
uint64_t GameController::onBoard() const {
    const uint64_t all = board_.occupancy();
    return king_ == King::Gone ? all & ~(1ULL << kingSquare()) : all;
}
bool GameController::showKing() {
    Lock l(lock_);
    if ((king_ != King::Check && king_ != King::Mate) || paused_ || !boardFits()) return false;
    const bool mate = king_ == King::Mate;
    const int s = kingSquare();
    king_ = mate && settings_.get(Set::KingShow) ? King::Gone : King::Calm;
    if (!settings_.get(Set::KingShow) || s < 0) return false;
    Command c{};
    c.type = CmdType::King; c.id = nextId_++; c.mate = mate;
    c.fromFile = c.toFile = chess::fileOf(s) + 1; c.fromRank = c.toRank = chess::rankOf(s) + 1;
    if (king_ == King::Gone) onTheWay_.push_back({ c.id, board_.at(s) });
    stopClock();
    core_.enqueue(c);
    return true;
}

// The motors were stopped, or ran into something, and the board has homed since. If the
// pieces still stand as before the move, make it now. If not, a person has to finish it.
void GameController::repeatMove() {
    Command c;
    {
        Lock l(lock_);
        repeat_ = false;
        if (!mayRepeat_) return;
        mayRepeat_ = false;                            // once
        c = lastPlay_;
        const uint64_t taken = c.capFile ? 1ULL << ((c.capRank - 1) * 8 + c.capFile - 1) : 0;
        if (taken && seen_ == (before_ & ~taken)) c.capFile = c.capRank = 0;      // the taken piece is gone already
        else if (seen_ != before_) return;
        for (OnTheWay& t : onTheWay_) if (t.id == c.id) t.id = nextId_;
        lastPlay_.id = c.id = nextId_++;
        moved_[c.ply & 3] = { c.ply, c.id };
        checkPlay_ = true;
        stopClock();
    }
    core_.publish("{\"type\":\"game\",\"event\":\"repeat\"}");
    core_.enqueue(c);
}

// ---------------------------------------------------------------------------
// Sorting: the motors carry the pieces to where the game has them. This needs to know
// which piece stands where, so it starts from a board that matched.
// ---------------------------------------------------------------------------
const char* GameController::changeSides() {
#if OPENPHANTOM_SAFE_MODE
    return "safe_mode";
#endif
    const MotionState m = core_.state();
    if (!m.homed) return "not_homed";
    if (m.busy || m.queued || sort_ == Sort::Runs) return "busy";
    Lock l(lock_);
    if (show_.on) return "show_runs";
    if (sort_ == Sort::Stopped) { sortTries_ = 0; sort_ = Sort::Runs; return nullptr; }      // go on
    if (seen_ != board_.occupancy()) return "board_differs";
    pieces::Position p;
    for (int s = 0; s < 64; s++) p.at[chess::rankOf(s) + 1][chess::fileOf(s) + 1] = board_.at(s);
    settings_.set(Set::Turned, !settings_.get(Set::Turned));
    settings_.set(Set::EngineSide, !settings_.get(Set::EngineSide));
    sortNow_ = sortBefore_ = p.turned();
    lane_.turn();
    sortTries_ = 0; sortLooked_ = true; sortOnlyIf_ = false; mayRepeat_ = repeat_ = false; paused_ = false;
    detector_.reset(); gen_++;
    sort_ = Sort::Runs;
    return nullptr;
}

void GameController::sortFrom(const pieces::Position& now) {
    if (OPENPHANTOM_SAFE_MODE) return;
    Lock l(lock_);
    sortNow_ = sortBefore_ = now; sortTries_ = 0; sortLooked_ = false; sortOnlyIf_ = false;
    sort_ = Sort::Runs;
}

// After centring all pieces are seen: now it is clear which pawns stand in the middle
void GameController::sortSign() {
    signLeft_ = false;
    vTaskDelay(pdMS_TO_TICKS(150));
    pieces::Position now;
    if (startSign(core_.board().cell) != StartSign::None && signPawns(core_.board().cell, now)) sortFrom(now);
}

// Game task, motors at rest and homed
void GameController::sortStep() {
    vTaskDelay(pdMS_TO_TICKS(150));                    // the sensors are read every 50 ms
    const Matrix m = core_.board();
    auto fits = [&](const pieces::Position& p) {
        for (int r = 1; r <= 8; r++) for (int f = 1; f <= 8; f++) if (m.cell[r][f] != (p.at[r][f] != 0)) return false;
        return true;
    };
    Command c{};
    {
        Lock l(lock_);
        if (!fits(sortNow_)) {
            // A hand has been quicker: everything stands where it should
            pieces::Position there;
            for (int s = 0; s < 64; s++) there.at[chess::rankOf(s) + 1][chess::fileOf(s) + 1] = board_.at(s);
            if (!fits(sortBefore_) && fits(there)) {
                sort_ = Sort::No; sortWaits_ = false; detector_.reset(); lane_.reset(m.cell);
                core_.publish("{\"type\":\"game\",\"event\":\"sorted\"}");
                return;
            }
            // One of them may stand too far off the middle to be seen: pull there, once
            if (!sortLooked_) {
                sortLooked_ = true;
                Command look{}; look.type = CmdType::Centre; look.id = nextId_++; look.unseen = true; look.squares = sortNow_.squares();
                core_.enqueue(look);
                return;
            }
            if (sortOnlyIf_) { sort_ = Sort::No; detector_.reset(); return; }          // set up by a hand already, or changed
            if (!fits(sortBefore_)) {                  // a person has to look; goes on when the board is right
                if (!sortWaits_) { sortWaits_ = true; core_.publish("{\"type\":\"game\",\"event\":\"sort_waits\"}"); }
                return;
            }
            sortNow_ = sortBefore_;                    // the last piece has not moved
            if (++sortTries_ > 2) { sort_ = Sort::Stopped; core_.publish("{\"type\":\"game\",\"event\":\"sort_stopped\"}"); return; }
        } else if (memcmp(&sortNow_, &sortBefore_, sizeof sortNow_)) sortTries_ = 0;
        sortWaits_ = false; sortOnlyIf_ = false;
        pieces::Position goal;
        for (int s = 0; s < 64; s++) goal.at[chess::rankOf(s) + 1][chess::fileOf(s) + 1] = board_.at(s);
        int ff, fr, tf, tr;
        if (!pieces::nextCarry(sortNow_, goal, m.cell, ff, fr, tf, tr)) {
            sort_ = Sort::No; detector_.reset(); lane_.settle(sortNow_, m.cell);
            core_.publish("{\"type\":\"game\",\"event\":\"sorted\"}");
            return;
        }
        sortBefore_ = sortNow_;
        sortNow_.at[tr][tf] = sortNow_.at[fr][ff]; sortNow_.at[fr][ff] = 0;
        c.type = CmdType::MoveSquare; c.id = nextId_++;
        c.fromFile = ff; c.fromRank = fr; c.toFile = tf; c.toRank = tr;
    }
    core_.enqueue(c);
}

void GameController::pause() {
    paused_ = true;
    if (sort_ == Sort::Runs) sort_ = Sort::Stopped;
    Lock l(lock_);
    if (show_.on && !show_.paused) { show_.paused = true; showEvent("paused"); }
    review_.running = false;
    gen_++;                                            // ends a search
}

// ---------------------------------------------------------------------------
// The engine (game task only)
// ---------------------------------------------------------------------------
bool GameController::engineTurn() const {
    return engineReady_ && !engineError_ && simonOn() && !show_.on &&
           result_ == chess::Result::Ongoing &&
           board_.whiteToMove() == (settings_.get(Set::EngineSide) == 0);
}

// Set up everything afresh. With the whole game replayed the engine also sees repetitions,
// which a FEN cannot express.
int GameController::tellGame(const char* fen, int n) {
    ponder_.on = false;
    for (int i = 0; i < engineSettings_; i++) simon_set(def_[i]->name, val_[i]);
    int r = op_engine_set_position_fen(fen);
    for (int i = 0; i < n && r >= 0; i++) {
        const Move m = pgn::unpack(hist[i]);
        op_move_t h; chess::squareName(m.from, h.from); chess::squareName(m.to, h.to); h.promo = m.promo;
        r = simon_make_move(&h);
    }
    return r;
}

uint32_t GameController::gameSum(const char* fen, int n) const {
    uint32_t h = 2166136261u;
    auto add = [&h](uint32_t v) { h = (h ^ v) * 16777619u; };
    for (; *fen; fen++) add((uint8_t)*fen);
    for (int i = 0; i < n; i++) add(hist[i]);
    for (int i = 0; i < engineSettings_; i++) add((uint32_t)val_[i].load());
    return h;
}

// If the person then plays what Simon expects, think() goes on with this search. Not together with the
// coach, whose question to Simon about the person's move would wipe it out.
bool GameController::ponder() {
    char fen[sizeof game_.fen]; int n; uint32_t gen;
    {
        Lock l(lock_);
        if (!engineReady_ || engineError_ || !simonOn() || show_.on || paused_ || result_ != chess::Result::Ongoing
            || !game_.count || engineTurn() || review_.running || settings_.get(Set::Coach) || !own("ponder")) return false;
        gen = gen_;
        if (ponder_.gen == gen && (!ponder_.on || millis() - ponder_.since > PONDER_MS)) return false;
        n = game_.count;
        if (ponder_.gen != gen) { strlcpy(fen, game_.fen, sizeof fen); memcpy(hist, game_.moves, sizeof hist[0] * n); }
    }
    if (ponder_.gen != gen) {                          // another position
        simon_limits_t lim = {};
        lim.base.max_millis = (uint32_t)settings_.get(Set::EngineMillis); lim.base.skill = SIMON_SKILL_FROM_SETTINGS;
        op_move_t guess = {};
        const bool on = tellGame(fen, n) >= 0 && simon_ponder(&lim, &guess) == 1;      // not after a hint: then he has no guess
        Lock l(lock_);
        snprintf(ponder_.guess, sizeof ponder_.guess, "%.2s%.2s%c", guess.from, guess.to, guess.promo);
        ponder_.on = on; ponder_.gen = gen; ponder_.since = millis(); ponder_.n = n; ponder_.sum = gameSum(fen, n);
        if (!on) return false;
    }
    op_move_t none;
    for (int i = 0; i < 4 && gen_ == gen; i++) { op_engine_step(10000, &none); vTaskDelay(1); }
    return true;
}

const char* GameController::review(uint32_t id) {
    RecordPtr kept;
    if (id) {
        kept = archive_.before(id + 1);
        if (!kept || kept->id != id) return "not_found";
    }
    Lock l(lock_);
    if (show_.on) return "show_runs";
    if (!id && result_ == chess::Result::Ongoing) return "not_over";
    if (!engineReady_) return "no_engine";
    if (!review_.game || review_.id != id) {
        review_ = Review();
        review_.game = id ? std::move(kept) : copyRecord(game_);       // no snapshot: that tells Simon the result once more
        const int n = review_.game ? review_.game->count : 0;
        if (review_.game && !n) { review_ = Review(); return "no_moves"; }
        if (n) review_.moves.reset(new (std::nothrow) Judged[n]);
        if (!review_.moves) { review_ = Review(); return "busy"; }
        review_.id = id;
    }
    review_.running = review_.done < review_.game->count;
    return nullptr;
}

bool GameController::mayThink(const MotionState& m) const {
    // After a restart every piece must be seen: the power may have gone while one was carried
    return engineTurn() && !paused_ && (OPENPHANTOM_SAFE_MODE || (m.homed && boardFits() && (!resumed_ || seen_ == onBoard())));
}

int GameController::judge(const char* fen, int n, uint32_t gen, simon_judge_t& j) {
    simon_limits_t lim = {};
    lim.base.max_millis = JUDGE_MS; lim.max_nodes = JUDGE_NODES;
    op_engine_new_game();                              // forgets what it knew from other searches
    int r = tellGame(fen, n);
    if (r >= 0) r = simon_judge_start(&j, &lim);
    if (r >= 0) for (int i = 1; (r = simon_judge_step(&j, 10000)) == 0; i++) {
        if (i % 5 == 0) watchBoard();
        if (gen_ != gen) { simon_judge_cancel(&j); return 0; }
        vTaskDelay(1);
    }
    return r;
}

// The person has just moved, and it is Simon's turn. True as long as he waits. Not with a chess clock.
bool GameController::warned() {
    char fen[sizeof game_.fen]; int n; uint32_t gen;
    {
        Lock l(lock_);
        if (!settings_.get(Set::Coach) || timing_ || !game_.count || !strcmp(lastBy_, "engine")) return false;
        if (warning_.ply == game_.count) {
            if (warning_.on && millis() - warning_.since > COACH_MS) warning_.on = false;
            return warning_.on;
        }
        n = game_.count; gen = gen_;
        strlcpy(fen, game_.fen, sizeof fen); memcpy(hist, game_.moves, sizeof hist[0] * n);
    }
    simon_judge_t j;
    const int r = judge(fen, n, gen, j);
    Lock l(lock_);
    if (gen_ != gen) return true;                      // look again
    warning_ = Warning(); warning_.ply = n;
    if (r != 1 || j.verdict != SIMON_MOVE_BLUNDER) return false;
    Move m; m.promo = j.better.promo;
    m.from = (uint8_t)chess::parseSquare(j.better.from); m.to = (uint8_t)chess::parseSquare(j.better.to);
    warning_.on = true; warning_.better = pgn::pack(m, false); warning_.since = millis();
    sound_.play(Sound::Blunder);
    core_.publish("{\"type\":\"game\",\"event\":\"blunder\"}");
    return true;
}

const char* GameController::playOn() {
    Lock l(lock_);
    warning_.on = false;
    return nullptr;
}

// One move at a time, so that the board notices in between when somebody sets up the pieces. False = nothing to do.
bool GameController::reviewStep(const MotionState& state) {
    char fen[sizeof game_.fen]; int n; uint32_t gen, id;
    {
        Lock l(lock_);
        if (!review_.running || show_.on || mayThink(state)) return false;       // the running game and the replay come first
        n = review_.done; gen = gen_; id = review_.id;
        strlcpy(fen, review_.game->fen, sizeof fen); memcpy(hist, review_.game->moves, sizeof hist[0] * (n + 1));
    }
    simon_judge_t j;
    const int r = judge(fen, n + 1, gen, j);
    if (!r) return true;
    Lock l(lock_);
    if (gen_ != gen || !review_.running || review_.id != id || review_.done != n) return true;
    Judged& out = review_.moves[n];
    if (r == 1) {
        Move m; m.promo = j.better.promo;
        m.from = (uint8_t)chess::parseSquare(j.better.from); m.to = (uint8_t)chess::parseSquare(j.better.to);
        out.better = pgn::pack(m, false);
        out.verdict = "bgimx"[j.verdict];
        const bool white = (strstr(fen, " w ") != nullptr) == (n % 2 == 0);
        out.score = (int16_t)constrain(white ? j.played_cp : -j.played_cp, -9999, 9999);
    }
    review_.running = ++review_.done < review_.game->count;
    if (review_.done % 5 == 0 || !review_.running) {
        char buf[72]; snprintf(buf, sizeof buf, "{\"type\":\"engine\",\"event\":\"review\",\"done\":%d}", review_.done);
        core_.publish(buf);
    }
    return true;
}

void GameController::reviewJson(JsonObject o) {
    Lock l(lock_);
    o["game"] = review_.id; o["running"] = review_.running; o["done"] = review_.done; o["moves"] = review_.game ? review_.game->count : 0;
    String verdicts, better, scores; char t[8];
    verdicts.reserve(review_.done + 1); better.reserve(review_.done * 5 + 1); scores.reserve(review_.done * 5 + 1);
    for (int i = 0; i < review_.done; i++) {
        const Judged& j = review_.moves[i];
        verdicts += j.verdict;
        if (i) { better += ' '; scores += ' '; }
        if (strchr("imx", j.verdict)) { chess::moveText(pgn::unpack(j.better), t); better += t; } else better += '-';
        scores += (int)j.score;
    }
    o["verdicts"] = verdicts; o["better"] = better; o["scores"] = scores;
}

void GameController::think(bool hint) {
    char fen[sizeof game_.fen]; int n; uint32_t gen;
    {
        Lock l(lock_);
        if (hint ? !hint_.wanted : !engineTurn()) return;       // changed since the caller looked
        strlcpy(fen, game_.fen, sizeof fen); n = game_.count; memcpy(hist, game_.moves, sizeof hist[0] * n);
        gen = gen_;
    }
    thinking_ = true;
    { char buf[64]; snprintf(buf, sizeof buf, "{\"type\":\"engine\",\"event\":\"thinking\",\"at_ms\":%u}", (unsigned)millis()); core_.publish(buf); }
    // He has thought about this game on the person's time: then he only needs to hear the last move
    int r = -1;
    if (!hint && ponder_.on && n == ponder_.n + 1 && ponder_.sum == gameSum(fen, n - 1)) {
        const Move m = pgn::unpack(hist[n - 1]);
        op_move_t h; chess::squareName(m.from, h.from); chess::squareName(m.to, h.to); h.promo = m.promo;
        r = simon_make_move(&h);
    }
    ponder_.on = false;
    if (r < 0) r = tellGame(fen, n);
    op_move_t out = {};
    if (r >= 0) {
        simon_limits_t lim = {};
        lim.base.max_millis = (uint32_t)settings_.get(Set::EngineMillis);
        lim.base.skill = SIMON_SKILL_FROM_SETTINGS;
        if (hint) { lim.base.max_millis = HINT_MS; lim.base.skill = 20; }
        else { Lock l(lock_); if (timing_) simon_clock_limits(&clock_, micros(), &lim); }    // engine_ms stays the most
        r = simon_begin(&lim);
        // Anything more urgent interrupts a slice; the pause lets idle work run.
        if (r == 1) for (int n = 1; (r = op_engine_step(10000, &out)) == 0; n++) {
            if (hint && n % 5 == 0) watchBoard();       // the person may move without waiting for the answer
            if (gen_ != gen) { simon_abort(&out); break; }
            vTaskDelay(1);
        }
    }
    thinking_ = false;
    simon_info_t info = {};
    const bool told = r == 1 && simon_info(&info) >= 0;
    const char* opening = r == 1 ? simon_opening() : nullptr;
    simon_why_t why[3];
    const int reasons = hint && r == 1 ? max(0, simon_why(&out, why, 3)) : 0;

    Lock l(lock_);
    if (told && !hint) { searched_.nodes = info.nodes; searched_.micros = info.micros; searched_.depth = info.depth; searched_.score = info.score_cp; searched_.book = info.from_book; }
    if (gen_ != gen) return;                           // the game moved on meanwhile
    if (hint) hint_.wanted = false;
    if (opening) opening_ = opening;                   // the text lies in the book, in flash
    Move m; m.promo = out.promo;
    const int from = chess::parseSquare(out.from), to = chess::parseSquare(out.to);
    if (r == 1 && from >= 0 && to >= 0) {
        m.from = (uint8_t)from; m.to = (uint8_t)to;
        if (hint && board_.legal(m)) {
            hint_.there = true; hint_.move = m; hint_.reasons = reasons;
            pgn::san(board_, m, hint_.san);
            for (int i = 0; i < reasons; i++) simon_why_text(&why[i], hint_.why[i], sizeof hint_.why[i]);
            hint_.score = told && !info.from_book ? info.score_cp : 0; hint_.mate = told ? info.mate_in : 0;
            core_.publish("{\"type\":\"engine\",\"event\":\"hint\"}");
            return;
        }
        if (board_.legal(m) && told) {
            // Lost for the third time in a row: he gives up, if he may
            const bool lost = !info.from_book && (info.score_cp <= -900 || info.mate_in < 0);
            hopeless_ = lost ? hopeless_ + 1 : 0;
            if (hopeless_ >= 3 && own("resign")) { end(chess::Result::Resigned, board_.whiteToMove() ? 'b' : 'w', "resigned"); return; }
        }
        // Somebody may have touched the pieces while he was thinking. Then he waits, and thinks again once they are right.
        if (!OPENPHANTOM_SAFE_MODE && !boardFits(squares(core_.board()))) return;
        if (board_.legal(m)) { commit(m, "engine", true); drawOk_ = told && info.accept_draw; return; }
    }
    if (hint) { core_.publish("{\"type\":\"engine\",\"event\":\"error\",\"error\":\"no_hint\"}"); return; }
    // Never drive the motors on a doubtful answer.
    engineError_ = r == 1 ? "illegal_move" : "search_failed";
    char buf[96]; snprintf(buf, sizeof buf, "{\"type\":\"engine\",\"event\":\"error\",\"error\":\"%s\",\"code\":%d}", engineError_, r);
    core_.publish(buf);
}

// Game task: with the setting "adapt" Simon chooses its level for the next game by the result
void GameController::tellSimon() {
    const int person = gameOver_.exchange(2);
    if (person == 2 || !engineReady_ || levelSetting_ < 0) return;
    for (int i = 0; i < engineSettings_; i++) simon_set(def_[i]->name, val_[i]);
    const int next = simon_game_over(person);
    if (next < def_[levelSetting_]->min || next > def_[levelSetting_]->max || next == val_[levelSetting_]) return;
    val_[levelSetting_] = next;
    settings_.saveExtra(extraKey(def_[levelSetting_]->name).c_str(), next);
}

void GameController::wake() {
    Lock l(lock_);
    if (engineReady_) engineError_ = nullptr;
    paused_ = false;
    gen_++;
}

int32_t GameController::own(const char* name) const {
    for (int i = 0; i < engineSettings_; i++) if (!strcmp(def_[i]->name, name)) return val_[i];
    return 0;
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
Command GameController::centring() {
    Command c{}; c.type = CmdType::Centre;
    Lock l(lock_);
    c.squares = sort_ == Sort::No ? onBoard() : sortNow_.squares();
    for (int i = 0; sort_ == Sort::No && i < 2 && i < game_.count; i++) {      // the last move of each side
        const Move m = pgn::unpack(game_.moves[game_.count - 1 - i]);
        c.trips[i] = { (int8_t)m.from, (int8_t)m.to };
    }
    return c;
}

void GameController::gameJson(JsonObject o) {
    Lock l(lock_);
    char fen[90]; board_.fen(fen, sizeof fen);
    o["fen"] = fen;
    o["turn"] = board_.whiteToMove() ? "white" : "black";
    o["check"] = board_.inCheck();
    o["result"] = chess::resultName(result_);
    o["moves"] = game_.count; o["ply"] = ply();
    if (winner_) o["winner"] = winner_ == 'w' ? "white" : "black";
    if (timing_) {
        JsonObject c = o["clock"].to<JsonObject>();
        c["name"] = timing_->name; c["title"] = timing_->title;
        c["white_ms"] = simon_clock_left(&clock_, 0, micros()); c["black_ms"] = simon_clock_left(&clock_, 1, micros());
        c["running"] = clock_.running != 0;
    }
    if (!show_.on && game_.names[0][0]) o["white"] = String(game_.names[0]);
    if (!show_.on && game_.names[1][0]) o["black"] = String(game_.names[1]);
    if (last_[0]) { o["last_move"] = String(last_); o["last_by"] = String(lastBy_); }
    if (opening_) o["opening"] = opening_;
    if (warning_.on && engineTurn() && settings_.get(Set::Coach)) {
        char text[6]; chess::moveText(pgn::unpack(warning_.better), text);
        o["blunder"]["better"] = String(text); o["blunder"]["waits_ms"] = max(0, (int)(COACH_MS - (millis() - warning_.since)));
    }
    if (hint_.wanted) o["hint"]["thinking"] = true;
    if (review_.moves) { o["review"]["running"] = review_.running; o["review"]["done"] = review_.done; o["review"]["game"] = review_.id; }
    if (hint_.there) {
        JsonObject h = o["hint"].to<JsonObject>();
        char text[6]; chess::moveText(hint_.move, text);
        h["move"] = String(text); h["san"] = String(hint_.san);
        if (hint_.mate) h["mate_in"] = hint_.mate; else h["score_cp"] = hint_.score;
        for (int i = 0; i < hint_.reasons; i++) h["why"].add(String(hint_.why[i]));
    }
    // Now, not once: a piece in the hand or on a wrong square counts
    const uint64_t want = onBoard();
    const MotionState now = core_.state();
    o["board_matches"] = seen_ == want && (result_ != chess::Result::Ongoing || show_.on || detector_.synced());
    if (seen_ != want && !now.busy && !now.queued && sort_ == Sort::No && !testing()) {
        JsonObject d = o["differs"].to<JsonObject>();
        for (const bool extra : { false, true }) {
            JsonArray list = d[extra ? "extra" : "missing"].to<JsonArray>();
            const uint64_t which = extra ? seen_ & ~want : want & ~seen_;
            for (int s = 0; s < 64; s++) if (which >> s & 1) { char name[3]; chess::squareName(s, name); list.add(String(name)); }
        }
    }
    o["turned"] = settings_.get(Set::Turned) != 0;     // White sits at the far end
    if (sort_ != Sort::No) o["sorting"] = sort_ == Sort::Stopped ? "stopped" : sortWaits_ ? "waiting" : "running";
    if (sort_ == Sort::Runs && sortWaits_) {
        for (int r = 1; r <= 8; r++) for (int f = 1; f <= 8; f++) {      // the piece that is under way
            char name[3]; chess::squareName((r - 1) * 8 + f - 1, name);
            if (sortBefore_.at[r][f] && !sortNow_.at[r][f]) o["from"] = String(name);
            if (!sortBefore_.at[r][f] && sortNow_.at[r][f]) o["to"] = String(name);
        }
    }
    if (paused_) o["paused"] = true;
    if (online() && !show_.on) o["online"] = true;
    if (practice() && !show_.on) o["practice"] = true;
    if (resumed_) o["resumed"] = true;                 // goes on after a restart, and nobody has moved since
    if (testing()) o["sensor_test"] = true;
    if (show_.on) {
        JsonObject w = o["show"].to<JsonObject>();
        w["title"] = String(showTitle()); w["paused"] = show_.paused; w["half_moves"] = showLength(); w["seconds"] = show_.seconds;
    }
    JsonObject lane = o["lane"].to<JsonObject>();      // the taken pieces it knows: {"+3": "N"} stands beside h3, "a-" below a1, "-5" beside a5
    for (int r = 0; r < 10; r++) for (int f = 0; f < 10; f++) if (const char p = r % 9 && f % 9 ? 0 : lane_.at(f, r)) {
        char where[4] = { (char)(f == 0 ? '-' : f == 9 ? '+' : 'a' + f - 1), (char)(r == 0 ? '-' : r == 9 ? '+' : '0' + r), 0, 0 };
        const char piece[2] = { p, 0 };
        lane[String(where)] = String(piece);
    }
    o["engine_thinking"] = thinking_.load();
}
String GameController::moveList(const pgn::Record& g) {
    String s; s.reserve(g.count * 5 + 8);
    char t[6];
    for (int i = 0; i < g.count; i++) { chess::moveText(pgn::unpack(g.moves[i]), t); if (i) s += ' '; s += t; }
    return s;
}

// For a page that shows the game: every move so far, and what is allowed now. As text, because a
// list of 400 would take 12 KB while it is sent.
void GameController::movesJson(JsonObject o) {
    const RecordPtr g = snapshot(true);
    chess::Board b; bool over;
    { Lock l(lock_); b = board_; over = result_ != chess::Result::Ongoing; o["ply"] = ply(); }
    if (!g) { o["error"] = "no_memory"; return; }
    o["fen"] = g->fen;
    o["moves"] = moveList(*g);
    String s; char t[6];
    static constexpr int MOST = 218;
    std::unique_ptr<Move[]> all(new (std::nothrow) Move[MOST]);
    const int n = over || !all ? 0 : min(MOST, b.moves(all.get(), MOST));     // positions set up by hand can have more
    for (int i = 0; i < n; i++) { chess::moveText(all[i], t); if (i) s += ' '; s += t; }
    o["legal"] = s;
}
void GameController::engineJson(JsonObject o) {
    o["name"] = op_engine_name();                      // static string, safe from any task
    o["ready"] = engineReady_;
    o["arena_bytes"] = arenaBytes_;
    JsonArray clocks = o["clocks"].to<JsonArray>();    // for POST /game/new
    for (int i = 0; i < simon_time_preset_count(); i++) {
        if (!simon_time_preset(i)->control.period[0].time_ms) continue;       // "none"
        JsonObject c = clocks.add<JsonObject>();
        c["name"] = simon_time_preset(i)->name; c["title"] = simon_time_preset(i)->title;
    }
    o["thinking"] = thinking_.load();
    {
        Lock l(lock_);
        if (ponder_.on && !thinking_) o["expects"] = String(ponder_.guess);
        if (searched_.nodes || searched_.book) {
            JsonObject p = o["last_search"].to<JsonObject>();
            p["positions"] = searched_.nodes; p["millis"] = searched_.micros / 1000; p["depth"] = searched_.depth; p["score_cp"] = searched_.score; p["from_book"] = searched_.book;
        }
    }
    { Lock l(lock_); if (engineError_) o["error"] = engineError_; }
    JsonArray a = o["settings"].to<JsonArray>();
    for (int i = 0; i < engineSettings_; i++) {
        JsonObject s = a.add<JsonObject>();
        s["name"] = def_[i]->name; s["title"] = def_[i]->title;
        s["min"] = def_[i]->min; s["max"] = def_[i]->max; s["default"] = standard(def_[i]); s["value"] = val_[i].load();
        if (def_[i]->kind == SIMON_CHOICE && def_[i]->choices)
            for (int k = 0; k <= def_[i]->max - def_[i]->min; k++) s["choices"].add(def_[i]->choices[k]);
    }
}
