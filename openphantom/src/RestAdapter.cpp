// SPDX-License-Identifier: MIT
#include "RestAdapter.h"
#include <ArduinoJson.h>
#include <AsyncJson.h>   // AsyncCallbackJsonWebHandler for JSON request bodies
#include <SPIFFS.h>

// Small helper: reply with a JSON object.
static void sendJson(AsyncWebServerRequest* r, int code, const JsonDocument& d) {
    String out; serializeJson(d, out);
    r->send(code, "application/json", out);
}

void RestAdapter::begin() {
    // --- WebSocket event stream (/api/v1/events) ---------------------------
    ws_.onEvent([](AsyncWebSocket*, AsyncWebSocketClient*, AwsEventType, void*, uint8_t*, size_t){});
    server_.addHandler(&ws_);

    // MotionCore pushes events (phase changes, board diffs) straight to clients.
    core_.onEvent([this](const char* json){ broadcast(json); });

    // --- State / health (GET) ---------------------------------------------
    server_.on("/api/v1/status", HTTP_GET, [this](AsyncWebServerRequest* r){ handleStatus(r); });
    server_.on("/api/v1/board",  HTTP_GET, [this](AsyncWebServerRequest* r){ handleBoard(r); });
    server_.on("/api/v1/selftest", HTTP_GET, [this](AsyncWebServerRequest* r){ handleSelftest(r); });

    // --- Motion (POST, no body needed) ------------------------------------
    server_.on("/api/v1/home", HTTP_POST, [this](AsyncWebServerRequest* r){
        Command c{}; c.type = CmdType::Home; c.id = nextId_++;
        bool q = core_.enqueue(c);
        JsonDocument d; d["ok"] = q; d["id"] = c.id; sendJson(r, q?200:503, d);
    });
    server_.on("/api/v1/stop", HTTP_POST, [this](AsyncWebServerRequest* r){
        Command c{}; c.type = CmdType::Stop; c.id = nextId_++;
        core_.enqueue(c);
        JsonDocument d; d["ok"] = true; sendJson(r, 200, d);
    });
    server_.on("/api/v1/setup", HTTP_POST, [this](AsyncWebServerRequest* r){
        Command c{}; c.type = CmdType::AutoSetup; strlcpy(c.target, "startpos", sizeof c.target);
        c.id = nextId_++; core_.enqueue(c);
        JsonDocument d; d["ok"] = true; d["id"] = c.id; sendJson(r, 200, d);
    });

    // --- Motion (POST with JSON body) -------------------------------------
    // ESPAsyncWebServer delivers bodies via an onBody/onRequestBody handler; we
    // use AsyncCallbackJsonWebHandler-style parsing inline for clarity.
    auto bodyMove = new AsyncCallbackJsonWebHandler("/api/v1/move",
        [this](AsyncWebServerRequest* r, JsonVariant& j){
            Command c{}; c.type = CmdType::MoveSquare; c.id = nextId_++;
            const char* from = j["from"] | ""; const char* to = j["to"] | "";
            c.speed = speedFromName(j["speed"] | "mid");
            if (!kinematics::parseAlgebraic(from, c.fromFile, c.fromRank) ||
                !kinematics::parseAlgebraic(to,   c.toFile,   c.toRank)) {
                JsonDocument d; d["error"]="bad square"; d["code"]=400;
                sendJson(r, 400, d); return;
            }
            bool q = core_.enqueue(c);
            JsonDocument d; d["ok"]=q; d["id"]=c.id; d["from"]=from; d["to"]=to;
            sendJson(r, q?200:503, d);
        });
    server_.addHandler(bodyMove);

    auto bodyGoto = new AsyncCallbackJsonWebHandler("/api/v1/goto",
        [this](AsyncWebServerRequest* r, JsonVariant& j){
            Command c{}; c.type = CmdType::GotoXY; c.id = nextId_++;
            c.x = j["x"] | 0.0f; c.y = j["y"] | 0.0f;
            c.speed = speedFromName(j["speed"] | "mid");
            bool q = core_.enqueue(c);
            JsonDocument d; d["ok"]=q; d["id"]=c.id; sendJson(r, q?200:503, d);
        });
    server_.addHandler(bodyGoto);

    auto bodyMagnet = new AsyncCallbackJsonWebHandler("/api/v1/magnet",
        [this](AsyncWebServerRequest* r, JsonVariant& j){
            Command c{}; c.type = CmdType::Magnet; c.id = nextId_++;
            c.magnetOn = j["on"] | false; c.magnetPower = j["power"] | 100;
            core_.enqueue(c);
            JsonDocument d; d["ok"]=true; sendJson(r, 200, d);
        });
    server_.addHandler(bodyMagnet);

    auto bodySpeed = new AsyncCallbackJsonWebHandler("/api/v1/speed",
        [this](AsyncWebServerRequest* r, JsonVariant& j){
            Command c{}; c.type = CmdType::SetSpeed; c.id = nextId_++;
            c.speed = speedFromName(j["class"] | "mid");
            core_.enqueue(c);
            JsonDocument d; d["ok"]=true; sendJson(r, 200, d);
        });
    server_.addHandler(bodySpeed);

    // --- Static web UI (served from SPIFFS: data/index.html) --------------
    server_.serveStatic("/", SPIFFS, "/").setDefaultFile("index.html");

    server_.begin();
}

// Map a speed-class name to the enum; defaults to MID on anything unexpected.
SpeedClass RestAdapter::speedFromName(const char* n) {
    if (!n) return SPEED_MID;
    if (!strcmp(n, "slow")) return SPEED_SLOW;
    if (!strcmp(n, "fast")) return SPEED_FAST;
    return SPEED_MID;
}

void RestAdapter::handleStatus(AsyncWebServerRequest* r) {
    MotionState s = core_.state();
    JsonDocument d;
    d["firmware"]  = OPENPHANTOM_VERSION;
    d["state"]     = s.phase;
    d["homed"]     = s.homed;
    d["busy"]      = s.busy;
    d["battery_pct"] = s.batteryPct;
    d["queue_len"] = 0;   // (expose real queue depth if useful)
    sendJson(r, 200, d);
}

void RestAdapter::handleBoard(AsyncWebServerRequest* r) {
    Matrix m = core_.board();
    JsonDocument d;
    JsonArray mat = d["matrix"].to<JsonArray>();
    for (int rr = 0; rr < BOARD_N; rr++) {
        JsonArray row = mat.add<JsonArray>();
        for (int ff = 0; ff < BOARD_N; ff++) row.add(m.cell[rr][ff] ? 1 : 0);
    }
    d["pieces_detected"] = m.count();
    sendJson(r, 200, d);
}

void RestAdapter::handleSelftest(AsyncWebServerRequest* r) {
    // Lightweight, non-destructive summary. A full self-test that moves the
    // carriage should be a POST that enqueues onto MotionCore; this GET reports
    // what can be read without moving.
    Matrix m = core_.board();
    int pc; bool ok = Sensors::looksHealthy(m, pc);
    JsonDocument d;
    d["sensors_ok"] = ok;
    d["pieces_detected"] = pc;
    sendJson(r, 200, d);
}

void RestAdapter::broadcast(const char* json) {
    ws_.textAll(json);
}
