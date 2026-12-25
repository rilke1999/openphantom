// SPDX-License-Identifier: MIT
// Lock.h: holds a FreeRTOS mutex until the end of the block
#pragma once
#include <Arduino.h>

struct Lock {
    explicit Lock(SemaphoreHandle_t h) : h_(h) { xSemaphoreTake(h_, portMAX_DELAY); }
    ~Lock() { xSemaphoreGive(h_); }
    Lock(const Lock&) = delete;
    Lock& operator=(const Lock&) = delete;
private:
    SemaphoreHandle_t h_;
};
