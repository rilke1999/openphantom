// SPDX-License-Identifier: MIT
// ============================================================================
//  LineMover.h — when does which motor make its next step?
// ----------------------------------------------------------------------------
//  Moves the carriage along straight lines. Both motors run in proportion, so
//  the line is straight whatever its angle, and a path of several lines is run
//  without stopping at the corners.
//
//  Two speed curves, both measured on the stock 3.x firmware in emulation:
//   - Travel: constant acceleration up to the top speed, and down again.
//   - Carry: with a piece. Starts and ends slowly and gains speed in an S-curve,
//     so that the piece is not left behind.
//
//  At a corner a motor may have to start, stop or turn round from one step to the
//  next. The path slows down there, so that no motor changes its speed by more
//  than CORNER_MM_S at once. The stock firmware does not do this.
//
//  Plain C++ without Arduino, so test/native runs it on a desktop.
// ============================================================================
#pragma once
#include <math.h>
#include <stdint.h>

namespace linemover {

struct Leg { long a, b; float mm; };             // steps of both motors, length of the way

enum class Curve : uint8_t { Travel, Carry };

constexpr int   MAX_LEGS    = 24;
constexpr float START_MM_S  = 2;                 // travel starts and ends with this speed
constexpr float CORNER_MM_S = 77;                // belt speed; this much worked on a real board, 170 did not
constexpr float CORNER_ACC  = 600;               // mm/s2, before and after a corner
// Shape of a carry: speed over time is an S from `start` to the top speed, half
// way after `middle` seconds, `rate` (1/s) steep. `start` counts for the faster
// motor: on a diagonal, which one motor drives alone, the carriage starts at 0.7
// of it, and the speed rises over a distance about 9 % longer. Both fitted to
// e2-e4 and e4xd5 of the stock firmware. Its moves with corners do not show this.
struct Carry { float start, rate, middle; };

class LineMover {
public:
    // speed in mm/s, acceleration in mm/s2
    void beginTravel(const Leg* legs, int n, float speed, float acceleration) { acc_ = acceleration; begin(legs, n, Curve::Travel, speed); }
    void beginCarry(const Leg* legs, int n, float speed, const Carry& c, float stepsPerMm) {
        // Speed over distance, once per movement: the S-curve added up in small steps
        const float first = c.start < speed ? c.start : speed;
        float t = 0, s = 0;
        for (int i = 0; i < RAMP; i++) {
            const float share = 1 / (1 + expf(-c.rate * (t - c.middle))), v = first + (speed - first) * share;
            rampAt_[i] = s; ramp_[i] = share;
            for (int k = 0; k < 4; k++) { t += c.middle * 2 / RAMP / 4; s += v * c.middle * 2 / RAMP / 4; }
        }
        first_ = first; perMm_ = stepsPerMm;
        begin(legs, n, Curve::Carry, speed);
    }
    bool  busy() const { return at_ < n_; }
    void  stop() { at_ = n_; }
    float speed() const { return busy() ? v_ : 0; }                          // of the carriage, mm/s
    bool  braking() const { return braking_; }
    float done() const { return busy() ? before_ + leg_[at_].mm * i_ / count_ : total_; }
    bool  forward(int motor) const { return (motor ? leg_[at_].b : leg_[at_].a) >= 0; }   // of the present leg
    int   leg() const { return at_; }

