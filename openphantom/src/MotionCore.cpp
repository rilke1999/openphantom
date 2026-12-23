// SPDX-License-Identifier: MIT
#include "MotionCore.h"
#include <ArduinoJson.h>

// AccelStepper "speed" (steps/s) and acceleration for coordinated moves. These
// are conservative starting points; raise them once homing/geometry are solid.
static constexpr float MOVE_MAX_SPS   = 4000.0f;
static constexpr float MOVE_ACCEL_SPS = 8000.0f;

MotionCore::MotionCore() {
    lock_  = xSemaphoreCreateMutex();
    queue_ = xQueueCreate(16, sizeof(Command));
}

bool MotionCore::begin() {
    bool ok = tmc_.begin();           // UART up, drivers configured, enabled
    sensors_.begin();

    stepA_.setMaxSpeed(MOVE_MAX_SPS);
    stepA_.setAcceleration(MOVE_ACCEL_SPS);
    stepB_.setMaxSpeed(MOVE_MAX_SPS);
    stepB_.setAcceleration(MOVE_ACCEL_SPS);

    // Magnet pins: ACTIVE-LOW, so drive HIGH (off) at boot for safety.
    for (uint8_t p : MAGNET_PINS) { pinMode(p, OUTPUT); digitalWrite(p, HIGH); }

    refreshBoard();
    lastActivityMs_ = millis();
    return ok;
}

// ---------------------------------------------------------------------------
// Task plumbing
// ---------------------------------------------------------------------------
void MotionCore::startTask() {
    // Pin to core 1 so step timing is not disturbed by the WiFi/BT stack on core 0.
    xTaskCreatePinnedToCore(&MotionCore::taskTrampoline, "motion", 8192, this, 3, nullptr, 1);
}
void MotionCore::taskTrampoline(void* self) { static_cast<MotionCore*>(self)->taskLoop(); }

void MotionCore::taskLoop() {
    Command c;
    for (;;) {
        // Wait up to 50 ms for work; otherwise fall through to idle maintenance.
        if (xQueueReceive(queue_, &c, pdMS_TO_TICKS(50)) == pdTRUE) {
            execute(c);
        } else {
            applySafetyIdle();
        }
    }
}

bool MotionCore::enqueue(const Command& c) {
    return xQueueSend(queue_, &c, 0) == pdTRUE;
}

void MotionCore::execute(const Command& c) {
    xSemaphoreTake(lock_, portMAX_DELAY);
    state_.busy = true; state_.lastCmdId = c.id;
    xSemaphoreGive(lock_);
    lastActivityMs_ = millis();

#if OPENPHANTOM_SAFE_MODE
    // Read-only bring-up (docs/BRINGUP-AND-TESTING.md, M1): accept the request
    // but refuse anything that would energize the motors or magnet.
    switch (c.type) {
        case CmdType::Home: case CmdType::MoveSquare: case CmdType::GotoXY:
        case CmdType::Magnet: case CmdType::AutoSetup:
            setMagnet(false);
            xSemaphoreTake(lock_, portMAX_DELAY);
            state_.busy = false; state_.phase = "safe-mode";
            xSemaphoreGive(lock_);
            emit("{\"type\":\"motion\",\"phase\":\"refused\",\"reason\":\"safe_mode\"}");
            return;
        default: break;   // SetSpeed / Stop are harmless
    }
#endif

    bool ok = true;
    switch (c.type) {
        case CmdType::Home:       ok = home(); break;
        case CmdType::MoveSquare: ok = moveSquare(c.fromFile,c.fromRank,c.toFile,c.toRank,c.speed); break;
        case CmdType::GotoXY:     ok = gotoBoard({c.x,c.y}, c.speed, false); break;
        case CmdType::Magnet:     setMagnet(c.magnetOn, c.magnetPower); break;
        case CmdType::SetSpeed:   speed_ = c.speed; break;
        case CmdType::AutoSetup:  ok = autoSetup(c.target); break;
        case CmdType::Stop:       setMagnet(false); tmc_.setHold(); break;
    }

    refreshBoard();
    xSemaphoreTake(lock_, portMAX_DELAY);
    state_.busy = false; state_.phase = "idle";
    xSemaphoreGive(lock_);

    JsonDocument d;
    d["type"] = "motion"; d["phase"] = "finished"; d["id"] = c.id; d["ok"] = ok;
    char buf[128]; serializeJson(d, buf); emit(buf);
}

