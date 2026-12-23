// SPDX-License-Identifier: MIT
// ============================================================================
//  Memory.h: free memory that WiFi, web server and tasks can really use
// ----------------------------------------------------------------------------
//  ESP.getFreeHeap() also counts about 50 KB that can only hold program code. It
//  showed 53 KB when 2 KB were left.
// ============================================================================
#pragma once
#include <esp_heap_caps.h>

constexpr uint32_t USABLE = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
inline size_t freeMemory()    { return heap_caps_get_free_size(USABLE); }
inline size_t lowestMemory()  { return heap_caps_get_minimum_free_size(USABLE); }
inline size_t largestMemory() { return heap_caps_get_largest_free_block(USABLE); }