    // Call as often as possible. Returns the motors to step now: bit 0 = A, bit 1 = B.
    // Their directions are forward(), as they were BEFORE this call.
    int tick(uint32_t micros) {
        if (!busy()) return 0;
        if (!started_) { started_ = true; next_ = micros; }
        if ((int32_t)(micros - next_) < 0) return 0;
        // The motor with more steps sets the pace, the other follows (Bresenham).
        int mask = 0;
        errA_ += absA_; if (2 * errA_ >= count_) { errA_ -= count_; mask |= 1; }
        errB_ += absB_; if (2 * errB_ >= count_) { errB_ -= count_; mask |= 2; }
        i_++;
        if ((i_ & 7) == 0) pace();
        // After a long interruption go on from now instead of catching up in a rush
        due_ += wait_;                                // whole microseconds move on, the rest is kept
        next_ += due_ >> 8; due_ &= 255;
        if ((int32_t)(micros - next_) > 2000) next_ = micros + (wait_ >> 8);
        if (i_ >= count_) { before_ += leg_[at_].mm; at_++; if (busy()) enter(); }
        return mask;
    }

private:
    static constexpr int RAMP = 32;
    void begin(const Leg* legs, int n, Curve curve, float speed) {
        n_ = 0; total_ = 0;
        for (int i = 0; i < n && n_ < MAX_LEGS; i++) if (legs[i].a || legs[i].b) { leg_[n_++] = legs[i]; total_ += legs[i].mm; }
        curve_ = curve; top_ = speed;
        for (int i = 0; i <= n_; i++) corner_[i] = i && i < n_ && curve == Curve::Carry ? cornerSpeed(leg_[i - 1], leg_[i]) : speed;
        // Slow enough for the corners after and before it as well
        for (int i = n_ - 1; i > 0; i--) corner_[i] = least(corner_[i], reach(corner_[i + 1], leg_[i].mm));
        for (int i = 1; i < n_; i++)     corner_[i] = least(corner_[i], reach(corner_[i - 1], leg_[i - 1].mm));
        v_ = 0; at_ = 0; before_ = 0; i_ = 0; next_ = 0; due_ = 0; started_ = false;
        if (n_) enter();
    }
    static float least(float a, float b) { return a < b ? a : b; }
    static float reach(float from, float mm) { return sqrtf(from * from + 2 * CORNER_ACC * mm); }
    // Speed of the carriage at which neither motor changes by more than CORNER_MM_S
    float cornerSpeed(const Leg& p, const Leg& q) const {
        const float a = fabsf(p.a / p.mm - q.a / q.mm) / perMm_, b = fabsf(p.b / p.mm - q.b / q.mm) / perMm_, most = a > b ? a : b;
        return most * top_ > CORNER_MM_S ? CORNER_MM_S / most : top_;
    }
    float ramp(float mm) const {                     // 0 at the ends, 1 at full speed
        for (int i = 1; i < RAMP; i++) if (mm < rampAt_[i])
            return ramp_[i - 1] + (ramp_[i] - ramp_[i - 1]) * (mm - rampAt_[i - 1]) / (rampAt_[i] - rampAt_[i - 1]);
        return 1;
    }
    void enter() {
        const Leg& l = leg_[at_];
        absA_ = labs_(l.a); absB_ = labs_(l.b); count_ = absA_ > absB_ ? absA_ : absB_;
        errA_ = errB_ = 0; i_ = 0;
        slant_ = curve_ == Curve::Carry && n_ == 1 ? l.mm * perMm_ / count_ : 1;    // 1 straight, 0.7 diagonal
        pace();
    }
    void pace() {
        const float was = v_;
        const float s = done(), left = total_ - s, near = s < left ? s : left;
        if (curve_ == Curve::Carry) {
            const float first = first_ * slant_;
            const float in = leg_[at_].mm * i_ / count_;
            v_ = first + (top_ - first) * ramp(near * sqrtf(sqrtf(slant_)));
            v_ = least(v_, least(reach(corner_[at_], in), reach(corner_[at_ + 1], leg_[at_].mm - in)));
        }
        else { v_ = sqrtf(START_MM_S * START_MM_S + 2 * acc_ * near); if (v_ > top_) v_ = top_; }
        braking_ = v_ < was;
        wait_ = (uint32_t)(256e6f * leg_[at_].mm / (v_ * count_));
    }
    static long labs_(long v) { return v < 0 ? -v : v; }

    Leg      leg_[MAX_LEGS];
    float    corner_[MAX_LEGS + 1] = {};             // highest speed at the start of each leg
    int      n_ = 0, at_ = 0;
    Curve    curve_ = Curve::Travel;
    float    rampAt_[RAMP] = {}, ramp_[RAMP] = {}, first_ = 1, perMm_ = 1, slant_ = 1;
    float    top_ = 1, acc_ = 1, total_ = 0, before_ = 0, v_ = 0;
    long     absA_ = 0, absB_ = 0, count_ = 1, i_ = 0, errA_ = 0, errB_ = 0;
    uint32_t next_ = 0;                              // us
    uint32_t wait_ = 0, due_ = 0;                    // 1/256 us
    bool     started_ = false, braking_ = false;
};

} // namespace linemover
