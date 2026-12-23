// SPDX-License-Identifier: MIT
#include "HardwareTMC.h"

bool HardwareTMC::begin() {
    // The stock firmware runs the TMC UART at 115200. Pins default to the
    // board's Serial1 mapping; the Arduino core routes Serial1 to the TMC lines
    // as the vendor firmware did. If you re-pin, set them before begin().
    TMC_SERIAL.begin(115200);

    // Enable the drivers (shared /EN is active-low).
    pinMode(MOTOR_ENABLE_PIN, OUTPUT);
#if OPENPHANTOM_SAFE_MODE
    digitalWrite(MOTOR_ENABLE_PIN, HIGH);  // SAFE MODE: drivers stay DISABLED
#else
    digitalWrite(MOTOR_ENABLE_PIN, LOW);   // LOW = drivers enabled
#endif

    bool ok = true;
    for (TMC2209Stepper* d : {&drvA, &drvB}) {
        d->begin();
        d->toff(TMC_TOFF);          // enable the chopper
        d->rms_current(TMC_HOLD_mA);
        d->pwm_autoscale(true);     // StealthChop auto-tuning  [matches stock]
        d->pwm_autograd(true);
        d->I_scale_analog(false);   // use internal Vref, not the analog pin
        // test_connection(): 0 means the driver answered over UART.
        if (d->test_connection() != 0) ok = false;
    }
    applyTier(SPEED_SLOW);
    return ok;
}

void HardwareTMC::configOne(TMC2209Stepper& d, const DriveTier& t) {
    d.microsteps(t.microsteps);
    d.intpol(t.interpolate);
    d.en_spreadCycle(t.spreadcycle);   // true=SpreadCycle(fast), false=StealthChop(quiet)
    d.rms_current(t.rms_mA);
    d.toff(TMC_TOFF);
}

void HardwareTMC::applyTier(SpeedClass cls) {
    const DriveTier& t = DRIVE_TIERS[cls];
    configOne(drvA, t);
    configOne(drvB, t);
    microsteps_ = t.microsteps;
}

void HardwareTMC::setHold() {
    drvA.rms_current(TMC_HOLD_mA);
    drvB.rms_current(TMC_HOLD_mA);
}

void HardwareTMC::enableStallGuard(uint8_t sgthrs, uint32_t tcoolthrs) {
    // StallGuard only works in SpreadCycle-like conditions at moderate speed.
    // TCOOLTHRS sets the speed above which StallGuard/CoolStep is active; SGTHRS
    // is the load threshold at which a stall is declared (tune per unit).
    for (TMC2209Stepper* d : {&drvA, &drvB}) {
        d->TCOOLTHRS(tcoolthrs);
        d->SGTHRS(sgthrs);
        d->en_spreadCycle(false);   // StallGuard on TMC2209 runs under StealthChop seek
    }
}