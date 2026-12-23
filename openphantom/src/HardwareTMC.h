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

    // Version and status registers of both drivers as JSON, for bring-up.
    void describe(char* out, size_t n);

    // Apply a DriveTier (microsteps + chopper) with the given current. This
    // changes the microstepping: the caller must rescale its step positions.
    void applyTier(SpeedClass cls, uint16_t rms_mA);

    // Switch both output stages off; applyTier() switches them on again.
    void release();

    // Configure StallGuard for sensorless homing (call before a homing seek).
    void enableStallGuard(uint8_t sgthrs, uint32_t tcoolthrs);

    // StallGuard load result (higher = less load), or -1 if the driver did not
    // answer. The library reports a missing reply as 0, which would look
    // exactly like a stall, so the two must be told apart here.
    // Motor load while moving. A reading blocks for 4 ms, in which the motors
    // would stand still, so a task on the other core takes them. Between
    // startWatch() and stopWatch() nothing else may talk to the drivers.
    struct Load { uint32_t seq; int a, b; };       // -1: no answer; lower = more load
    void startWatch();
    void stopWatch();
    Load load();

    uint16_t activeMicrosteps() const { return microsteps_; }

private:
    TMC2209Stepper drvA;
    TMC2209Stepper drvB;
    uint16_t microsteps_ = 0;
    bool     answered_ = false;
    volatile bool     watch_ = false;
    volatile uint32_t load_ = 0;                   // seq:10 | a+1:11 | b+1:11
    SemaphoreHandle_t bus_ = nullptr;
    static void watchTask(void* self);

    void configOne(TMC2209Stepper& d, const DriveTier& t, uint16_t rms_mA);
    static int stall(TMC2209Stepper& d) { const uint16_t v = d.SG_RESULT(); return d.CRCerror ? -1 : v; }
};