// ---------------------------------------------------------------------------
// Homing: StallGuard corner-seek + sensor zero  (see docs §4.2)
// ---------------------------------------------------------------------------
bool MotionCore::home() {
    xSemaphoreTake(lock_, portMAX_DELAY); state_.phase = "homing"; xSemaphoreGive(lock_);
    emit("{\"type\":\"home\",\"result\":\"start\"}");

    tmc_.enableStallGuard(HOMING_SGTHRS, HOMING_TCOOLTHRS);

    // Bottom stop, then left stop. In CoreXY, "down" and "left" are specific
    // (dirA,dirB) sign combinations; signs may need flipping per unit (the stock
    // firmware has a "no inversion (0.3.3 behaviour)" vs inverted switch).
    seekToStall(-1, -1);              // into the BOTTOM corner
    seekToStall(-1, +1);             // into the LEFT corner

    // Back off the hard stop so we are not pressed against it.
    stepA_.move(-HOMING_BACKOFF); stepB_.move(-HOMING_BACKOFF);
    while (stepA_.run() | stepB_.run()) { /* spin until both reach target */ }

    // Define this as the origin.
    stepA_.setCurrentPosition(0);
    stepB_.setCurrentPosition(0);

    // TODO: sensor cross-check pass ("HOMING WITH SENSOR" in the stock log) —
    // nudge until a known reference square reads as expected, then re-zero.

    xSemaphoreTake(lock_, portMAX_DELAY);
    state_.homed = true; state_.pos = {0,0};
    xSemaphoreGive(lock_);
    emit("{\"type\":\"home\",\"result\":\"ok\"}");
    return true;
}

long MotionCore::seekToStall(int dirA, int dirB) {
    // Creep in the given CoreXY belt direction until either driver's StallGuard
    // load crosses the threshold (carriage pressed against the frame).
    const long startA = stepA_.currentPosition();
    stepA_.setMaxSpeed(HOMING_SEEK_SPEED);
    stepB_.setMaxSpeed(HOMING_SEEK_SPEED);
    stepA_.move(dirA * 100000L);     // large "go until stall" target
    stepB_.move(dirB * 100000L);
    uint32_t t0 = millis();
    while (millis() - t0 < 8000) {   // 8 s safety timeout
        stepA_.run(); stepB_.run();
        // SG_RESULT falls toward 0 under load; treat a low value as a stall.
        if (tmc_.stallResultA() < HOMING_SGTHRS || tmc_.stallResultB() < HOMING_SGTHRS) break;
    }
    stepA_.stop(); stepB_.stop();
    stepA_.setMaxSpeed(MOVE_MAX_SPS); stepB_.setMaxSpeed(MOVE_MAX_SPS);
    return stepA_.currentPosition() - startA;
}

// ---------------------------------------------------------------------------
// Transport a piece from one square to another  (see docs §4.4)
// ---------------------------------------------------------------------------
bool MotionCore::moveSquare(int ff,int fr,int tf,int tr,SpeedClass s) {
    if (!state_.homed) return false;
    xSemaphoreTake(lock_, portMAX_DELAY); state_.phase = "moving"; xSemaphoreGive(lock_);
    tmc_.applyTier(s);

    // 1. Go to the source WITHOUT the magnet (so we don't drag anything).
    if (!gotoBoard(kinematics::squareCenter(ff,fr), s, false)) return false;
    // 2. Engage the magnet to grab the piece.
    setMagnet(true);
    delay(120);  // let the field settle / piece seat
    // 3. Carry to the destination. A full implementation routes along square
    //    edges to weave between neighbours; here we take the direct centre line.
    //    TODO: replace with generateTrajectory() avoiding occupied squares,
    //    and route captures to the outer lane first.
    if (!gotoBoard(kinematics::squareCenter(tf,tr), s, true)) return false;
    // 4. Release.
    setMagnet(false);
    delay(80);

    // 5. Verify with the sensors; report but do not hard-fail (centering will fix).
    Matrix m = sensors_.scan();
    bool verified = !m.cell[fr][ff] && m.cell[tr][tf];
    tmc_.setHold();
    return verified;
}

// Raw coordinated CoreXY move to a board position.
bool MotionCore::gotoBoard(const BoardPos& p, SpeedClass s, bool /*magnet*/) {
    tmc_.applyTier(s);
    bool ok = runTo(p);
    xSemaphoreTake(lock_, portMAX_DELAY); state_.pos = p; xSemaphoreGive(lock_);
    return ok;
}

