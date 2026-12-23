// SPDX-License-Identifier: MIT
// ============================================================================
//  HardwareTMC.h — TMC2209 stepper-driver configuration layer
// ----------------------------------------------------------------------------
//  Wraps the two TMC2209 drivers (shared UART bus) and applies the drive tiers
//  defined in config.h. The step/dir pulse generation itself is done by
//  AccelStepper inside MotionCore; this class only configures the silicon:
//  current, microstepping, chopper mode, and the StallGuard used for homing.
// ============================================================================
#pragma once
#include "config.h"
#include <TMCStepper.h>

class HardwareTMC {
public:
    // Driver objects are UART-addressed; both share TMC_SERIAL.
    HardwareTMC()
        : drvA(&TMC_SERIAL, TMC_R_SENSE, TMC_ADDR_A),
          drvB(&TMC_SERIAL, TMC_R_SENSE, TMC_ADDR_B) {}

    // Bring up the UART and put both drivers in a known-good baseline state.
    // Returns false if either driver fails to answer (check wiring/addresses).
    bool begin();

    // Apply a DriveTier (microsteps + current + chopper) to both drivers.
    void applyTier(SpeedClass cls);

    // Drop to the low hold current between moves (reduces heat and buzzing).
    void setHold();

    // Configure StallGuard for sensorless homing (call before a homing seek).
    void enableStallGuard(uint8_t sgthrs, uint32_t tcoolthrs);

    // Current StallGuard load result for an axis (higher = less load). Used by
    // the homing routine to detect the carriage hitting the end stop.
    uint16_t stallResultA() { return drvA.SG_RESULT(); }
    uint16_t stallResultB() { return drvB.SG_RESULT(); }

    uint16_t activeMicrosteps() const { return microsteps_; }

private:
    TMC2209Stepper drvA;
    TMC2209Stepper drvB;
    uint16_t microsteps_ = 0;

    void configOne(TMC2209Stepper& d, const DriveTier& t);
};