// SPDX-License-Identifier: MIT
#include "MotionCore.h"
#include "ChessBoard.h"
#include <ArduinoJson.h>

static constexpr uint32_t SCAN_EVERY_MS = 100;    // sensor polling while idle
static constexpr float    MAX_TRAVEL_SQ = 9.5f;   // a seek longer than this missed the stop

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
    if (c.type != CmdType::SetSpeed && c.type != CmdType::Stop && c.type != CmdType::DriverInfo && c.type != CmdType::RawScan) ok = fail("safe_mode");
    else
#endif
    if (abort_ && c.type != CmdType::Stop) ok = fail("stopped");
    else switch (c.type) {
        case CmdType::Home:       ok = home(); break;
        case CmdType::MoveSquare: ok = carry(c.fromFile, c.fromRank, c.toFile, c.toRank, c.speed, c.blind); break;
        case CmdType::Play:       ok = playMove(c); break;
        case CmdType::GotoXY:     setTier(c.speed); setPhase("moving"); ok = gotoBoard({c.x, c.y}); break;
        case CmdType::Magnet:     setMagnet(c.magnet); break;
        case CmdType::SetSpeed:   speed_ = c.speed; break;
        case CmdType::AutoSetup:  ok = autoSetup(c.target); break;
        case CmdType::Calibrate:  ok = calibrate(); break;
        case CmdType::Stop:       setMagnet(0); abort_ = false; break;
        case CmdType::Jog:        ok = jog(c.x, c.y); break;
        case CmdType::DriverInfo: driverInfo(); break;
        case CmdType::RawScan:    sensors_.printRaw(); break;
    }
    if (!ok) setMagnet(0);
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
        setMagnet(0);
        tmc_.release();                 // the belts keep the carriage in place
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
    if (fabsf(magnets::mm(p.x)) > CARRIAGE_X_MM || fabsf(magnets::mm(p.y)) > CARRIAGE_Y_MM) return fail("out_of_range");
    const kinematics::MotorSteps t = kinematics::toMotors(p, stepsPerSquare());
    stepA_.moveTo(t.a); stepB_.moveTo(t.b);
    return run();
}

// ---------------------------------------------------------------------------
// Homing and calibration (docs/OpenPhantom-Spec.md §4.2)
// ---------------------------------------------------------------------------
bool MotionCore::shift(float dx, float dy) {
    const float sq = stepsPerSquare();
    stepA_.move(lroundf((dy - dx) * sq)); stepB_.move(lroundf((dx + dy) * sq));
    return run();
}

// Run towards a stop (dx, dy: one is 0, the other +1 or -1) until a motor stalls.
MotionCore::Seek MotionCore::seekToStall(int dx, int dy) {
    Seek r = { false, 0, 1023 };
    int atA = -1, atB = -1;
    setTier(SPEED_SLOW);                             // StallGuard needs StealthChop
    tmc_.enableStallGuard((uint8_t)settings_.get(Set::SgThrs), HOMING_TCOOLTHRS);
    const float speed = settings_.get(Set::HomeSpeed) * microsteps_ / 32.0f;
    stepA_.setMaxSpeed(speed); stepB_.setMaxSpeed(speed);
    const long startA = stepA_.currentPosition(), travel = lroundf(MAX_TRAVEL_SQ * stepsPerSquare());
    stepA_.move((dy - dx) * travel); stepB_.move((dx + dy) * travel);

    const int limit = 2 * settings_.get(Set::SgThrs);   // datasheet: stall if <=
    uint32_t seq = tmc_.load().seq;
    int lowA = 0, lowB = 0, silent = 0, steady = 0;
    tmc_.startWatch();
    while (stepA_.distanceToGo() || stepB_.distanceToGo()) {
        stepA_.run(); stepB_.run();
        if (abort_) { fail("stopped"); break; }
        const HardwareTMC::Load l = tmc_.load();
        if (l.seq == seq) continue;
        seq = l.seq;
        // The load reads low while the speed changes, so only full speed counts.
        if (!cruising(speed)) { steady = 0; continue; }
        if (++steady <= 3) continue;
        if (l.a < 0 || l.b < 0) { if (++silent >= 5) { fail("driver_silent"); break; } continue; }
        silent = 0;
        lowA = l.a <= limit ? lowA + 1 : 0; lowB = l.b <= limit ? lowB + 1 : 0;
        if (lowA >= 2 || lowB >= 2) { r.stalled = true; atA = l.a; atB = l.b; break; }
        if (!lowA && !lowB) r.freeLoad = min(r.freeLoad, min(l.a, l.b));
    }
    halt();
    tmc_.stopWatch();
    r.squares = labs(stepA_.currentPosition() - startA) / stepsPerSquare();
    char buf[160];
    snprintf(buf, sizeof buf, "{\"type\":\"seek\",\"dx\":%d,\"dy\":%d,\"stalled\":%s,\"mm\":%.1f,\"free_load\":%d,\"at_stop\":[%d,%d]}",
             dx, dy, r.stalled ? "true" : "false", r.squares * magnets::SQUARE_MM, r.freeLoad, atA, atB);
    publish(buf);
    if (!r.stalled) fail("no_end_stop");
    return r;
}

