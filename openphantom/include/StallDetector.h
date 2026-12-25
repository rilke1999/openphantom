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
//  a move only a fall counts, and only to less than half. The slower the motor,
//  the lower the reading: while braking it may fall as much as the speed does. Without
//  that, a move on our board once stopped 0.2 mm before its end.
//
//  The stock rule misses a load that falls in two steps and then swings by less
//  than 80; in emulation the carriage once pushed on for 5 s. So there is a second
//  one, ours: unless it is braking, two readings in a row below half of the average.
//
//  Plain C++ without Arduino, so test/native runs it on a desktop.
// ============================================================================
#pragma once

class StallDetector {
public:
    enum class Rule { Homing, Move };
    explicit StallDetector(int jump, Rule rule = Rule::Homing) : jump_(jump), rule_(rule) {}

    // moved: millimetres since the start of this movement. True: stop now.
    // steady: not braking, so the reading should not become lower.
    // mm_s: the speed now, compared with that of the reading before.
    bool add(int reading, float moved, bool steady = false, float mm_s = 1) {
        const int before = last_;
        const float slower = mm_s < lastSpeed_ ? mm_s / lastSpeed_ : 1;
        previous_ = before; last_ = reading; lastSpeed_ = mm_s;
        if (before < 0 || moved < START_MM) return false;
        const int d = reading > before ? reading - before : before - reading;
        if (reading < low_) low_ = reading;
        if (reading > high_) high_ = reading;
        if (d > most_) most_ = d;
        const int part = slower < 1 && mm_s < CRAWL_MM_S ? 3 : 2;            // how far it has to fall in a move: to less than a half or a third
        return low(reading, steady) || (d > jump_ && (rule_ == Rule::Homing || reading * part < before * slower));
    }
    // The last reading as a share of the average, or -1: braking, or no average yet. For LoadDip.
    float share() const { return share_; }
    void restart() { last_ = -1; count_ = 0; lows_ = 0; share_ = -1; }                   // the next reading has nothing to compare with
    // What was seen, for tuning
    int lowest() const { return low_; }
    int highest() const { return high_; }
    int largestJump() const { return most_; }
    int last() const { return last_; }               // the reading that made it stop
    int previous() const { return previous_; }       // and the one before

private:
    bool low(int reading, bool steady) {
        share_ = steady && count_ >= SETTLED && average_ > 0 ? reading / average_ : -1;
        if (!steady) { count_ = 0; lows_ = 0; return false; }
        if (count_ >= SETTLED && reading * 2 < average_) return ++lows_ >= 2;
        lows_ = 0;
        average_ = count_ ? average_ + (reading - average_) / (count_ < SETTLED ? count_ + 1 : SETTLED) : reading;
        if (count_ < SETTLED) count_++;
        return false;
    }
    static constexpr int SETTLED = 8;            // readings that make an average
    float average_ = 0, lastSpeed_ = 0, share_ = -1;
    int   count_ = 0, lows_ = 0;
    // The last millimetres of braking: the readings swing more. The real board stopped there twice with nothing
    // in the way, at 9 mm/s: 132, then 50, and 142, then 58.
    static constexpr float CRAWL_MM_S = 15;
    static constexpr float START_MM = 4;         // the readings swing while the motor starts
    int jump_;
    Rule rule_;
    int last_ = -1, previous_ = -1, low_ = 1023, high_ = 0, most_ = 0;
};

// Both motors together, in a move: against an obstacle the readings of a slipping motor jump between a fifth
// and all of the usual, so two low ones in a row can take 9 mm to come. On average they are low at once.
// In a simulation the way against the obstacle was half as long in the worst tenth of the cases, with no more
// false alarms than from the rules above, however much the readings swing.
class LoadDip {
public:
    bool add(float share) {                              // of either motor, see StallDetector::share()
        if (share < 0) { n_ = 0; return false; }
        sum_[n_++ % LAST] = share;
        if (n_ < LAST) return false;
        float all = 0; for (float s : sum_) all += s;
        return all < ENOUGH * LAST;
    }
    void restart() { n_ = 0; }
private:
    static constexpr int LAST = 5;
    static constexpr float ENOUGH = 0.72f;
    float sum_[LAST] = {};
    int n_ = 0;
};
