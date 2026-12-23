// SPDX-License-Identifier: MIT
// ============================================================================
//  RestAdapter.h — HTTP REST API + WebSocket event stream + static web UI
// ----------------------------------------------------------------------------
//  Turns HTTP requests into MotionCore commands and game actions and serves the
//  web page from SPIFFS. No motion or chess logic here. Contract: docs/REST.md.
// ============================================================================
#pragma once
#include "ConfigPortal.h"
#include "GameController.h"
#include "MotionCore.h"
#include "Settings.h"
#include <ESPAsyncWebServer.h>
#include <functional>

class RestAdapter {
public:
    RestAdapter(MotionCore& core, GameController& game, Settings& s, ConfigPortal& net)
        : core_(core), game_(game), settings_(s), net_(net), server_(80), ws_("/api/v1/events") {}

    void begin();     // after WiFi is up, before the tasks start
    void tick();      // from loop(): housekeeping, delayed restart

private:
    MotionCore&     core_;
    GameController& game_;
    Settings&       settings_;
    ConfigPortal&   net_;
    AsyncWebServer  server_;
    AsyncWebSocket  ws_;
    std::atomic<uint32_t> nextId_{1};
    std::atomic<uint32_t> restartAt_{0};

    using BodyFn = std::function<void(AsyncWebServerRequest*, JsonObjectConst)>;
    void post(const char* path, BodyFn fn);
    void submit(AsyncWebServerRequest* r, Command& c);

    void getStatus(AsyncWebServerRequest* r);
    void getBoard(AsyncWebServerRequest* r);
    void getConfig(AsyncWebServerRequest* r);
    void postConfig(AsyncWebServerRequest* r, JsonObjectConst b);
    void postEngine(AsyncWebServerRequest* r, JsonObjectConst b);
    void postWifi(AsyncWebServerRequest* r, JsonObjectConst b);
};
