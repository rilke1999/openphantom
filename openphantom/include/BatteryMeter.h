// SPDX-License-Identifier: MIT
// ============================================================================
//  BatteryMeter.h — from ADC counts to percent
// ----------------------------------------------------------------------------
//  The same calculation as the stock 3.x firmware on a version 2 board, except
//  that the result never exceeds 100. Where the numbers come from, and what is
//  not known about them: docs/BATTERY.md.
//
//  Plain C++ without Arduino, so test/native runs it on a desktop.
// ============================================================================
#pragma once

class BatteryMeter {
public:
    static constexpr int EMPTY = 2500, FULL = 3200;

    // lowest: the smallest of several readings, every 5 seconds
    void add(int lowest) {
        average_ = average_ < 0 ? lowest : 0.8f * average_ + 0.2f * lowest;
        const int now = (int)((average_ - EMPTY) * 100 / (FULL - EMPTY));
        const int limited = now < 0 ? 0 : now > 100 ? 100 : now;
        if (percent_ < 0) percent_ = limited;
        else if (limited > percent_ + 2) percent_ += 2;      // changes slowly, as stock shows it
        else if (limited < percent_ - 2) percent_ -= 2;
        else percent_ = limited;
    }
    int percent() const { return percent_; }                 // -1: not known yet

private:
    float average_ = -1;
    int   percent_ = -1;
};
