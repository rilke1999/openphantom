// SPDX-License-Identifier: MIT
#include "MotionCore.h"
#include "ChessBoard.h"
#include <ArduinoJson.h>

static constexpr uint32_t SCAN_EVERY_MS = 100;    // sensor polling while idle
static constexpr float    MAX_TRAVEL_SQ = 11.0f;  // a seek longer than this missed the stop

namespace {
struct Lock {
    explicit Lock(SemaphoreHandle_t h) : h_(h) { xSemaphoreTake(h_, portMAX_DELAY); }
    ~Lock() { xSemaphoreGive(h_); }
    SemaphoreHandle_t h_;
};
}

MotionCore::MotionCore(Settings& s) : settings_(s) {
    lock_  = xSemaphoreCreateMutex();
    queue_ = xQueueCreate(16, sizeof(Command));
}

bool MotionCore::begin() {
    // Magnet first: active-low pins, so HIGH = off.
    for (uint8_t p : MAGNET_PINS) { digitalWrite(p, HIGH); pinMode(p, OUTPUT); }
    const bool ok = tmc_.begin();
    sensors_.begin();
    microsteps_ = tmc_.activeMicrosteps();
    refreshBoard();
    lastActivityMs_ = millis();
    return ok;
}

// ---------------------------------------------------------------------------
// Task
// ---------------------------------------------------------------------------
void MotionCore::startTask() {
    // Core 1, away from the WiFi stack, so step timing stays even.
    xTaskCreatePinnedToCore(&MotionCore::taskTrampoline, "motion", 8192, this, 3, nullptr, 1);
}
void MotionCore::taskTrampoline(void* self) { static_cast<MotionCore*>(self)->taskLoop(); }

void MotionCore::taskLoop() {
    Command c;
    for (;;) {
        if (xQueueReceive(queue_, &c, pdMS_TO_TICKS(50)) == pdTRUE) execute(c);
        else idle();
    }
}

bool MotionCore::enqueue(const Command& c) {
    if (c.type != CmdType::Stop) return xQueueSend(queue_, &c, 0) == pdTRUE;
    abort_ = true;                     // seen by the running move within one step
    xQueueReset(queue_);
    return xQueueSendToFront(queue_, &c, 0) == pdTRUE;
}

void MotionCore::execute(const Command& c) {
    { Lock l(lock_); state_.busy = true; state_.lastCmdId = c.id; state_.error = nullptr; }
    lastActivityMs_ = millis();
    error_ = nullptr;
    bool ok = true;

#if OPENPHANTOM_SAFE_MODE
    // Read-only bring-up (docs/BRINGUP-AND-TESTING.md, M1): nothing that would
    // energize motors or magnet is executed.
    if (c.type != CmdType::SetSpeed && c.type != CmdType::Stop) ok = fail("safe_mode");
    else
#endif
    if (abort_ && c.type != CmdType::Stop) ok = fail("stopped");
    else switch (c.type) {
        case CmdType::Home:       ok = home(); break;
        case CmdType::MoveSquare: ok = carry(c.fromFile, c.fromRank, c.toFile, c.toRank, c.speed); break;
        case CmdType::Play:       ok = playMove(c); break;
        case CmdType::GotoXY:     setTier(c.speed); setPhase("moving"); ok = gotoBoard({c.x, c.y}); break;
        case CmdType::Magnet:     setMagnet(c.magnetOn); break;
        case CmdType::SetSpeed:   speed_ = c.speed; break;
        case CmdType::AutoSetup:  ok = autoSetup(c.target); break;
        case CmdType::Calibrate:  ok = calibrate(); break;
        case CmdType::Stop:       setMagnet(false); abort_ = false; break;
    }
    if (!ok) setMagnet(false);
    holding_ = false;
    refreshBoard();
    {
        Lock l(lock_);
        state_.busy = false; state_.phase = "idle"; state_.error = error_;
        state_.pos = kinematics::toBoard({stepA_.currentPosition(), stepB_.currentPosition()}, stepsPerSquare());
    }
    JsonDocument d;
    d["type"] = "motion"; d["phase"] = "finished"; d["id"] = c.id; d["ok"] = ok;
    if (error_) d["error"] = error_;
    char buf[160]; serializeJson(d, buf); publish(buf);
}

