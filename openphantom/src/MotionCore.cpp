// SPDX-License-Identifier: MIT
#include "MotionCore.h"
#include "Lock.h"
#include "BoardPins.h"
#include "ChessBoard.h"
#include <ArduinoJson.h>

static constexpr uint32_t SCAN_EVERY_MS = 100;    // sensor polling while idle
static constexpr float    MAX_TRAVEL_MM = 450;    // a seek longer than this missed the stop
// Acceleration per second as a multiple of the speed, as in the stock firmware
static constexpr float    GAIN_SETUP = 2.0f, GAIN_GAME = 3.1f, GAIN_HOMING = 2.17f;

MotionCore::MotionCore(Settings& s) : settings_(s) {
    lock_  = xSemaphoreCreateMutex();
    queue_ = xQueueCreate(16, sizeof(Command));
}

bool MotionCore::begin() {
    // Magnet first: active-low pins, so HIGH = off.
    for (uint8_t p : MAGNET_PINS) { digitalWrite(p, HIGH); pinMode(p, OUTPUT); }
    const bool ok = tmc_.begin();
    sensors_.begin();
    for (uint8_t p : { MOTOR_A_STEP_PIN, MOTOR_A_DIR_PIN, MOTOR_B_STEP_PIN, MOTOR_B_DIR_PIN }) { digitalWrite(p, LOW); pinMode(p, OUTPUT); }
    refreshBoard();
    lastActivityMs_ = millis();
    return ok;
}

// ---------------------------------------------------------------------------
// Task
// ---------------------------------------------------------------------------
void MotionCore::startTask() {
    // Core 1, away from the WiFi stack, so step timing stays even.
    if (xTaskCreatePinnedToCore(&MotionCore::taskTrampoline, "motion", 8192, this, 3, nullptr, 1) != pdPASS) Serial.println("ERROR: no memory for the motion task");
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

// White may sit at the far end (setting `turned`, "change sides" in GameController). Outside
// this class everybody means the squares of the game. In here they are places on the board, so
// turn them at the door: commands in execute(), the sensors in look().
void MotionCore::turn(Command& c) const {
    if (c.type == CmdType::MoveSquare || c.type == CmdType::Play || c.type == CmdType::King) {
        c.fromFile = 9 - c.fromFile; c.fromRank = 9 - c.fromRank; c.toFile = 9 - c.toFile; c.toRank = 9 - c.toRank;
        if (c.capFile) { c.capFile = 9 - c.capFile; c.capRank = 9 - c.capRank; }
        if (c.rookFromFile) { c.rookFromFile = 9 - c.rookFromFile; c.rookToFile = 9 - c.rookToFile; }
    }
    uint64_t squares = 0;
    for (int i = 0; i < 64; i++) if (c.squares >> i & 1) squares |= 1ULL << (63 - i);
    c.squares = squares;
    if (c.type == CmdType::Find) for (char* p = c.target; *p; p++) *p = 65 - *p;
    for (Command::Trip& t : c.trips) { t.from = 63 - t.from; t.to = 63 - t.to; }
}

void MotionCore::execute(const Command& given) {
    Command c = given;
    if (settings_.get(Set::Turned)) turn(c);
    // A Stop keeps the error of what it has stopped, for whoever asks later
    { Lock l(lock_); state_.busy = true; state_.lastCmdId = c.id; if (c.type != CmdType::Stop) state_.error = nullptr; }
    const uint32_t begun = lastActivityMs_ = millis();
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
        case CmdType::MoveSquare: ok = carry(c.fromFile, c.fromRank, c.toFile, c.toRank, c.speed ? c.speed : speed(), true, c.blind); break;
        case CmdType::Play:       ok = playMove(c); break;
        case CmdType::GotoXY: {
            const Speed& v = SPEEDS[c.speed ? c.speed : speed()];
            setPhase("moving"); setTier(v.setup);
            ok = travel(magnets::mm(c.x), magnets::mm(c.y), v.setup_mm_s, GAIN_SETUP);
            break;
        }
        case CmdType::Magnet:     setMagnet(c.magnet); break;
        case CmdType::SetSpeed:   settings_.set(Set::Speed, c.speed); break;
        case CmdType::AutoSetup:  ok = autoSetup(c.target); break;
        case CmdType::Centre:     ok = centrePieces(c); break;
        case CmdType::Find:       ok = findPiece(c); break;
        case CmdType::King:       ok = kingInTrouble(c.fromFile, c.fromRank, c.mate, c.id); break;
        case CmdType::Stop:       setMagnet(0); abort_ = false; break;
        case CmdType::Jog:        ok = jog(c.x, c.y); break;
        case CmdType::DriverInfo: driverInfo(); break;
        case CmdType::RawScan:    sensors_.printRaw(); break;
    }
    if (!ok) setMagnet(0);
#if !OPENPHANTOM_SAFE_MODE
    if (!tmc_.fault()) rest();          // the drivers stay on and hold the carriage, as in the stock firmware
#endif
    refreshBoard();
    {
        Lock l(lock_);
        state_.busy = false; state_.phase = "idle";
        if (c.type != CmdType::Stop) state_.error = error_;
        state_.pos = kinematics::toBoard({pos_[0], pos_[1]}, stepsPerSquare());
    }
    JsonDocument d;
    d["type"] = "motion"; d["phase"] = "finished"; d["id"] = c.id; d["ok"] = ok;
    if (c.type == CmdType::Play && c.ply) d["ply"] = c.ply;
    if (error_) d["error"] = error_;
    const uint32_t now = millis(); d["at_ms"] = now; d["took_ms"] = now - begun;
    char buf[220]; serializeJson(d, buf); publish(buf);
}