bool MotionCore::runTo(const BoardPos& p) {
    // CoreXY: convert the target board position to absolute motor step targets
    // and drive both steppers there together (AccelStepper ramps each).
    kinematics::MotorSteps tgt = kinematics::toMotors(p);
    stepA_.moveTo(tgt.a);
    stepB_.moveTo(tgt.b);
    uint32_t t0 = millis();
    while (stepA_.distanceToGo() != 0 || stepB_.distanceToGo() != 0) {
        stepA_.run(); stepB_.run();
        if (millis() - t0 > 20000) return false;   // move watchdog
    }
    lastActivityMs_ = millis();
    return true;
}

// ---------------------------------------------------------------------------
// Magnet
// ---------------------------------------------------------------------------
void MotionCore::setMagnet(bool on, uint8_t /*power*/) {
    // ACTIVE-LOW: LOW = on. (PWM strength via LEDC is a future refinement once
    // the four-pin arrangement is verified; see config.h note.)
    for (uint8_t pin : MAGNET_PINS) digitalWrite(pin, on ? LOW : HIGH);
    lastActivityMs_ = millis();
}

// ---------------------------------------------------------------------------
// Auto-setup / centering: reconcile the physical board to a target  (docs §4.5)
// ---------------------------------------------------------------------------
bool MotionCore::autoSetup(const char* target) {
    xSemaphoreTake(lock_, portMAX_DELAY); state_.phase = "snapping"; xSemaphoreGive(lock_);
    emit("{\"type\":\"motion\",\"phase\":\"snapping\"}");

    // Build the desired occupancy. "startpos" = standard start; a FEN would be
    // parsed here. We only know occupancy (not piece identity) from the sensors,
    // so this reconciles presence/absence, matching the stock "snapping" routine.
    Matrix want;
    if (strcmp(target, "startpos") == 0) {
        for (int f = 1; f <= 8; f++) {
            want.cell[1][f] = want.cell[2][f] = true;   // black back rank + pawns
            want.cell[7][f] = want.cell[8][f] = true;   // white pawns + back rank
        }
    } else {
        // TODO: parse FEN -> occupancy.
        return false;
    }

    Matrix have = sensors_.scan();
    if (have == want) { emit("{\"type\":\"motion\",\"phase\":\"finished\"}"); return true; }

    // Minimal reconciliation: for each "present but should be empty" cell, carry
    // the piece to a "should be present but empty" cell. A production version
    // matches by nearest target and routes around occupied squares.
    CellChange extra[64]; int nExtra = 0;
    CellChange missing[64]; int nMissing = 0;
    for (int r = 0; r < BOARD_N; r++) for (int f = 0; f < BOARD_N; f++) {
        if (have.cell[r][f] && !want.cell[r][f]) extra[nExtra++]   = {f,r,true};
        if (!have.cell[r][f] && want.cell[r][f]) missing[nMissing++]= {f,r,false};
    }
    int k = (nExtra < nMissing) ? nExtra : nMissing;
    for (int i = 0; i < k; i++)
        moveSquare(extra[i].file, extra[i].rank, missing[i].file, missing[i].rank, speed_);

    emit("{\"type\":\"motion\",\"phase\":\"finished\"}");
    return true;
}

// ---------------------------------------------------------------------------
// Safety + state
// ---------------------------------------------------------------------------
void MotionCore::applySafetyIdle() {
    if (millis() - lastActivityMs_ > SAFETY_IDLE_MS) {
        setMagnet(false);
        tmc_.setHold();   // drop to hold current; motors stay referenced
    }
}

void MotionCore::refreshBoard() {
    Matrix m = sensors_.scan();
    int pc; Sensors::looksHealthy(m, pc);
    xSemaphoreTake(lock_, portMAX_DELAY);
    board_ = m;
    // battery percent is filled by the ADC reader elsewhere; left as-is here.
    xSemaphoreGive(lock_);
}

MotionState MotionCore::state() {
    xSemaphoreTake(lock_, portMAX_DELAY); MotionState s = state_; xSemaphoreGive(lock_);
    return s;
}
Matrix MotionCore::board() {
    xSemaphoreTake(lock_, portMAX_DELAY); Matrix m = board_; xSemaphoreGive(lock_);
    return m;
}
void MotionCore::emit(const char* json) { if (eventFn_) eventFn_(json); }
