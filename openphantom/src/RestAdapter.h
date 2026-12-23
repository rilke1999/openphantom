// SPDX-License-Identifier: MIT
// ============================================================================
//  RestAdapter.h — HTTP REST API + WebSocket event stream + static web UI
// ----------------------------------------------------------------------------
//  Translates HTTP requests into MotionCore commands and serves the config UI
//  from SPIFFS. It holds no motion logic: every physical action is an enqueue()
//  onto MotionCore's command queue. See docs/OpenPhantom-Spec.md §5-6 for the
//  endpoint contract this implements.
// ============================================================================
#pragma once
#include "MotionCore.h"
#include <ESPAsyncWebServer.h>

class RestAdapter {
public:
    explicit RestAdapter(MotionCore& core) : core_(core), server_(80), ws_("/api/v1/events") {}

    // Register routes, wire the WebSocket, and start serving. Call after WiFi is up.
    void begin();

    // Push a JSON event to all connected WebSocket clients (board changes, phases).
    void broadcast(const char* json);

private:
    MotionCore&    core_;
    AsyncWebServer server_;
    AsyncWebSocket ws_;

    uint32_t nextId_ = 1;

    void handleStatus(AsyncWebServerRequest* r);
    void handleBoard(AsyncWebServerRequest* r);
    void handleSelftest(AsyncWebServerRequest* r);

    // Map a REST "speed" name ("slow"/"mid"/"fast") to the SpeedClass enum.
    static SpeedClass speedFromName(const char* n);
};