// Only after switching on or a wanted restart. After a crash or a voltage dip it could
// go on for ever: homing, crash, homing. And only on the board version we have tested.
bool MotionCore::mayHomeByItself() {
    const esp_reset_reason_t why = esp_reset_reason();
    const MotionState m = state();
    return !OPENPHANTOM_SAFE_MODE && (why == ESP_RST_POWERON || why == ESP_RST_EXT || why == ESP_RST_SW)
        && boardPins().version == TESTED_BOARD_VERSION && driversAnswered()
        && !m.homed && !m.busy && !m.queued && !m.lastCmdId;     // not even with Stop
}
void MotionCore::idle() {
    settings_.flush();                 // here, because writing to flash stops both cores for a while
    if (restFn_) restFn_();            // likewise
    if (millis() - lastScanMs_ >= SCAN_EVERY_MS) refreshBoard();
    if (!lastPowerMs_ || millis() - lastPowerMs_ >= BATTERY_EVERY_MS) readPower();
    // A magnet forgotten under a piece gets warm. The motors keep their low
    // current, as in the stock firmware: a carriage that can be pushed is no
    // longer where we think it is, and would run into a stop.
    if (millis() - lastActivityMs_ > SAFETY_IDLE_MS) { setMagnet(0); lastActivityMs_ = millis(); }
}

// ---------------------------------------------------------------------------
// Movement
// ---------------------------------------------------------------------------
void MotionCore::setTier(const DriveTier& t) {
    // Another microstepping: convert the step counters, or the carriage would
    // believe to be somewhere else entirely.
    for (long& p : pos_) p = lroundf((float)p * t.microsteps / tier_.microsteps);
    tier_ = t;
    tmc_.applyTier(t);
    resting_ = false;
}
void MotionCore::power() {
    if (!resting_) return;
    tmc_.setCurrent(tier_.rms_mA);
    resting_ = false;
    delay(30);                                       // let the field build up before the first step
}
void MotionCore::rest() {
    if (resting_) return;
    tmc_.setCurrent((uint16_t)settings_.get(Set::HoldCurrent));
    resting_ = true;
}
void MotionCore::setPosition(float x, float y) {
    pos_[0] = lroundf((y - x) * perMm()); pos_[1] = lroundf((x + y) * perMm());
}

// A straight line. The rounded steps of both motors, and its real length.
linemover::Leg MotionCore::leg(float dx, float dy) const {
    return { lroundf((dy - dx) * perMm()), lroundf((dx + dy) * perMm()), hypotf(dx, dy) };
}

// Something in the way: a stop, a hand, a cable. The drivers keep the current
// constant, so a collision does not show as current but as load, and only in
// StealthChop. A short circuit or overheating is reported in every mode.
bool MotionCore::hitSomething(const long from[2], StallDetector::Rule rule) {
    if (tmc_.fault()) return true;
    const HardwareTMC::Load l = tmc_.load();
    if (tier_.spreadcycle) return false;
    if (l.seq == loadSeq_) { blind_ = millis() - heardMs_ > BLIND_MS; return blind_; }
    loadSeq_ = l.seq;
    if (l.a >= 0 || l.b >= 0) heardMs_ = millis();
    else if (millis() - heardMs_ > BLIND_MS) { blind_ = true; return true; }
    const int reading[2] = { l.a, l.b };
    const float moved[2] = { labs(pos_[0] - from[0]) / perMm(), labs(pos_[1] - from[1]) / perMm() };
    bool hit = false;
    for (int i = 0; i < 2; i++) {
        if (reading[i] < 0) continue;
        // On a nearly diagonal way one motor hardly turns, and its reading says nothing: once a
        // move on our board stopped with one motor at 8 mm/s. The other one feels a collision.
        if (moved[i] * 4 < moved[1 - i]) { stall_[i].restart(); continue; }
        hit |= stall_[i].add(reading[i], moved[i], !line_.braking(), line_.speed());
        hit |= rule == StallDetector::Rule::Move && dip_.add(stall_[i].share());
    }
    return hit;
}