// Friction can look like a stop. The real one is still there the second time.
bool MotionCore::findStop(int dx, int dy) {
    const float back = 25.0f / magnets::SQUARE_MM, tolerance = 3.0f / magnets::SQUARE_MM;
    if (!seekToStall(dx, dy).stalled) return false;
    for (int tries = 0; tries < 4; tries++) {
        if (!shift(-dx * back, -dy * back)) return false;
        const Seek s = seekToStall(dx, dy);
        if (!s.stalled) return false;
        if (fabsf(s.squares - back) <= tolerance) return true;
    }
    return fail("no_end_stop");
}

bool MotionCore::home() {
    setPhase("homing");
    { Lock l(lock_); state_.homed = false; }
    if (!tmc_.answered()) return fail("driver_silent");   // could not feel the stop
    publish("{\"type\":\"home\",\"result\":\"start\"}");

    const float clear = 5.0f / magnets::SQUARE_MM;        // off the left stop, so it does not drag
    if (!findStop(-1, 0) || !shift(clear, 0) || !findStop(0, -1)) return false;
    setTier(SPEED_SLOW);
    const kinematics::MotorSteps at = kinematics::toMotors(
        { 4.5f + HOME_X_MM / magnets::SQUARE_MM + clear, 4.5f + HOME_Y_MM / magnets::SQUARE_MM }, stepsPerSquare());
    stepA_.setCurrentPosition(at.a); stepB_.setCurrentPosition(at.b);

    { Lock l(lock_); state_.homed = true; }
    publish("{\"type\":\"home\",\"result\":\"ok\"}");
    return true;
}

// Measures what can be measured and reports it. Nothing is changed. Expected
// travel: about 418 mm across, 397 mm up.
bool MotionCore::calibrate() {
    if (!home()) return false;
    setPhase("calibrating");
    const Seek x = seekToStall(+1, 0);
    const Seek y = x.stalled && shift(-0.1f, 0) ? seekToStall(0, +1) : Seek{ false, 0, 0 };
    if (!y.stalled) { Lock l(lock_); state_.homed = false; return false; }

    const int freeLoad = min(x.freeLoad, y.freeLoad);
    JsonDocument d;
    d["type"] = "calibration";
    d["travel_x_mm"] = x.squares * magnets::SQUARE_MM + 5; d["travel_y_mm"] = y.squares * magnets::SQUARE_MM;
    d["free_load"] = freeLoad;
    d["suggested_sgthrs"] = constrain(freeLoad / 4, 1, 255);   // trips at half the free load
    char buf[256]; serializeJson(d, buf); publish(buf);
    return home();                        // the stops may have cost steps
}

// A short move that needs no homing, for the first test of motors, directions
// and StallGuard. Slow, at most one square, and it reports the motor load.
bool MotionCore::jog(float dx, float dy) {
    if (!(fabsf(dx) <= 1 && fabsf(dy) <= 1)) return fail("out_of_range");
    if (!tmc_.answered()) return fail("driver_silent");
    setPhase("moving");
    setTier(SPEED_SLOW);
    const float speed = settings_.get(Set::HomeSpeed) * microsteps_ / 32.0f, sq = stepsPerSquare();
    stepA_.setMaxSpeed(speed); stepB_.setMaxSpeed(speed);
    stepA_.move(lroundf((dy - dx) * sq)); stepB_.move(lroundf((dx + dy) * sq));
    int lo[2] = {1023, 1023}, hi[2] = {0, 0}, n = 0, silent = 0, steady = 0;
    const uint32_t t0 = millis(); uint32_t seq = tmc_.load().seq;
    tmc_.startWatch();
    while (!abort_ && (stepA_.distanceToGo() || stepB_.distanceToGo())) {
        stepA_.run(); stepB_.run();
        const HardwareTMC::Load l = tmc_.load();
        if (l.seq == seq) continue;
        seq = l.seq;
        if (!cruising(speed)) { steady = 0; continue; }
        if (++steady <= 3) continue;
        n++;
        if (l.a < 0 || l.b < 0) { silent++; continue; }
        lo[0] = min(lo[0], l.a); hi[0] = max(hi[0], l.a); lo[1] = min(lo[1], l.b); hi[1] = max(hi[1], l.b);
    }
    tmc_.stopWatch();
    if (abort_) { halt(); Lock l(lock_); state_.homed = false; return fail("stopped"); }
    char buf[160];
    snprintf(buf, sizeof buf, "{\"type\":\"jog\",\"ms\":%u,\"load_a\":[%d,%d],\"load_b\":[%d,%d],\"samples\":%d,\"unanswered\":%d}",
             (unsigned)(millis() - t0), lo[0], hi[0], lo[1], hi[1], n, silent);
    publish(buf);
    return true;
}

