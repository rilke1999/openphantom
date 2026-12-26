// SPDX-License-Identifier: MIT
// ============================================================================
//  RestAdapter.h — HTTP REST API + WebSocket event stream + static web UI
// ----------------------------------------------------------------------------
//  Turns HTTP requests into MotionCore commands and game actions and serves the
//  web page (data/index.html, built in). No motion or chess logic here. Contract: docs/REST.md.
// ============================================================================
#pragma once
#include "ConfigPortal.h"
#include "GameController.h"
#include "Lease.h"
#include "LowPoint.h"
#include "Login.h"
#include "MotionCore.h"
#include "Settings.h"
#include <ESPAsyncWebServer.h>
#include <functional>

class RestAdapter {
public:
    RestAdapter(MotionCore& core, GameController& game, Settings& s, ConfigPortal& net)
        : core_(core), game_(game), settings_(s), net_(net), login_(net), server_(80), ws_(Login::EVENTS) {}

    void begin();     // after WiFi is up, before the tasks start
    void tick();      // from loop(): housekeeping, delayed restart

private:
    MotionCore&     core_;
    GameController& game_;
    Settings&       settings_;
    ConfigPortal&   net_;
    Login           login_;
    AsyncWebServer  server_;
    AsyncWebSocket  ws_;
    std::atomic<uint32_t> nextId_{1};
    uint32_t        aliveAt_ = 0;
    std::atomic<uint32_t> restartAt_{0};
    std::atomic<bool> eraseFirst_{false};
    std::atomic<int>  pages_{0};           // being sent now, PGN files included
    std::atomic<int>  requests_{0};        // being answered now, the event streams left out

    LowPoint          low_;                // asked and noted by two tasks
    char              lastPath_[40] = "";
    SemaphoreHandle_t lowLock_ = xSemaphoreCreateMutex();
    void noteLow(const char* path = nullptr);

    // Who has the board: asked by the web server's task, runs out in loop()
    Lease             lease_;
    SemaphoreHandle_t leaseLock_ = xSemaphoreCreateMutex();
    void postLease(AsyncWebServerRequest* r, JsonObjectConst b);
    bool mayCommand(AsyncWebServerRequest* r, const char* token);      // else it has been answered
    void leaseJson(JsonDocument& d);
    void leaseHeld(JsonDocument& d, uint32_t now);     // the refusal; holds leaseLock_
    void leaseEvent(const char* state, const char* holder);

    using BodyFn = std::function<void(AsyncWebServerRequest*, JsonObjectConst)>;
    enum class For : uint8_t { Holder, All };          // All: even while somebody else has the board
    void post(const char* path, BodyFn fn, size_t most = 2048, For whom = For::Holder);
    void submit(AsyncWebServerRequest* r, Command& c);

    void getStatus(AsyncWebServerRequest* r);
    void getBoard(AsyncWebServerRequest* r);
    void getConfig(AsyncWebServerRequest* r);
    void getGames(AsyncWebServerRequest* r);
    void postTime(AsyncWebServerRequest* r, JsonObjectConst b);
    void postConfig(AsyncWebServerRequest* r, JsonObjectConst b);
    void postRadio(AsyncWebServerRequest* r, JsonObjectConst b);
    void postShow(AsyncWebServerRequest* r, JsonObjectConst b);
    void postEngine(AsyncWebServerRequest* r, JsonObjectConst b);
    void postWifi(AsyncWebServerRequest* r, JsonObjectConst b);
    void postPassword(AsyncWebServerRequest* r, JsonObjectConst b);
    void postReset(AsyncWebServerRequest* r, JsonObjectConst b);
    void restartSoon(AsyncWebServerRequest* r, uint32_t ms = 1500);
    bool tooMany(AsyncWebServerRequest* r, int most);
    bool foreignName(const String& host) const;
};