// Runs what line_ has been given, to the end or into something.
MotionCore::End MotionCore::run(StallDetector::Rule rule) {
    static const uint8_t STEP[2] = { MOTOR_A_STEP_PIN, MOTOR_B_STEP_PIN }, DIR[2] = { MOTOR_A_DIR_PIN, MOTOR_B_DIR_PIN };
    const bool invert[2] = { settings_.get(Set::InvertA) != 0, settings_.get(Set::InvertB) != 0 };
    long from[2] = { pos_[0], pos_[1] };              // of this leg
    const uint32_t t0 = millis();
    int leg = -1;
    float mm_s = 0;
    bool forward[2] = { true, true }, hit = false, late = false;
    for (StallDetector& d : stall_) d = StallDetector(settings_.get(Set::StallJump), rule);
    dip_.restart();
    loadSeq_ = tmc_.load().seq;
    power();
    blind_ = false; heardMs_ = millis();
    tmc_.startWatch();
    while (line_.busy()) {
        if (line_.leg() != leg) {
            leg = line_.leg();
            // At a corner the motors change speed at once, and the load with it:
            // that is no collision, so watch afresh.
            for (int i = 0; i < 2; i++) { stall_[i].restart(); from[i] = pos_[i]; }
            dip_.restart();
            for (int i = 0; i < 2; i++) { forward[i] = line_.forward(i); digitalWrite(DIR[i], forward[i] != invert[i]); }
        }
        const int step = line_.tick(micros());
        if (step) {
            for (int i = 0; i < 2; i++) if (step >> i & 1) { digitalWrite(STEP[i], HIGH); pos_[i] += forward[i] ? 1 : -1; }
            delayMicroseconds(1);
            for (int i = 0; i < 2; i++) if (step >> i & 1) digitalWrite(STEP[i], LOW);
        }
        hit = hitSomething(from, rule);
        late = millis() - t0 > 60000;
        if (hit || late || abort_) { mm_s = line_.speed(); line_.stop(); break; }
    }
    tmc_.stopWatch();
    lastActivityMs_ = millis();
    if (tmc_.fault()) { tmc_.release(); resting_ = true; fail("driver_fault"); return End::Failed; }
    if (blind_) { rest(); fail("no_load_reading"); return End::Failed; }     // could not feel a collision
    if (abort_ || late) { rest(); fail(late ? "timeout" : "stopped"); return End::Failed; }
    if (hit) {
        rest();
        // What it was, to tell a real obstacle from a false alarm afterwards
        char buf[160];
        snprintf(buf, sizeof buf, "{\"type\":\"hit\",\"load_a\":[%d,%d],\"load_b\":[%d,%d],\"leg\":%d,\"moved_a\":%.1f,\"moved_b\":%.1f,\"mm_s\":%d}",
                 stall_[0].previous(), stall_[0].last(), stall_[1].previous(), stall_[1].last(), leg,
                 labs(pos_[0] - from[0]) / perMm(), labs(pos_[1] - from[1]) / perMm(), (int)mm_s);
        publish(buf);
        if (rule == StallDetector::Rule::Move) { Lock l(lock_); strlcpy(lastHit_, buf, sizeof lastHit_); }
        return End::Hit;
    }
    return End::Arrived;
}

bool MotionCore::shift(float dx, float dy, float mm_s, float gain) {
    const linemover::Leg l = leg(dx, dy);
    line_.beginTravel(&l, 1, mm_s, gain * mm_s);
    const End e = run();
    if (e == End::Arrived) return true;
    Lock lock(lock_); state_.homed = false;           // steps may be lost
    return fail("blocked");                          // unless run() has named a reason
}
bool MotionCore::travel(float tx, float ty, float mm_s, float gain) {
    if (!state_.homed) return fail("not_homed");
    if (fabsf(tx) > CARRIAGE_X_MM || fabsf(ty) > CARRIAGE_Y_MM) return fail("out_of_range");
    return shift(tx - x(), ty - y(), mm_s, gain);
}
MotionCore::End MotionCore::seek(float dx, float dy, float mm_s) {
    const linemover::Leg l = leg(dx, dy);
    line_.beginTravel(&l, 1, mm_s, GAIN_HOMING * mm_s);
    return run(StallDetector::Rule::Homing);
}

// ---------------------------------------------------------------------------
// Homing, as the stock 3.x firmware does it (docs/MOTION-COMPARISON.md)
// ---------------------------------------------------------------------------
// One of the carriage's magnets on for 0.3 s: does the sensor of this lane
// square see it? file < 0: any square of that rank. The corners have sensors too.
bool MotionCore::magnetSeen(int magnet, int file, int rank) {
    const Matrix before = sensors_.scan(true);
    setMagnet(magnet);
    delay(300);
    const Matrix with = sensors_.scan(true);
    setMagnet(0);
    int f = file < 0 ? 0 : file; const int last = file < 0 ? BOARD_N - 1 : file;
    const int row = settings_.get(Set::FlipRanks) ? BOARD_N - 1 - rank : rank;
    while (f <= last && !(with.cell[row][f] && !before.cell[row][f])) f++;
    const bool seen = f <= last;
    char buf[96];
    snprintf(buf, sizeof buf, "{\"type\":\"home_check\",\"magnet\":%d,\"file\":%d,\"rank\":%d,\"seen\":%s}", magnet, seen ? f : file, rank, seen ? "true" : "false");
    publish(buf);
    return seen;
}