void MotionCore::driverInfo() {
    char buf[400]; tmc_.describe(buf, sizeof buf); publish(buf);
}

// ---------------------------------------------------------------------------
// Pieces
// ---------------------------------------------------------------------------
bool MotionCore::carry(int ff, int fr, int tf, int tr, SpeedClass s, bool blind) {
    if (!state_.homed) return fail("not_homed");
    setPhase("moving");
    path::Point p[path::MAX_POINTS];
    int n = 1;
    if (blind) p[0] = { (float)tf, (float)tr };      // straight there, whatever is in the way
    else {
        const Matrix m = scanBoard();
        if (!m.cell[fr][ff]) return fail("no_piece");
        if (m.cell[tr][tf])  return fail("occupied");
        n = path::plan(m.cell, ff, fr, tf, tr, p, path::MAX_POINTS);
        if (!n) return fail("no_path");
    }
    setTier(s);
    const bool ok = haul(ff, fr, p, n);
    setMagnet(0);
    if (!ok || blind) return ok;
    delay(80);
    const Matrix after = scanBoard();
    if (after.cell[fr][ff] || !after.cell[tr][tf]) return fail("not_verified");
    return true;
}

// Take the piece at (x, y) along the points. If no magnet reaches all the way,
// put it down where the next one can take over.
bool MotionCore::haul(float x, float y, const path::Point* p, int n) {
    using magnets::MAGNET;
    int i = 0;
    while (i < n) {
        // The magnet that gets furthest, measured in half squares; of equals,
        // the one with the shortest way to the piece.
        const BoardPos at = kinematics::toBoard({stepA_.currentPosition(), stepB_.currentPosition()}, stepsPerSquare());
        int best = -1, bestSteps = 0, bestI = 0; float bestX = 0, bestY = 0, bestWay = 0;
        for (int m = 0; m < 4; m++) {
            if (!magnets::reaches(m, x, y)) continue;
            int steps = 0, j = i; float cx = x, cy = y;
            for (; j < n; j++) {
                const float len = max(fabsf(p[j].x - cx), fabsf(p[j].y - cy));
                const int parts = max(1, (int)lroundf(len * 2)); const float sx = (p[j].x - cx) / parts, sy = (p[j].y - cy) / parts;
                int k = 0;
                while (k < parts && magnets::reaches(m, cx + sx, cy + sy)) { cx += sx; cy += sy; k++; steps++; }
                if (k < parts) break;
            }
            const float way = hypotf(x + MAGNET[m].dx / magnets::SQUARE_MM - at.x, y + MAGNET[m].dy / magnets::SQUARE_MM - at.y);
            if (steps > bestSteps || (steps && steps == bestSteps && way < bestWay)) { best = m; bestSteps = steps; bestI = j; bestX = cx; bestY = cy; bestWay = way; }
        }
        if (best < 0) return fail("no_path");
        const float ox = MAGNET[best].dx / magnets::SQUARE_MM, oy = MAGNET[best].dy / magnets::SQUARE_MM;
        if (!gotoBoard({x + ox, y + oy})) return false;
        setMagnet(best + 1);
        delay(150);                                  // let the piece settle on the field
        for (; i < bestI; i++) if (!gotoBoard({p[i].x + ox, p[i].y + oy})) return false;
        if (i < n && !gotoBoard({bestX + ox, bestY + oy})) return false;
        delay(100);
        setMagnet(0);
        x = bestX; y = bestY;
    }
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

void MotionCore::setMagnet(int m) {
#if OPENPHANTOM_SAFE_MODE
    m = 0;
#endif
    for (uint8_t pin : MAGNET_PINS) digitalWrite(pin, HIGH);          // active-low; never two at once
    if (m >= 1 && m <= 4) digitalWrite(MAGNET_PINS[m - 1], LOW);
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
