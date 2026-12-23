// SPDX-License-Identifier: MIT
// ============================================================================
//  StallDetector.h — has the motor run into something?
// ----------------------------------------------------------------------------
//  Fed with one StallGuard reading after another. The rule is that of the stock
//  3.x firmware: a jump of more than 80 from one reading to the next, once the
//  carriage has moved 4 mm.
//
//  Why not simply "low means blocked", as the datasheet suggests? Against a stop
//  the motor slips, and the readings jump. On our board they were 172 on one
//  motor and 44 on the other, and at 22 mm/s never below 32. Waiting for low
//  values pushed the carriage against the stop for much too long.
//
//  That rule is for homing, always at the same slow speed. In a fast move the
//  readings are higher and swing more without any obstacle: 336 to 436 at
//  250 mm/s on our board. At a real stop they fell from above 100 to 2-4. So in
//  a move only a fall counts, and only to less than half.
//
//  Plain C++ without Arduino, so test/native runs it on a desktop.
// ============================================================================
#pragma once

class StallDetector {
public:
    enum class Rule { Homing, Move };
    explicit StallDetector(int jump, Rule rule = Rule::Homing) : jump_(jump), rule_(rule) {}

    // moved: millimetres since the start of this movement. True: stop now.
    bool add(int reading, float moved) {
        const int before = last_;
        previous_ = before; last_ = reading;
        if (before < 0 || moved < START_MM) return false;
        const int d = reading > before ? reading - before : before - reading;
        if (reading < low_) low_ = reading;
        if (reading > high_) high_ = reading;
        if (d > most_) most_ = d;
        return d > jump_ && (rule_ == Rule::Homing || reading * 2 < before);
    }
    void restart() { last_ = -1; }                   // the next reading has nothing to compare with
    // What was seen, for tuning
    int lowest() const { return low_; }
    int highest() const { return high_; }
    int largestJump() const { return most_; }
    int last() const { return last_; }               // the reading that made it stop
    int previous() const { return previous_; }       // and the one before

private:
    static constexpr float START_MM = 4;         // the readings swing while the motor starts
    int jump_;
    Rule rule_;
    int last_ = -1, previous_ = -1, low_ = 1023, high_ = 0, most_ = 0;
};