// To one stop (dx or dy is +1 or -1). It is accepted if the sensor sees the
// magnet. Between two sensors none does: then a second touch, from 20 mm away,
// must find it in the same place. An obstacle passes that test too, so where
// the sensor is known to be in reach (`sure`) nothing else counts.
bool MotionCore::homeSide(int dx, int dy, int magnet, int file, int rank, bool sure) {
    const float v = SPEEDS[SPEED_HOMING].setup_mm_s;
    float before = 0;
    // Taken pieces in the lane at the bottom: the magnet would pull at them, and where the carriage is along that
    // side is not known yet. Then two touches that agree have to do.
    bool pieces = false;
    if (!sure) { const Matrix m = scanBoard(); for (int f = 1; f <= 8; f++) pieces |= m.cell[0][f]; }
    for (int touch = 0; touch < 4; touch++) {
        // Aim beyond the stop: while braking a contact is felt less well
        const float far = touch ? HOMING_BACK_MM + HOMING_TOLERANCE_MM + HOMING_BRAKE_MM : MAX_TRAVEL_MM;
        const End e = seek(dx * far, dy * far, v);
        if (e == End::Failed) return false;
        const float at = dx ? x() : y();
        char buf[96];
        snprintf(buf, sizeof buf, "{\"type\":\"seek\",\"dx\":%d,\"dy\":%d,\"stalled\":%s,\"at\":%.2f}", dx, dy, e == End::Hit ? "true" : "false", at);
        publish(buf);
        if (e == End::Arrived) return fail("no_end_stop");
        const bool seen = !pieces && magnetSeen(magnet, file, rank);
        {   // each touch, for whoever asks afterwards why homing has failed
            Lock l(lock_);
            const size_t n = strlen(lastHome_);
            snprintf(lastHome_ + n, sizeof lastHome_ - n, "%s%s %.1f %s", n ? "; " : "", dx ? "right" : "bottom", at, seen ? "seen" : "not seen");
        }
        if (seen) return true;
        if (touch && fabsf(at - before) <= HOMING_TOLERANCE_MM) return sure ? fail("magnet_not_seen") : true;
        before = at;
        if (seek(-dx * HOMING_BACK_MM, -dy * HOMING_BACK_MM, v) == End::Failed) return false;
    }
    return fail("no_end_stop");
}

bool MotionCore::home() {
    setPhase("homing");
    { Lock l(lock_); state_.homed = false; lastHome_[0] = 0; }
    if (!tmc_.answered()) return fail("driver_silent");      // could not feel the stop
    publish("{\"type\":\"home\",\"result\":\"start\"}");
    const Speed& slow = SPEEDS[SPEED_HOMING]; const Speed& quick = SPEEDS[SPEED_DEFAULT];
    setTier(slow.setup);
    setPosition(0, 0);                                       // unknown; only differences count for now
    // Back and forth once: StealthChop adjusts itself while moving
    if (seek(30, 0, slow.setup_mm_s) == End::Failed) return false;
    if (seek(-30, 0, slow.setup_mm_s) == End::Failed) return false;

    if (!homeSide(0, -1, 4, -1, 0, false)) return false;     // bottom, magnet 4 below rank 1
    setPosition(x(), STOP_BOTTOM_MM);
    setTier(quick.setup);
    // Right, with magnet 3 in the lane beside a rank: that proves both stops. The iron of the
    // magnets drags pieces along even without current: on rank 2, where the stock firmware goes,
    // the board pulled its own rook from h1 to the lane. So take the rank with the fewest pieces on
    // it (magnets 1 and 3) and beside it (2 and 4, 10 mm off the middle). If a taken piece stands in
    // the lane there, the sensor could not tell it from the magnet.
    int beside = 0, fewest = 1000;
    const Matrix now = scanBoard();
    for (int r = 2; r <= 7; r++) {
        if (now.cell[r][9]) continue;
        int n = 0;
        for (int f = 0; f < BOARD_N; f++) n += 3 * now.cell[r][f] + now.cell[r - 1][f] + now.cell[r + 1][f];
        if (n < fewest) { fewest = n; beside = r; }
    }
    if (!beside) return fail("lane_full");
    if (!shift(0, HOMING_LIFT_MM + (beside - 2) * magnets::SQUARE_MM, quick.setup_mm_s, GAIN_SETUP)) return false;
    setTier(slow.setup);
    if (!homeSide(1, 0, 3, 9, beside, true)) return false;
    setPosition(STOP_RIGHT_MM, y());
    { Lock l(lock_); state_.homed = true; }
    publish("{\"type\":\"home\",\"result\":\"ok\"}");
    return true;
}

// A short move that needs no homing, for the first test of motors, directions
// and StallGuard. At homing speed, at most one square; reports the motor load.
bool MotionCore::jog(float dx, float dy) {
    if (!(fabsf(dx) <= 1 && fabsf(dy) <= 1)) return fail("out_of_range");
    if (!tmc_.answered()) return fail("driver_silent");
    setPhase("moving");
    setTier(SPEEDS[SPEED_HOMING].setup);
    const uint32_t t0 = millis();
    const bool ok = shift(dx * magnets::SQUARE_MM, dy * magnets::SQUARE_MM, SPEEDS[SPEED_HOMING].setup_mm_s, GAIN_HOMING);
    char buf[160];
    snprintf(buf, sizeof buf, "{\"type\":\"jog\",\"ms\":%u,\"load_a\":[%d,%d],\"load_b\":[%d,%d],\"largest_jump\":[%d,%d]}", (unsigned)(millis() - t0),
             stall_[0].lowest(), stall_[0].highest(), stall_[1].lowest(), stall_[1].highest(), stall_[0].largestJump(), stall_[1].largestJump());
    publish(buf);
    return ok;
}

