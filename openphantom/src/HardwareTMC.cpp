// SPDX-License-Identifier: MIT
#include "HardwareTMC.h"

bool HardwareTMC::begin() {
    // The stock firmware runs the TMC UART at 115200. Pins: see config.h.
    TMC_SERIAL.begin(115200, SERIAL_8N1, TMC_RX_PIN, TMC_TX_PIN);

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
    applyTier(SPEED_SLOW, DRIVE_TIERS[SPEED_SLOW].rms_mA);
    answered_ = ok;
    return ok;
}

void HardwareTMC::configOne(TMC2209Stepper& d, const DriveTier& t, uint16_t rms_mA) {
    d.microsteps(t.microsteps);
    d.intpol(t.interpolate);
    d.en_spreadCycle(t.spreadcycle);   // true=SpreadCycle(fast), false=StealthChop(quiet)
    d.rms_current(rms_mA);
    d.toff(TMC_TOFF);
}

void HardwareTMC::applyTier(SpeedClass cls, uint16_t rms_mA) {
    const DriveTier& t = DRIVE_TIERS[cls];
    configOne(drvA, t, rms_mA);
    configOne(drvB, t, rms_mA);
    microsteps_ = t.microsteps;
}

void HardwareTMC::setHold(uint16_t rms_mA) {
    drvA.rms_current(rms_mA);
    drvB.rms_current(rms_mA);
}

void HardwareTMC::enableStallGuard(uint8_t sgthrs, uint32_t tcoolthrs) {
    // StallGuard on the TMC2209 needs StealthChop and a moderate, steady speed.
    // SGTHRS is the threshold (stall when SG_RESULT <= 2*SGTHRS, tune per unit);
    // TCOOLTHRS only gates the DIAG pin, SG_RESULT is updated regardless.
    for (TMC2209Stepper* d : {&drvA, &drvB}) {
        d->TCOOLTHRS(tcoolthrs);
        d->SGTHRS(sgthrs);
        d->en_spreadCycle(false);
    }
}