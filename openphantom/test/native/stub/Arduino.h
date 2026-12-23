// SPDX-License-Identifier: MIT
// Just enough of Arduino and FreeRTOS for src/GameArchive.cpp on a desktop, in one thread.
#pragma once
#include <deque>
#include <memory>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct Console { void println(const char*) {} template <class... A> void printf(const char*, A...) {} };
inline Console Serial;

#define pdTRUE 1
#define portMAX_DELAY UINT32_MAX
inline int held = 0;                              // taking a lock twice would block for ever
using SemaphoreHandle_t = int;
inline int  xSemaphoreCreateMutex() { return 0; }
inline void xSemaphoreTake(int, uint32_t) { if (held++) { puts("DEADLOCK"); abort(); } }
inline void xSemaphoreGive(int) { held--; }

struct Queue { size_t size; std::deque<void*> items; ~Queue() { for (void* p : items) free(p); } };
using QueueHandle_t = std::shared_ptr<Queue>;
inline QueueHandle_t xQueueCreate(size_t n, size_t) { return std::make_shared<Queue>(Queue{ n, {} }); }
template <class T> int xQueueSend(const QueueHandle_t& q, T** p, int) { if (q->items.size() >= q->size) return 0; q->items.push_back(*p); return 1; }
template <class T> int xQueueReceive(const QueueHandle_t& q, T** p, int) { if (q->items.empty()) return 0; *p = static_cast<T*>(q->items.front()); q->items.pop_front(); return 1; }