void MotionCore::driverInfo() {
    char buf[400]; tmc_.describe(buf, sizeof buf); publish(buf);
}

// ---------------------------------------------------------------------------
// Pieces
// ---------------------------------------------------------------------------
bool MotionCore::carry(int ff, int fr, int tf, int tr, SpeedClass s, bool game, bool blind) {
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
    bool ok = haul(ff, fr, p, n, s, game);
    setMagnet(0);
    if (ok) rest();
    if (!ok || blind) return ok;
    delay(80);
    Matrix after = scanBoard();
    // It is still on its square: the magnet has not taken it along, because it stood beside the
    // middle, put down by hand. Pull it to the middle and try once more. Only at speeds at
    // which a collision is felt: there was none, so the carriage knows where it is.
    if (after.cell[fr][ff] && !after.cell[tr][tf] && !SPEEDS[s].setup.spreadcycle && !SPEEDS[s].game.spreadcycle) {
        publish("{\"type\":\"again\",\"why\":\"left_behind\"}");
        setTier(SPEEDS[speed()].setup);
        if (!(ff % 9 && fr % 9 ? pullTo(magnets::mm(ff), magnets::mm(fr), false) : pullAlongLane(ff, fr))) return false;
        ok = haul(ff, fr, p, n, s, game);
        setMagnet(0);
        if (!ok) return false;
        rest();
        delay(80);
        after = scanBoard();
    }
    // It left its square and arrived too far off the middle to be seen: pull once at the
    // new square before giving up. The stock firmware centres such squares too.
    if (!after.cell[fr][ff] && !after.cell[tr][tf] && tf % 9 && tr % 9) {
        setTier(SPEEDS[speed()].setup);
        if (!pullTo(magnets::mm(tf), magnets::mm(tr), false)) return false;
        delay(80);
        after = scanBoard();
    }
    if (after.cell[fr][ff] || !after.cell[tr][tf]) {
        // Perhaps only the piece was lost, perhaps the carriage hit something: in
        // SpreadCycle it cannot be felt. Do not trust the position any more.
        Lock l(lock_); state_.homed = false;
        return fail("not_verified");
    }
    return true;
}

// Take the piece at (x, y), in squares, along the points, without stopping at
// the corners. If no magnet reaches all the way, put it down where the next one
// can take over.
bool MotionCore::haul(float px, float py, const path::Point* p, int n, SpeedClass s, bool game) {
    using magnets::MAGNET; using magnets::SQUARE_MM; using magnets::mm;
    const Speed& v = SPEEDS[s];
    const float speed = game ? v.game_mm_s : v.setup_mm_s;
    setTier(game ? v.game : v.setup);
    int i = 0;
    while (i < n) {
        // The magnet that gets furthest, measured in half squares; of equals,
        // the one with the shortest way to the piece.
        int best = -1, bestSteps = 0, bestI = 0; float bestX = 0, bestY = 0, bestWay = 0;
        for (int m = 0; m < 4; m++) {
            if (!magnets::reaches(m, px, py)) continue;
            int steps = 0, j = i; float cx = px, cy = py;
            for (; j < n; j++) {
                const float len = max(fabsf(p[j].x - cx), fabsf(p[j].y - cy));
                const int parts = max(1, (int)lroundf(len * 2)); const float sx = (p[j].x - cx) / parts, sy = (p[j].y - cy) / parts;
                int k = 0;
                while (k < parts && magnets::reaches(m, cx + sx, cy + sy)) { cx += sx; cy += sy; k++; steps++; }
                if (k < parts) break;
            }
            const float way = hypotf(mm(px) + MAGNET[m].dx - x(), mm(py) + MAGNET[m].dy - y());
            if (steps > bestSteps || (steps && steps == bestSteps && way < bestWay)) { best = m; bestSteps = steps; bestI = j; bestX = cx; bestY = cy; bestWay = way; }
        }
        if (best < 0) return fail("no_path");
        const magnets::Magnet& g = MAGNET[best];
        if (!travel(mm(px) + g.dx, mm(py) + g.dy, speed, game ? GAIN_GAME : GAIN_SETUP)) return false;

        linemover::Leg legs[path::MAX_POINTS + 1];
        int k = 0;
        float cx = px, cy = py, ux = 0, uy = 0;              // so far, and the last direction
        auto add = [&](float tx, float ty, float beyond) {
            const float dx = (tx - cx) * SQUARE_MM, dy = (ty - cy) * SQUARE_MM, len = hypotf(dx, dy);
            if (len > 0.1f) { ux = dx / len; uy = dy / len; }
            if (len + beyond > 0.1f) legs[k++] = leg(dx + ux * beyond, dy + uy * beyond);
            cx = tx; cy = ty;
        };
        const bool partly = bestI < n;
        // A piece trails its magnet, so go a little too far. Not in the outer lane:
        // the end stop is close behind it.
        auto lane = [](float v) { return v < 0.5f || v > BOARD_N - 1.5f; };
        for (; i < bestI; i++) add(p[i].x, p[i].y, !partly && i == n - 1 && !lane(p[i].x) && !lane(p[i].y) ? OVERSHOOT_MM : 0);
        if (partly) add(bestX, bestY, OVERSHOOT_MM);
        setMagnet(best + 1);
        line_.beginCarry(legs, k, speed, { v.carry_start, v.carry_rate, v.carry_mid }, perMm());
        const End e = run();
        setMagnet(0);
        if (e != End::Arrived) { Lock l(lock_); state_.homed = false; return fail("blocked"); }
        px = bestX; py = bestY;
        // Away from the piece: the magnet's iron attracts it even without current
        rest();
        const float far = hypotf(x(), y());
        if (far > RETREAT_MM && !shift(-x() / far * RETREAT_MM, -y() / far * RETREAT_MM, v.setup_mm_s, GAIN_SETUP)) return false;
    }
    return true;
}

