// SPDX-License-Identifier: MIT
#include "HardwareTMC.h"
#include "BoardPins.h"

bool HardwareTMC::begin() {
    // The stock firmware runs the TMC UART at 115200. Pins: see config.h.
    TMC_SERIAL.begin(115200, SERIAL_8N1, TMC_RX_PIN, TMC_TX_PIN);

    // Held high as the stock firmware does. Which pin depends on the board
    // version, and the wrong one is a sensor line: see BoardPins.h.
    if (boardPins().power >= 0) {
        pinMode(boardPins().power, OUTPUT);
        digitalWrite(boardPins().power, HIGH);
    }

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
    release();                          // no current until the first move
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

void HardwareTMC::release() {
    drvA.toff(0);
    drvB.toff(0);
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

void HardwareTMC::watchTask(void* p) {
    HardwareTMC& t = *static_cast<HardwareTMC*>(p);
    uint32_t seq = 0;
    for (;;) {
        if (!t.watch_) { vTaskDelay(pdMS_TO_TICKS(5)); continue; }
        xSemaphoreTake(t.bus_, portMAX_DELAY);
        if (t.watch_) {
            const int a = stall(t.drvA), b = stall(t.drvB);
            t.load_ = (++seq & 0x3FF) << 22 | (uint32_t)(a + 1) << 11 | (uint32_t)(b + 1);
        }
        xSemaphoreGive(t.bus_);
        vTaskDelay(1);
    }
}
void HardwareTMC::startWatch() {
    if (!bus_) {
        bus_ = xSemaphoreCreateMutex();
        xTaskCreatePinnedToCore(&HardwareTMC::watchTask, "tmcload", 3072, this, 2, nullptr, 0);
    }
    watch_ = true;
}
void HardwareTMC::stopWatch() {
    watch_ = false;
    if (bus_) { xSemaphoreTake(bus_, portMAX_DELAY); xSemaphoreGive(bus_); }   // wait for a reading under way
}
HardwareTMC::Load HardwareTMC::load() {
    const uint32_t v = load_;
    return { v >> 22, (int)(v >> 11 & 0x7FF) - 1, (int)(v & 0x7FF) - 1 };
}

void HardwareTMC::describe(char* out, size_t n) {
    // All four possible addresses, so that a wrong one shows. A driver that is
    // there reports 0x21 in the top byte of IOIN.
    int len = snprintf(out, n, "{\"type\":\"drivers\",\"found\":[");
    bool first = true;
    for (uint8_t addr = 0; addr < 4; addr++) {
        TMC2209Stepper d(&TMC_SERIAL, TMC_R_SENSE, addr);
        const uint32_t ioin = d.IOIN();
        if (d.CRCerror) continue;
        const uint32_t status = d.DRV_STATUS(), gstat = d.GSTAT();
        len += snprintf(out + len, n - len, "%s{\"addr\":%u,\"ioin\":\"%08x\",\"status\":\"%08x\",\"gstat\":%u}", first ? "" : ",",
                        addr, (unsigned)ioin, (unsigned)status, (unsigned)gstat);
        first = false;
    }
    snprintf(out + len, n - len, "]}");
}