void MotionCore::idle() {
    if (millis() - lastScanMs_ >= SCAN_EVERY_MS) refreshBoard();
    if (!holding_ && millis() - lastActivityMs_ > SAFETY_IDLE_MS) {
        setMagnet(false);
        tmc_.setHold(settings_.get(Set::HoldCurrent));
        holding_ = true;
    }
}

// ---------------------------------------------------------------------------
// Steppers
// ---------------------------------------------------------------------------
void MotionCore::setTier(SpeedClass s) {
    // The tiers use different microstepping. The step counters must be converted
    // or the carriage would end up somewhere else entirely.
    static const Set CURRENT[] = { Set::CurrentSlow, Set::CurrentMid, Set::CurrentFast };
    const int before = microsteps_;
    tmc_.applyTier(s, (uint16_t)settings_.get(CURRENT[s]));
    microsteps_ = tmc_.activeMicrosteps();
    const float unit = microsteps_ / 32.0f;
    const Set inv[] = { Set::InvertA, Set::InvertB };
    AccelStepper* m[] = { &stepA_, &stepB_ };
    for (int i = 0; i < 2; i++) {
        m[i]->setCurrentPosition(lroundf((float)m[i]->currentPosition() * microsteps_ / before));
        m[i]->setPinsInverted(settings_.get(inv[i]) != 0);
        m[i]->setMaxSpeed(settings_.get(Set::MaxSpeed) * unit);
        m[i]->setAcceleration(settings_.get(Set::Accel) * unit);
    }
}

// Stand still at once; the current position becomes the target.
void MotionCore::halt() {
    stepA_.setCurrentPosition(stepA_.currentPosition());
    stepB_.setCurrentPosition(stepB_.currentPosition());
}

bool MotionCore::run() {
    const uint32_t t0 = millis();
    while (stepA_.distanceToGo() || stepB_.distanceToGo()) {
        stepA_.run(); stepB_.run();
        const bool late = millis() - t0 > 30000;
        if (abort_ || late) {
            halt();                                  // may lose steps
            Lock l(lock_); state_.homed = false;
            return fail(late ? "timeout" : "stopped");
        }
    }
    lastActivityMs_ = millis();
    return true;
}

bool MotionCore::gotoBoard(const BoardPos& p) {
    if (!state_.homed) return fail("not_homed");
    if (p.x < 0 || p.y < 0 || p.x > BOARD_N - 1 || p.y > BOARD_N - 1) return fail("out_of_range");
    const kinematics::MotorSteps t = kinematics::toMotors(p, stepsPerSquare());
    stepA_.moveTo(t.a); stepB_.moveTo(t.b);
    return run();
}

// ---------------------------------------------------------------------------
// Homing and calibration (docs/OpenPhantom-Spec.md §4.2)
// ---------------------------------------------------------------------------
MotionCore::Seek MotionCore::seekToStall(int dirA, int dirB) {
    Seek r = { false, 0, 1023 };
    setTier(SPEED_SLOW);                             // StallGuard needs StealthChop
    tmc_.enableStallGuard((uint8_t)settings_.get(Set::SgThrs), HOMING_TCOOLTHRS);
    const float speed = settings_.get(Set::HomeSpeed) * microsteps_ / 32.0f;
    stepA_.setMaxSpeed(speed); stepB_.setMaxSpeed(speed);
    const long startA = stepA_.currentPosition();
    const long travel = lroundf(MAX_TRAVEL_SQ * stepsPerSquare());
    stepA_.move(dirA * travel); stepB_.move(dirB * travel);

    const int limit = 2 * settings_.get(Set::SgThrs);   // datasheet: stall if <=
    const uint32_t t0 = millis(); uint32_t last = t0;
    int low = 0, silent = 0; bool useA = true;
    while (stepA_.distanceToGo() || stepB_.distanceToGo()) {
        stepA_.run(); stepB_.run();
        if (abort_) { fail("stopped"); break; }
        // A reading takes about 4 ms, during which no steps are made; so read
        // rarely, and only once the speed is steady.
        if (millis() - t0 < 300 || millis() - last < 30) continue;
        const int load = useA ? tmc_.stallResultA() : tmc_.stallResultB();
        useA = !useA; last = millis();
        if (load < 0) { if (++silent >= 5) { fail("driver_silent"); break; } continue; }
        silent = 0;
        if (load > limit) { low = 0; if (load < r.freeLoad) r.freeLoad = load; }
        else if (++low >= 2) { r.stalled = true; break; }
    }
    halt();
    r.steps = labs(stepA_.currentPosition() - startA) * 32 / microsteps_;
    if (!r.stalled) fail("no_end_stop");
    return r;
}