bool MotionCore::taken(uint32_t& from, Taken& out) {
    Lock l(lock_);
    if (takenCount_ - from > 16) from = takenCount_ - 16;
    if (from == takenCount_) return false;
    out = taken_[from++ % 16];
    return true;
}
bool MotionCore::clearToLane(int f, int r, SpeedClass s, bool game, uint32_t id) {
    int lf, lr;
    const Matrix m = scanBoard();
    if (!m.cell[r][f]) return fail("no_piece");
    if (!path::nearestLane(m.cell, f, r, lf, lr)) return fail("lane_full");
    if (!carry(f, r, lf, lr, s, game)) return false;
    if (id) {
        const bool turned = settings_.get(Set::Turned);
        Lock l(lock_);
        Taken& t = taken_[takenCount_++ % 16];
        t.id = id; t.f = turned ? 9 - lf : lf; t.r = turned ? 9 - lr : lr;
    }
    return true;
}

// A complete chess move. Each part runs only if the one before it worked.
bool MotionCore::playMove(const Command& c) {
    if (!state_.homed) return fail("not_homed");
    const SpeedClass s = c.speed ? c.speed : speed();
    // It may have waited behind another movement, and somebody may have touched the pieces meanwhile
    auto strange = [&] {
        const Matrix now = scanBoard();
        for (int i = 0; i < 64; i++) if (now.cell[i / 8 + 1][i % 8 + 1] && !(c.squares >> i & 1)) return true;
        return false;
    };
    if (c.squares && strange()) {
        vTaskDelay(pdMS_TO_TICKS(200));                // not just a hand passing by
        if (strange()) return fail("board_differs");
    }
    if (c.capFile && !clearToLane(c.capFile, c.capRank, s, true, c.id)) return false;
    if (!carry(c.fromFile, c.fromRank, c.toFile, c.toRank, s, true)) return false;
    return !c.rookFromFile || carry(c.rookFromFile, c.fromRank, c.rookToFile, c.fromRank, s, true);
}

// Pull every piece to the middle of its square, as the stock firmware does at
// every start; also taken pieces in the lane. Also where the game expects a piece that no sensor sees: it stands
// too far off the middle, and nothing else would ever bring it back. A piece that has just moved
// and is not found there may have been put back where it came from, so that square comes next.
bool MotionCore::centrePieces(const Command& c) {
    uint64_t expected = c.squares; const bool onlyUnseen = c.unseen;
    if (!state_.homed) return fail("not_homed");
    setPhase("centring");
    const Matrix now = scanBoard();
    auto wanted = [&](int f, int r) { return (expected >> ((r - 1) * 8 + f - 1) & 1) && !now.cell[r][f]; };
    int lost = 0, strange = 0;
    for (int r = 1; r <= 8; r++) for (int f = 1; f <= 8; f++) {
        lost += wanted(f, r);
        strange += now.cell[r][f] && !(expected >> ((r - 1) * 8 + f - 1) & 1);
    }
    // Then this is not the position on the board. By itself (onlyUnseen) we are stricter:
    // one piece on a square that should be empty is enough to leave everything alone.
    if (lost > MAX_LOST || (onlyUnseen && strange)) expected = 0;
    if (onlyUnseen && (!lost || !expected)) return true;
    setTier(SPEEDS[speed()].setup);
    for (int r = 8; r >= 1; r--) for (int i = 8; i >= 1; i--) {
        const int f = r % 2 ? 9 - i : i;                     // there and back
        if (!wanted(f, r) && (onlyUnseen || !now.cell[r][f])) continue;
        if (!pullTo(magnets::mm(f), magnets::mm(r), now.cell[r][f])) return false;
    }
    for (const Command::Trip& t : c.trips) {
        if (t.from == t.to || !(expected >> t.to & 1) || (expected >> t.from & 1)) continue;
        const Matrix m = scanBoard();
        const int f = t.from % 8 + 1, r = t.from / 8 + 1;
        if (m.cell[t.to / 8 + 1][t.to % 8 + 1] || m.cell[r][f]) continue;
        if (!pullTo(magnets::mm(f), magnets::mm(r), false)) return false;
    }
    if (onlyUnseen) return true;
    // Taken pieces, once round the board. No magnet reaches the four corners.
    for (int i = 1; i <= 8; i++) if (now.cell[9][i]     && !pullAlongLane(i, 9)) return false;
    for (int i = 8; i >= 1; i--) if (now.cell[i][9]     && !pullAlongLane(9, i)) return false;
    for (int i = 8; i >= 1; i--) if (now.cell[0][i]     && !pullAlongLane(i, 0)) return false;
    for (int i = 1; i <= 8; i++) if (now.cell[i][0]     && !pullAlongLane(0, i)) return false;
    return true;
}

