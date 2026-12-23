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

    // True if both drivers answered at begin().
    bool answered() const { return answered_; }

    // Apply a DriveTier (microsteps + chopper) with the given current. This
    // changes the microstepping: the caller must rescale its step positions.
    void applyTier(SpeedClass cls, uint16_t rms_mA);

    // Drop to the low hold current between moves (reduces heat and buzzing).
    void setHold(uint16_t rms_mA);

    // Configure StallGuard for sensorless homing (call before a homing seek).
    void enableStallGuard(uint8_t sgthrs, uint32_t tcoolthrs);

    // StallGuard load result (higher = less load), or -1 if the driver did not
    // answer. The library reports a missing reply as 0, which would look
    // exactly like a stall, so the two must be told apart here.
    int stallResultA() { return stall(drvA); }
    int stallResultB() { return stall(drvB); }

    uint16_t activeMicrosteps() const { return microsteps_; }

private:
    TMC2209Stepper drvA;
    TMC2209Stepper drvB;
    uint16_t microsteps_ = 0;
    bool     answered_ = false;

    void configOne(TMC2209Stepper& d, const DriveTier& t, uint16_t rms_mA);
    static int stall(TMC2209Stepper& d) { const uint16_t v = d.SG_RESULT(); return d.CRCerror ? -1 : v; }
};