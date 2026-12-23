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
        d->rms_current(TMC_REST_mA);
        d->pwm_autoscale(true);     // StealthChop auto-tuning  [matches stock]
        d->pwm_autograd(true);
        d->I_scale_analog(false);   // use internal Vref, not the analog pin
        // test_connection(): 0 means the driver answered over UART.
        if (d->test_connection() != 0) ok = false;
    }
    applyTier(SPEEDS[SPEED_HOMING].setup);
    release();                          // no current until the first move
    // Here and not at the first move: without this task nothing would feel a
    // collision, so if there is no memory for it, nothing may move.
    // More urgent than the web server (10): a flood of requests kept it waiting so long that
    // moves were given up. It only waits for the bus most of the time.
    bus_ = xSemaphoreCreateMutex();
    if (!bus_ || xTaskCreatePinnedToCore(&HardwareTMC::watchTask, "tmcload", 3072, this, 11, nullptr, 0) != pdPASS) {
        Serial.println("ERROR: no memory for watching the motor load, motors stay off");
        ok = false;
    }
    answered_ = ok;
    return ok;
}

// The driver knows 32 current steps, and the library rounds down. Our values are
// what the stock firmware reads back, so a little more gives the same step.
static constexpr uint16_t ROUND_UP_mA = 5;

void HardwareTMC::configOne(TMC2209Stepper& d, const DriveTier& t) {
    d.microsteps(t.microsteps);
    d.intpol(t.interpolate);
    d.en_spreadCycle(t.spreadcycle);
    d.hstrt(TMC_HSTRT); d.hend(TMC_HEND); d.blank_time(TMC_BLANK);
    d.rms_current(t.rms_mA + ROUND_UP_mA);
    d.toff(TMC_TOFF);
}

void HardwareTMC::applyTier(const DriveTier& t) {
    configOne(drvA, t);
    configOne(drvB, t);
    microsteps_ = t.microsteps;
}

void HardwareTMC::setCurrent(uint16_t rms_mA) {
    drvA.rms_current(rms_mA + ROUND_UP_mA);
    drvB.rms_current(rms_mA + ROUND_UP_mA);
}

void HardwareTMC::release() {
    drvA.toff(0);
    drvB.toff(0);
}

void HardwareTMC::watchTask(void* p) {
    HardwareTMC& t = *static_cast<HardwareTMC*>(p);
    uint32_t seq = 0;
    int reading[2] = { -1, -1 };
    for (;;) {
        if (!t.watch_) { vTaskDelay(pdMS_TO_TICKS(5)); continue; }
        xSemaphoreTake(t.bus_, portMAX_DELAY);
        if (t.watch_) {
            // The two in turn, each passed on at once: a stop must be noticed soon.
            // One reading takes about 4 ms. Now and then a look at the fault flags;
            // they can wait, a driver protects itself against a short circuit.
            TMC2209Stepper& d = seq & 1 ? t.drvB : t.drvA;
            reading[seq & 1] = stall(d);
            seq++;
            t.load_ = (seq & 0x3FF) << 22 | (uint32_t)(reading[0] + 1) << 11 | (uint32_t)(reading[1] + 1);
            if (seq % 25 == 0) t.fault_ = t.fault_ | trouble(d);      // odd, so both drivers get their turn
        }
        xSemaphoreGive(t.bus_);          // no pause: the library waits between datagrams, and speed counts here
    }
}
void HardwareTMC::startWatch() {
    fault_ = 0;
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