// At the rim there is no room to pull outwards, so only along it: 10 mm one way, and
// back to 4 mm past the middle. Directions and lengths as in the stock firmware.
bool MotionCore::pullAlongLane(int f, int r) {
    const Speed& v = SPEEDS[speed()];
    const bool side = f % 9 == 0;                             // left or right; else top or bottom
    const float way = f == 0 || r == 0 ? -1.0f : 1.0f;
    const float px = magnets::mm(f), py = magnets::mm(r);
    int m = -1; float best = 0;
    for (int k = 0; k < 4; k++) {
        const float cx = px + magnets::MAGNET[k].dx, cy = py + magnets::MAGNET[k].dy, w = hypotf(cx - x(), cy - y());
        if (!magnets::reaches(k, f, r) || (side ? fabsf(cy) > CARRIAGE_Y_MM - 10.5f : fabsf(cx) > CARRIAGE_X_MM - 10.5f) || (m >= 0 && w >= best)) continue;
        m = k; best = w;
    }
    if (m < 0) return true;
    if (!travel(px + magnets::MAGNET[m].dx, py + magnets::MAGNET[m].dy, v.setup_mm_s, GAIN_SETUP)) return false;
    rest();
    setMagnet(m + 1);
    bool ok = shift(side ? 0 : 10 * way, side ? 10 * way : 0, v.setup_mm_s, GAIN_SETUP);
    rest();
    ok = ok && shift(side ? 0 : -14 * way, side ? -14 * way : 0, v.setup_mm_s, GAIN_SETUP);
    rest();
    setMagnet(0);
    return ok;
}

// The nearest magnet that can pull a piece here to all sides without a stop in the way, or -1.
int MotionCore::magnetFor(float px, float py) const {
    int m = -1; float way = 0;
    for (int k = 0; k < 4; k++) {
        const float cx = px + magnets::MAGNET[k].dx, cy = py + magnets::MAGNET[k].dy, w = hypotf(cx - x(), cy - y());
        if (fabsf(cx) > CARRIAGE_X_MM - 12.5f || fabsf(cy) > CARRIAGE_Y_MM - 12.5f || (m >= 0 && w >= way)) continue;
        m = k; way = w;
    }
    return m;
}

// Check: the king trembles, 3 mm to each side. Mate: 6 mm and longer, then it leaves the board.
// Slower than a move and within its own square, so that gears and neighbours are safe.
bool MotionCore::kingInTrouble(int f, int r, bool mate, uint32_t id) {
    if (!state_.homed) return fail("not_homed");
    if (!scanBoard().cell[r][f]) return true;                 // in a hand already
    const float px = magnets::mm(f), py = magnets::mm(r);
    const Speed& v = SPEEDS[speed()];
    const int m = magnetFor(px, py);
    if (m < 0) return true;
    setPhase("king");
    setTier(v.setup);
    if (!travel(px + magnets::MAGNET[m].dx, py + magnets::MAGNET[m].dy, v.setup_mm_s, GAIN_SETUP)) return false;
    rest();
    if (!scanBoard().cell[r][f]) return true;                 // lifted while the carriage was on its way
    setMagnet(m + 1);
    const float w = mate ? 6 : 3;
    bool ok = shift(-w, 0, v.setup_mm_s, GAIN_SETUP);
    for (int i = mate ? 5 : 2; ok && i; i--) ok = shift(2 * w, 0, v.setup_mm_s, GAIN_SETUP) && shift(-2 * w, 0, v.setup_mm_s, GAIN_SETUP);
    ok = ok && shift(w, 0, v.setup_mm_s, GAIN_SETUP);
    rest();
    setMagnet(0);
    if (!ok || !pullTo(px, py, true)) return false;
    if (!mate || clearToLane(f, r, speed(), true, id)) return true;
    if (!state_.homed) return false;
    error_ = nullptr;                                         // no way out: then it stays
    return true;
}