bool MotionCore::home() {
    setPhase("homing");
    { Lock l(lock_); state_.homed = false; }
    if (!tmc_.answered()) return fail("driver_silent");   // could not feel the stop
    publish("{\"type\":\"home\",\"result\":\"start\"}");

    // CoreXY: A = x + y, B = x - y. Left is (-,-), down is (-,+).
    if (!seekToStall(-1, -1).stalled || !seekToStall(-1, +1).stalled) return false;

    // Back off right and up by the same amount: that is motor A alone.
    setTier(SPEED_SLOW);
    stepA_.move(2L * settings_.get(Set::Backoff) * microsteps_ / 32);
    if (!run()) return false;
    stepA_.setCurrentPosition(0); stepB_.setCurrentPosition(0);

    { Lock l(lock_); state_.homed = true; }
    publish("{\"type\":\"home\",\"result\":\"ok\"}");
    return true;
}

// Measures what can be measured and reports it. Nothing is changed: how many
// squares lie between the stops is not known, so the steps per square cannot be
// computed from the travel alone.
bool MotionCore::calibrate() {
    setPhase("calibrating");
    if (!home()) return false;
    setPhase("calibrating");
    const Seek x = seekToStall(+1, +1);
    if (!x.stalled) { Lock l(lock_); state_.homed = false; return false; }
    const Seek y = seekToStall(+1, -1);
    if (!y.stalled) { Lock l(lock_); state_.homed = false; return false; }

    const int freeLoad = min(x.freeLoad, y.freeLoad);
    const float sq = settings_.get(Set::StepsPerSquare);
    JsonDocument d;
    d["type"] = "calibration";
    d["travel_x_steps"] = x.steps;        d["travel_y_steps"] = y.steps;
    d["travel_x_squares"] = x.steps / sq; d["travel_y_squares"] = y.steps / sq;
    d["free_load"] = freeLoad;
    d["suggested_sgthrs"] = constrain(freeLoad / 4, 1, 255);   // trips at half the free load
    char buf[256]; serializeJson(d, buf); publish(buf);
    return home();                        // the stops may have cost steps
}

// ---------------------------------------------------------------------------
// Pieces
// ---------------------------------------------------------------------------
bool MotionCore::carry(int ff, int fr, int tf, int tr, SpeedClass s) {
    if (!state_.homed) return fail("not_homed");
    setPhase("moving");
    const Matrix m = scanBoard();
    if (!m.cell[fr][ff]) return fail("no_piece");
    if (m.cell[tr][tf])  return fail("occupied");
    path::Point p[path::MAX_POINTS];
    const int n = path::plan(m.cell, ff, fr, tf, tr, p, path::MAX_POINTS);
    if (!n) return fail("no_path");

    setTier(s);
    if (!gotoBoard(kinematics::squareCenter(ff, fr))) return false;
    setMagnet(true);
    delay(120);                                      // let the piece settle on the field
    for (int i = 0; i < n; i++) if (!gotoBoard({p[i].x, p[i].y})) { setMagnet(false); return false; }
    setMagnet(false);
    delay(80);

    const Matrix after = scanBoard();
    if (after.cell[fr][ff] || !after.cell[tr][tf]) return fail("not_verified");
    return true;
}

bool MotionCore::clearToLane(int f, int r, SpeedClass s) {
    int lf, lr;
    const Matrix m = scanBoard();
    if (!m.cell[r][f]) return fail("no_piece");
    if (!path::nearestLane(m.cell, f, r, lf, lr)) return fail("lane_full");
    return carry(f, r, lf, lr, s);
}

// A complete chess move. Each part runs only if the one before it worked.
bool MotionCore::playMove(const Command& c) {
    if (!state_.homed) return fail("not_homed");
    if (c.capFile && !clearToLane(c.capFile, c.capRank, c.speed)) return false;
    if (!carry(c.fromFile, c.fromRank, c.toFile, c.toRank, c.speed)) return false;
    return !c.rookFromFile || carry(c.rookFromFile, c.fromRank, c.rookToFile, c.fromRank, c.speed);
}

// Fill the squares of a position. The sensors only tell occupied from empty, so
// this cannot sort pieces: it puts SOME piece on every square that needs one.
bool MotionCore::autoSetup(const char* target) {
    chess::Board want;
    if (strcmp(target, "startpos") && !want.setFen(target)) return fail("bad_fen");
    if (!state_.homed) return fail("not_homed");
    for (int moves = 0; moves < 64; moves++) {
        setPhase("snapping");
        const Matrix have = scanBoard();
        auto wanted = [&](int f, int r) { return f >= 1 && f <= 8 && r >= 1 && r <= 8 && want.at((r - 1) * 8 + f - 1); };
        // Closest pair of a surplus piece and a square that lacks one. A lane
        // piece is a source, but it is not in the way if nothing is missing.
        int best = 999, ff = 0, fr = 0, tf = 0, tr = 0, sf = -1, sr = -1;
        for (int r = 0; r < BOARD_N; r++) for (int f = 0; f < BOARD_N; f++) {
            if (!have.cell[r][f] || wanted(f, r)) continue;
            if (f >= 1 && f <= 8 && r >= 1 && r <= 8) { sf = f; sr = r; }
            for (int q = 1; q <= 8; q++) for (int g = 1; g <= 8; g++) {
                const int d = max(abs(g - f), abs(q - r));
                if (wanted(g, q) && !have.cell[q][g] && d < best) { best = d; ff = f; fr = r; tf = g; tr = q; }
            }
        }
        bool ok;
        if (best < 999) ok = carry(ff, fr, tf, tr, speed_);
        else if (sf >= 0) ok = clearToLane(sf, sr, speed_);
        else {
            for (int q = 1; q <= 8; q++) for (int g = 1; g <= 8; g++)
                if (wanted(g, q) && !have.cell[q][g]) return fail("pieces_missing");
            return true;
        }
        if (!ok) return false;
    }
    return fail("gave_up");
}

void MotionCore::setMagnet(bool on) {
#if OPENPHANTOM_SAFE_MODE
    on = false;
#endif
    for (uint8_t pin : MAGNET_PINS) digitalWrite(pin, on ? LOW : HIGH);   // active-low
}

// ---------------------------------------------------------------------------
// Sensors and state
// ---------------------------------------------------------------------------
Matrix MotionCore::scanBoard() {
    const Matrix raw = sensors_.scan();
    if (!settings_.get(Set::FlipRanks)) return raw;
    Matrix m;
    for (int r = 0; r < BOARD_N; r++) memcpy(m.cell[r], raw.cell[BOARD_N - 1 - r], sizeof m.cell[r]);
    return m;
}

void MotionCore::refreshBoard() {
    lastScanMs_ = millis();
    const Matrix m = scanBoard();
    { Lock l(lock_); if (m == board_) return; board_ = m; }
    JsonDocument d;
    d["type"] = "board"; d["pieces_detected"] = m.count();
    JsonArray rows = d["matrix"].to<JsonArray>();
    for (int r = 0; r < BOARD_N; r++) {
        JsonArray row = rows.add<JsonArray>();
        for (int f = 0; f < BOARD_N; f++) row.add(m.cell[r][f] ? 1 : 0);
    }
    String out; serializeJson(d, out); publish(out.c_str());
}

void MotionCore::setPhase(const char* p) { Lock l(lock_); state_.phase = p; }
Matrix MotionCore::board() { Lock l(lock_); return board_; }
MotionState MotionCore::state() {
    Lock l(lock_);
    MotionState s = state_; s.queued = (int)uxQueueMessagesWaiting(queue_);
    return s;
}