// A person has put a piece down where no sensor sees it. Pull on the squares in c.target, one after
// the other, until a sensor sees something new. If that is not the square we have just pulled on, a
// hand has moved a piece, and we leave the rest to it.
bool MotionCore::findPiece(const Command& c) {
    if (!state_.homed) return fail("not_homed");
    setPhase("searching");
    auto changed = [&](const Matrix& now) {
        for (int i = 0; i < 64; i++) if (now.cell[i / 8 + 1][i % 8 + 1] != (c.squares >> i & 1)) return true;
        return false;
    };
    const Speed& v = SPEEDS[speed()];
    setTier(v.setup);
    if (changed(scanBoard())) return true;
    for (const char* p = c.target; *p; p++) {
        const int f = (*p - 1) % 8 + 1, r = (*p - 1) / 8 + 1;
        const float px = magnets::mm(f), py = magnets::mm(r);
        const int m = magnetFor(px, py);
        if (m < 0) continue;
        if (!pullFromCorners(m, px + magnets::MAGNET[m].dx, py + magnets::MAGNET[m].dy)) return false;
        // Away from there before asking the sensors: they see the carriage's magnets too
        const float far = hypotf(x(), y());
        if (far > RETREAT_MM && !shift(-x() / far * RETREAT_MM, -y() / far * RETREAT_MM, v.setup_mm_s, GAIN_SETUP)) return false;
        rest();
        delay(80);
        const Matrix now = scanBoard();
        if (changed(now)) return !now.cell[r][f] || (c.squares >> (*p - 1) & 1) || pullTo(px, py, true);
    }
    return true;
}

// Switch the magnet on at all four corners in turn and drag to the middle.
bool MotionCore::pullFromCorners(int m, float cx, float cy) {
    static constexpr int8_t CORNER[4][2] = {{-1, 1}, {1, 1}, {1, -1}, {-1, -1}};
    const Speed& v = SPEEDS[speed()];
    for (const auto& k : CORNER) {
        if (!travel(cx + 12 * k[0], cy + 12 * k[1], v.setup_mm_s, GAIN_SETUP)) return false;
        rest();
        setMagnet(m + 1);
        const bool ok = travel(cx, cy, v.setup_mm_s, GAIN_SETUP);
        rest();
        setMagnet(0);
        if (!ok) return false;
    }
    return true;
}

// Low current between these small moves, as stock does: the pause it takes lets the
// piece come to rest.
bool MotionCore::pullTo(float px, float py, bool seen) {
    const Speed& v = SPEEDS[speed()];
    const int m = magnetFor(px, py);
    if (m < 0) return true;
    const float cx = px + magnets::MAGNET[m].dx, cy = py + magnets::MAGNET[m].dy;

    if (!seen && !pullFromCorners(m, cx, cy)) return false;

    // As stock: a little to the upper left, then back past the middle, because the piece trails
    // the magnet. Stock goes 1.5 mm to the right and 0.5 mm down. On the real board the pieces
    // then stood 1 mm to the left and 2.6 mm up, so we go on to 2.5 mm both ways.
    if (!travel(cx - 0.5f, cy + 0.5f, v.setup_mm_s, GAIN_SETUP)) return false;
    rest();
    setMagnet(m + 1);
    bool ok = shift(-10, 10, v.setup_mm_s, GAIN_SETUP);
    rest();
    ok = ok && shift(13, -13, v.setup_mm_s, GAIN_SETUP);
    rest();
    setMagnet(0);
    return ok;
}

// Fill the squares of a position. The sensors only tell occupied from empty, so
// this cannot sort pieces: it puts SOME piece on every square that needs one.
bool MotionCore::autoSetup(const char* target) {
    chess::Board want;
    if (strcmp(target, "startpos") && !want.setFen(target)) return fail("bad_fen");
    if (!state_.homed) return fail("not_homed");
    const bool turned = settings_.get(Set::Turned);
    for (int moves = 0; moves < 64; moves++) {
        setPhase("snapping");
        const Matrix have = scanBoard();
        auto wanted = [&](int f, int r) { if (turned) { f = 9 - f; r = 9 - r; } return f >= 1 && f <= 8 && r >= 1 && r <= 8 && want.at((r - 1) * 8 + f - 1); };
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
        if (best < 999) ok = carry(ff, fr, tf, tr, speed(), false);
        else if (sf >= 0) ok = clearToLane(sf, sr, speed(), false);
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

Matrix MotionCore::look() {
    const Matrix here = scanBoard();
    if (!settings_.get(Set::Turned)) return here;
    Matrix m;
    for (int r = 0; r < BOARD_N; r++) for (int f = 0; f < BOARD_N; f++) m.cell[r][f] = here.cell[BOARD_N - 1 - r][BOARD_N - 1 - f];
    return m;
}

void MotionCore::refreshBoard() {
    lastScanMs_ = millis();
    const Matrix m = look();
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

// Here and not elsewhere: battery and sensors share their address pins.
void MotionCore::readPower() {
    lastPowerMs_ = millis() | 1;
    const Sensors::Power p = sensors_.readPower();
    if (p.lowest >= 0) battery_.add(p.lowest);
    Lock l(lock_);
    state_.battery = battery_.percent(); state_.wall = p.wall; state_.charging = p.charging; state_.charged = p.charged;
}

void MotionCore::setPhase(const char* p) { Lock l(lock_); state_.phase = p; }
Matrix MotionCore::board() { Lock l(lock_); return board_; }
String MotionCore::lastHit() { Lock l(lock_); return lastHit_; }
String MotionCore::lastHome() { Lock l(lock_); return lastHome_; }
MotionState MotionCore::state() {
    Lock l(lock_);
    MotionState s = state_; s.queued = (int)uxQueueMessagesWaiting(queue_);
    return s;
}
