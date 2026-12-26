// SPDX-License-Identifier: MIT
#include "RestAdapter.h"
#include "BoardPins.h"
#include "Lock.h"
#include "Magnets.h"
#include "Memory.h"
#include <AsyncJson.h>
#include <WebResponseImpl.h>
#include <WiFi.h>
#include <page_gz.h>
#include <sys/time.h>

// Below this, no more pages and queries: running out of memory restarts the board.
static constexpr size_t LOW_MEMORY = 28 * 1024;
static constexpr size_t LOW_BLOCK  = 8 * 1024;  // the largest piece: a reply needs up to 4 KB in one
static constexpr size_t EACH_REPLY = 2 * 1024;  // more for each one that is still being answered: its memory may not be taken yet
static constexpr int    MAX_PAGES  = 3;         // sent at the same time
static constexpr uint32_t ALIVE_MS = 5000;      // between two signs of life; later while the motors run

// An answer in JSON, straight from a buffer of its own size into the network's queue. The library's own responses take
// another 2.9 KB for as long as each one is sent, however short it is.
class JsonResponse : public AsyncWebServerResponse {
public:
    JsonResponse(int code, const JsonDocument& d) {
        const size_t n = measureJson(d);
        text_.reset(new (std::nothrow) char[n + 1]);
        if (text_) serializeJson(d, text_.get(), n + 1);
        _code = code; _contentType = "application/json"; _contentLength = n;
        addHeader("Connection", "close");                // or the other side would send its next request into a closed line
    }
    bool _sourceValid() const override { return (bool)text_; }
    void _respond(AsyncWebServerRequest* r) override {
        _assembleHead(head_, r->version());
        _state = RESPONSE_HEADERS;
        _ack(r, 0, 0);
    }
    // Called again whenever the other side has confirmed something, until all is queued. The queue has its own copy
    size_t _ack(AsyncWebServerRequest* r, size_t len, uint32_t) override {
        _ackedLength += len;
        AsyncClient* c = r->client();
        size_t queued = 0;
        if (_state == RESPONSE_HEADERS) {
            const size_t n = c->add(head_.c_str() + headSent_, head_.length() - headSent_);
            headSent_ += n; queued += n;
            if (headSent_ == head_.length()) { head_ = String(); _state = RESPONSE_CONTENT; }
        }
        if (_state == RESPONSE_CONTENT) {
            const size_t n = c->add(text_.get() + _sentLength, _contentLength - _sentLength);
            _sentLength += n; queued += n;
            if (_sentLength == _contentLength) { text_.reset(); _state = RESPONSE_END; }
        }
        _writtenLength += queued;
        if (queued) c->send();
        return queued;
    }
private:
    std::unique_ptr<char[]> text_;
    String head_;
    size_t headSent_ = 0;
};
static void reply(AsyncWebServerRequest* r, int code, const JsonDocument& d) { r->send(new JsonResponse(code, d)); }
static void replyOk(AsyncWebServerRequest* r) { JsonDocument d; d["ok"] = true; reply(r, 200, d); }
static void replyError(AsyncWebServerRequest* r, int code, const char* error, const char* detail = nullptr) {
    JsonDocument d; d["error"] = error; d["code"] = code;
    if (detail) d["detail"] = detail;
    reply(r, code, d);
}
// "ply" in a request: how many half-moves the client believes have been made. at = -1 without it
static bool halfMove(AsyncWebServerRequest* r, JsonVariantConst v, int& at) {
    at = v.isNull() ? -1 : v.is<int>() ? v.as<int>() : -2;
    if (at < 0 && !v.isNull()) { replyError(r, 400, "out_of_range", "ply"); return false; }
    return true;
}
static void refuse(AsyncWebServerRequest* r, const char* error, int ply) {
    if (strcmp(error, "stale_move")) { replyError(r, strcmp(error, "bad_move") ? 409 : 400, error); return; }
    JsonDocument d; d["error"] = error; d["code"] = 409; d["ply"] = ply;
    reply(r, 409, d);
}
// The page, sent straight from the program memory. The library's own responses copy it to
// a buffer and from there into the network's queue: 9 KB for each browser that loads it.
class PageResponse : public AsyncWebServerResponse {
public:
    PageResponse(const uint8_t* data, size_t size) : data_(reinterpret_cast<const char*>(data)) {
        _code = 200; _contentType = "text/html"; _contentLength = size;
        addHeader("Connection", "close");
        addHeader("Content-Encoding", "gzip");
        addHeader("Cache-Control", "no-cache");         // a new firmware may bring a new page
    }
    bool _sourceValid() const override { return true; }
    void _respond(AsyncWebServerRequest* r) override {
        _assembleHead(head_, r->version());
        _state = RESPONSE_HEADERS;
        _ack(r, 0, 0);
    }
    // Called again whenever the other side has confirmed something, until all is queued.
    size_t _ack(AsyncWebServerRequest* r, size_t len, uint32_t) override {
        _ackedLength += len;
        AsyncClient* c = r->client();
        size_t queued = 0;
        if (_state == RESPONSE_HEADERS) {
            const size_t n = c->add(head_.c_str() + headSent_, head_.length() - headSent_);
            headSent_ += n; queued += n;
            if (headSent_ == head_.length()) { head_ = String(); _state = RESPONSE_CONTENT; }
        }
        // Two packets under way are enough: everything the network takes would be 6 to 8 KB for each browser
        const size_t most = 2 * c->getMss(), waiting = _writtenLength + queued - min(_ackedLength, _writtenLength + queued);
        if (_state == RESPONSE_CONTENT && waiting < most) {
            const size_t n = c->add(data_ + _sentLength, min(_contentLength - _sentLength, most - waiting), 0);     // 0: do not copy
            _sentLength += n; queued += n;
            if (_sentLength == _contentLength) _state = RESPONSE_END;
        }
        _writtenLength += queued;
        if (queued) c->send();
        return queued;
    }
private:
    const char* data_;
    String      head_;
    size_t      headSent_ = 0;
};
// One game, or all kept ones from the oldest on, written as they are sent.
class PgnResponse : public AsyncAbstractResponse {
public:
    PgnResponse(RecordPtr first, GameArchive* more, const String& name, bool chunked) : game_(std::move(first)), text_(*game_), more_(more) {
        _code = 200; _contentType = "application/x-chess-pgn";
        _sendContentLength = false; _chunked = chunked;            // else the end of the connection is the end
        addHeader("Content-Disposition", (String("attachment; filename=\"openphantom-") + name + ".pgn\"").c_str());
        addHeader("Cache-Control", "no-store");
    }
    bool _sourceValid() const override { return true; }
    size_t _fillBuffer(uint8_t* out, size_t max) override {
        // Working out the notation takes time, and this task goes before the one that reads the motor
        // load. A small piece and a pause each time, or a move under way stops for want of readings.
        vTaskDelay(pdMS_TO_TICKS(PAUSE_MS));
        for (;;) {
            const size_t n = text_.fill(reinterpret_cast<char*>(out), min(max, PIECE));
            if (n || !more_) return n;
            if (!more_->next(*game_)) return 0;                    // without new memory: a file cut short would look complete
            text_ = pgn::Writer(*game_);
        }
    }
private:
    static constexpr size_t PIECE = 512, PAUSE_MS = 5;
    RecordPtr    game_;
    pgn::Writer  text_;
    GameArchive* more_;
};
// Too much at once: a browser tries again by itself.
static void replyBusy(AsyncWebServerRequest* r) {
    if (r->url().startsWith("/api/")) { replyError(r, 503, "busy"); return; }
    r->send(503, "text/html", "<meta http-equiv=refresh content=1>The board is busy, one moment");
}
// A name or a number from 1 to 5; nothing at all: 0, the one in the settings.
static bool speedOf(JsonVariantConst v, SpeedClass& s) {
    s = 0;
    if (v.isNull()) return true;
    for (int i = SPEED_MIN; i <= SPEED_MAX; i++)
        if (v.is<const char*>() ? !strcmp(v.as<const char*>(), SPEEDS[i].name) : v.as<int>() == i) { s = i; return true; }
    return false;
}

// A phone that has just joined the setup network asks some server on the internet
// whether it gets through. Our name server sends it here, and a redirect tells it
// that there is a page to show.
bool RestAdapter::foreignName(const String& host) const {
    String h = host.substring(0, host.indexOf(':') < 0 ? host.length() : host.indexOf(':'));
    h.toLowerCase();
    bool name = false;
    for (char c : h) name |= isalpha((unsigned char)c) != 0;
    String own = net_.hostname(); own.toLowerCase();
    return name && h != "localhost" && h != own && h != own + ".local";
}

// The workbench (docs/WORKBENCH.md) is a page from another address. A browser lets it use this API only if
// we say so, and we say so to nobody else: any page on the internet could move the pieces otherwise.
static const String& workbench(AsyncWebServerRequest* r) {
    static const String none;
    const String& from = r->header("Origin");
    return from == WORKBENCH_ORIGIN || from.startsWith("http://localhost:") || from.startsWith("http://127.0.0.1:") ? from : none;
}
static void shareWith(AsyncWebServerRequest* r) {
    const String& from = workbench(r);
    if (!from.length()) return;
    if (r->method() == HTTP_OPTIONS) {                            // the browser's question before a POST
        AsyncWebServerResponse* yes = r->beginResponse(204);
        yes->addHeader("Access-Control-Allow-Methods", "GET, POST");
        yes->addHeader("Access-Control-Allow-Headers", "Content-Type");
        yes->addHeader("Access-Control-Allow-Private-Network", "true");
        yes->addHeader("Access-Control-Max-Age", "600");
        r->send(yes);
    }
    AsyncWebServerResponse* a = r->getResponse();
    if (!a) return;
    a->addHeader("Access-Control-Allow-Origin", from.c_str());
    a->addHeader("Vary", "Origin");
}

// Register a POST handler with a JSON object as body. Requiring the JSON content
// type also keeps other web sites from sending commands through the browser.
void RestAdapter::post(const char* path, BodyFn fn, size_t most, For whom) {
    auto* h = new AsyncCallbackJsonWebHandler(path, [this, fn, whom](AsyncWebServerRequest* r, JsonVariant& j) {
        if (!j.is<JsonObject>()) { replyError(r, 400, "body_must_be_an_object"); return; }
        if (whom == For::Holder) {
            if (!mayCommand(r, j["lease"].as<const char*>())) return;
            j.remove("lease");                         // nobody behind this knows it
        }
        fn(r, j.as<JsonObjectConst>());
    });
    h->setMethod(HTTP_POST);
    h->setMaxContentLength(most);
    server_.addHandler(h);
}

// ---------------------------------------------------------------------------
// The lease: one client plays, the others watch (Lease.h)
// ---------------------------------------------------------------------------
bool RestAdapter::mayCommand(AsyncWebServerRequest* r, const char* token) {
    if (r->client()->remoteIP() == IPAddress(127, 0, 0, 1)) return true;       // the USB console: that person sits at the board
    JsonDocument d;
    {
        Lock l(leaseLock_);
        const uint32_t now = millis();
        if (lease_.lets(token, now)) return true;
        leaseHeld(d, now);
    }
    reply(r, 409, d);
    return false;
}
void RestAdapter::leaseHeld(JsonDocument& d, uint32_t now) {
    d.clear();
    d["error"] = "lease_held"; d["code"] = 409;
    d["holder"] = String(lease_.name()); d["expires_in_s"] = lease_.left(now);
}

void RestAdapter::leaseJson(JsonDocument& d) {
    Lock l(leaseLock_);
    const uint32_t now = millis();
    if (!lease_.held(now)) { d["lease"] = nullptr; return; }
    d["lease"]["holder"] = String(lease_.name()); d["lease"]["expires_in_s"] = lease_.left(now);
}

void RestAdapter::leaseEvent(const char* state, const char* holder) {
    JsonDocument d; d["type"] = "lease"; d["state"] = state; d["holder"] = holder;
    char buf[200]; serializeJson(d, buf); ws_.textAll(buf);
}

// {name, ttl_s?, take?} takes the board, {lease, name, ttl_s?} keeps it, {lease, release: true} gives it back.
void RestAdapter::postLease(AsyncWebServerRequest* r, JsonObjectConst b) {
    const char* token = b["lease"].as<const char*>();
    const int seconds = b["ttl_s"].isNull() ? Lease::USUAL_S : b["ttl_s"] | 0;
    if (seconds < Lease::MIN_S || seconds > Lease::MAX_S) { replyError(r, 400, "out_of_range", "ttl_s"); return; }
    char fresh[Lease::TOKEN + 1]; snprintf(fresh, sizeof fresh, "%08lx%08lx", (unsigned long)esp_random(), (unsigned long)esp_random());
    const bool release = b["release"] | false;
    const char* event = nullptr;
    int code = 200;
    char holder[Lease::NAME + 1] = "";
    JsonDocument d; d["ok"] = true;
    {
        Lock l(leaseLock_);
        const uint32_t now = millis();
        if (release) {
            if (lease_.held(now)) event = "released";
            if (!lease_.release(token, now)) code = 409;
        } else switch (lease_.ask(b["name"].as<const char*>(), token, b["take"] | false, seconds, now, fresh)) {
            case Lease::Got::Taken:     event = "taken"; break;
            case Lease::Got::TakenOver: event = "taken_over"; break;
            case Lease::Got::Renewed:   break;          // nothing new for those who watch
            case Lease::Got::Held:      code = 409; break;
            case Lease::Got::NoName:    code = 400; break;
        }
        strlcpy(holder, lease_.name(), sizeof holder);
        if (code == 409) leaseHeld(d, now);
        else if (!release) { d["lease"] = String(lease_.token()); d["holder"] = String(holder); d["ttl_s"] = lease_.seconds(); }
    }
    if (code == 400) { replyError(r, 400, "bad_name"); return; }
    if (code == 200 && event) leaseEvent(event, holder);
    reply(r, code, d);
}

void RestAdapter::submit(AsyncWebServerRequest* r, Command& c) {
    c.id = nextId_++;
#if OPENPHANTOM_SAFE_MODE
    if (c.type != CmdType::SetSpeed && c.type != CmdType::Stop) { replyError(r, 409, "safe_mode", "firmware built read-only"); return; }
#endif
    if (!core_.enqueue(c)) { replyError(r, 503, "queue_full"); return; }
    JsonDocument d; d["ok"] = true; d["id"] = c.id;
    reply(r, 202, d);        // the result follows as a "motion" event with this id
}

void RestAdapter::begin() {
    // Before anything else is looked at: page, API and event stream alike
    login_.begin();
    server_.addMiddleware([this](AsyncWebServerRequest* r, ArMiddlewareNext next) {
        // The event stream is no request that ends: it is counted as a viewer
        if (strcmp(r->url().c_str(), Login::EVENTS)) { requests_++; r->onDisconnect([this]() { requests_--; }); }
        // Commands always pass, so that "stop" works.
        if (r->method() == HTTP_OPTIONS && workbench(r).length()) {}               // shareWith() answers
        else if (r->method() == HTTP_GET && (freeMemory() < LOW_MEMORY + EACH_REPLY * max(0, requests_.load() - 1) || largestMemory() < LOW_BLOCK)) replyBusy(r);
        else if (net_.isAccessPoint() && foreignName(r->host())) r->redirect(String("http://") + WiFi.softAPIP().toString() + "/");
        // The USB console asks from the inside. Whoever holds the cable can erase the password anyway.
        else if (r->client()->remoteIP() == IPAddress(127, 0, 0, 1) || login_.allowed(r)) next();
        else login_.refuse(r);
        shareWith(r);
        noteLow(r->url().c_str());
    });
    server_.addHandler(&ws_);
    core_.onEvent([this](const char* json) { ws_.textAll(json); });

    server_.on("/api/v1/status", HTTP_GET, [this](AsyncWebServerRequest* r) { getStatus(r); });
    server_.on("/api/v1/board",  HTTP_GET, [this](AsyncWebServerRequest* r) { getBoard(r); });
    server_.on("/api/v1/config", HTTP_GET, [this](AsyncWebServerRequest* r) { getConfig(r); });
    server_.on("/api/v1/game/moves", HTTP_GET, [this](AsyncWebServerRequest* r) {      // before "/game", which would take it
        JsonDocument d; game_.movesJson(d.to<JsonObject>());
        if (d["error"].is<const char*>()) replyError(r, 503, "busy"); else reply(r, 200, d);
    });
    server_.on("/api/v1/game/review", HTTP_GET, [this](AsyncWebServerRequest* r) { JsonDocument d; game_.reviewJson(d.to<JsonObject>()); reply(r, 200, d); });
    server_.on("/api/v1/game",   HTTP_GET, [this](AsyncWebServerRequest* r) { JsonDocument d; game_.gameJson(d.to<JsonObject>()); leaseJson(d); reply(r, 200, d); });
    server_.on("/api/v1/games",  HTTP_GET, [this](AsyncWebServerRequest* r) { getGames(r); });      // and all below it
    server_.on("/api/v1/engine", HTTP_GET, [this](AsyncWebServerRequest* r) {
        JsonDocument d; JsonObject o = d.to<JsonObject>(); game_.engineJson(o);
        o["enabled"] = settings_.get(Set::EngineOn) != 0;
        o["side"] = settings_.get(Set::EngineSide) ? "black" : "white";
        o["max_millis"] = settings_.get(Set::EngineMillis);
        reply(r, 200, d);
    });
    server_.on("/api/v1/show", HTTP_GET, [this](AsyncWebServerRequest* r) { JsonDocument d; game_.showJson(d.to<JsonObject>()); reply(r, 200, d); });
    server_.on("/api/v1/selftest", HTTP_GET, [this](AsyncWebServerRequest* r) {
        // Only what can be told without moving anything.
        int pieces; const bool ok = Sensors::looksHealthy(core_.board(), pieces);
        JsonDocument d; d["sensors_ok"] = ok; d["pieces_detected"] = pieces; d["drivers_answered"] = core_.driversAnswered();
        reply(r, 200, d);
    });

    server_.on("/api/v1/ticket", HTTP_GET, [this](AsyncWebServerRequest* r) { JsonDocument d; d["ticket"] = login_.ticket(); reply(r, 200, d); });

    server_.on("/api/v1/networks", HTTP_GET, [this](AsyncWebServerRequest* r) {
        JsonDocument d; d["searching"] = net_.searching();
        JsonArray a = d["networks"].to<JsonArray>();
        for (const auto& n : net_.networks()) { JsonObject o = a.add<JsonObject>(); o["ssid"] = n.ssid; o["signal"] = n.signal; o["open"] = n.open; }
        reply(r, 200, d);
    });
    post("/api/v1/networks", [this](AsyncWebServerRequest* r, JsonObjectConst) { net_.search(); replyOk(r); }, 2048, For::All);

    // Motion
    post("/api/v1/home",      [this](AsyncWebServerRequest* r, JsonObjectConst) { game_.wake(); Command c{}; c.type = CmdType::Home; submit(r, c); });
    post("/api/v1/centre", [this](AsyncWebServerRequest* r, JsonObjectConst) { Command c = game_.centring(); submit(r, c); });
    post("/api/v1/stop",      [this](AsyncWebServerRequest* r, JsonObjectConst) { game_.pause(); Command c{}; c.type = CmdType::Stop; submit(r, c); }, 2048, For::All);      // whoever sees a hand under the carriage
    post("/api/v1/setup",     [this](AsyncWebServerRequest* r, JsonObjectConst b) {
        Command c{}; c.type = CmdType::AutoSetup;
        const char* t = b["target"] | "startpos";
        chess::Board check;
        if (strlen(t) >= sizeof c.target || (strcmp(t, "startpos") && !check.setFen(t))) { replyError(r, 400, "bad_fen"); return; }
        if (!strcmp(t, "startpos") && game_.setUpStart()) { replyOk(r); return; }      // it knows the pieces
        strlcpy(c.target, t, sizeof c.target);
        submit(r, c);
    });
    post("/api/v1/move",      [this](AsyncWebServerRequest* r, JsonObjectConst b) {
        Command c{}; c.type = CmdType::MoveSquare;
        int ff, fr, tf, tr;
        if (!parsePlace(b["from"] | "", ff, fr) || !parsePlace(b["to"] | "", tf, tr)) { replyError(r, 400, "bad_square"); return; }
        if (!speedOf(b["speed"], c.speed)) { replyError(r, 400, "bad_speed"); return; }
        c.fromFile = ff; c.fromRank = fr; c.toFile = tf; c.toRank = tr;
        submit(r, c);
    });
    post("/api/v1/goto",      [this](AsyncWebServerRequest* r, JsonObjectConst b) {
        Command c{}; c.type = CmdType::GotoXY; c.x = b["x"] | -1.0f; c.y = b["y"] | -1.0f;
        // As far as the carriage goes
        if (!(fabsf(magnets::mm(c.x)) <= CARRIAGE_X_MM && fabsf(magnets::mm(c.y)) <= CARRIAGE_Y_MM)) { replyError(r, 400, "out_of_range"); return; }
        if (!speedOf(b["speed"], c.speed)) { replyError(r, 400, "bad_speed"); return; }
        submit(r, c);
    });
    post("/api/v1/magnet",    [this](AsyncWebServerRequest* r, JsonObjectConst b) { Command c{}; c.type = CmdType::Magnet; c.magnet = (b["on"] | false) ? constrain(b["magnet"] | 1, 1, 4) : 0; submit(r, c); });
    post("/api/v1/speed",     [this](AsyncWebServerRequest* r, JsonObjectConst b) {
        Command c{}; c.type = CmdType::SetSpeed;
        if (!speedOf(b["speed"], c.speed) || !c.speed) { replyError(r, 400, "bad_speed"); return; }
        submit(r, c);
    });

    // Settings, network, login
    post("/api/v1/password", [this](AsyncWebServerRequest* r, JsonObjectConst b) { postPassword(r, b); });
    post("/api/v1/reset",    [this](AsyncWebServerRequest* r, JsonObjectConst b) { postReset(r, b); });
    post("/api/v1/config", [this](AsyncWebServerRequest* r, JsonObjectConst b) { postConfig(r, b); });
    post("/api/v1/radio",  [this](AsyncWebServerRequest* r, JsonObjectConst b) { postRadio(r, b); });
    post("/api/v1/wifi",   [this](AsyncWebServerRequest* r, JsonObjectConst b) { postWifi(r, b); });

    post("/api/v1/time",   [this](AsyncWebServerRequest* r, JsonObjectConst b) { postTime(r, b); }, 2048, For::All);

    post("/api/v1/lease",  [this](AsyncWebServerRequest* r, JsonObjectConst b) { postLease(r, b); }, 2048, For::All);

    // Game and engine
    post("/api/v1/game/new", [this](AsyncWebServerRequest* r, JsonObjectConst b) {
        const char* e = game_.newGame(b["fen"].as<const char*>(), b["clock"].as<const char*>(), b["tidy"] | true,
                                      b["online"] | false ? pgn::Record::ONLINE : b["practice"] | false ? pgn::Record::PRACTICE : 0);
        if (e) { replyError(r, 400, e); return; }
        game_.players(b["white"].as<const char*>(), b["black"].as<const char*>());
        replyOk(r);
    });
    post("/api/v1/game/resign", [this](AsyncWebServerRequest* r, JsonObjectConst b) {
        const char* s = b["side"] | "";
        const char* e = game_.resign(!strcmp(s, "white") ? 0 : !strcmp(s, "black") ? 1 : -1);
        if (e) replyError(r, 409, e); else replyOk(r);
    });
    post("/api/v1/game/finish", [this](AsyncWebServerRequest* r, JsonObjectConst b) {
        const char* e = game_.finish(b["result"] | "", b["winner"] | "");
        if (e) replyError(r, !strcmp(e, "bad_result") || !strcmp(e, "bad_winner") ? 400 : 409, e); else replyOk(r);
    });
    post("/api/v1/game/players", [this](AsyncWebServerRequest* r, JsonObjectConst b) { game_.players(b["white"].as<const char*>(), b["black"].as<const char*>()); replyOk(r); });
    post("/api/v1/game/play_on", [this](AsyncWebServerRequest* r, JsonObjectConst) { game_.playOn(); replyOk(r); });
    post("/api/v1/game/draw", [this](AsyncWebServerRequest* r, JsonObjectConst) { const char* e = game_.draw(); if (e) replyError(r, 409, e); else replyOk(r); });
    post("/api/v1/game/review", [this](AsyncWebServerRequest* r, JsonObjectConst b) {
        if (!b["game"].isNull() && !b["game"].is<uint32_t>()) { replyError(r, 400, "bad_id"); return; }
        const char* e = game_.review(b["game"] | 0u);
        if (e) replyError(r, !strcmp(e, "not_found") ? 404 : 409, e); else replyOk(r);
    });
    post("/api/v1/game/hint", [this](AsyncWebServerRequest* r, JsonObjectConst) { const char* e = game_.hint(); if (e) replyError(r, 409, e); else replyOk(r); });
    post("/api/v1/game/takeback", [this](AsyncWebServerRequest* r, JsonObjectConst b) {
        const int n = b["moves"] | 0;
        if (n < 0 || (!b["moves"].isNull() && n < 1)) { replyError(r, 400, "out_of_range", "moves"); return; }
        int at;
        if (!halfMove(r, b["ply"], at)) return;
        const char* e = game_.takeback(n, b["tidy"] | true, at);
        if (e) refuse(r, e, game_.ply()); else replyOk(r);
    });
    // A game to be replayed: before "/show", whose handler would take everything below it
    post("/api/v1/show/pgn", [this](AsyncWebServerRequest* r, JsonObjectConst b) {
        String where;
        const char* e = game_.load(b["pgn"] | "", where);
        if (e) replyError(r, !strcmp(e, "bad_pgn") ? 400 : 409, e, where.length() ? where.c_str() : nullptr); else replyOk(r);
    }, 8192);
    post("/api/v1/show",   [this](AsyncWebServerRequest* r, JsonObjectConst b) { postShow(r, b); });
    post("/api/v1/sound",  [this](AsyncWebServerRequest* r, JsonObjectConst b) {
        static const char* const KINDS[] = { "wrong_move", "time_up", "check", "mate", "blunder" };        // enum Sound::Kind
        const char* k = b["sound"] | "";
        for (int i = 0; i < 5; i++) if (!strcmp(k, KINDS[i])) { game_.sound().play((Sound::Kind)i); replyOk(r); return; }
        replyError(r, 400, "bad_sound");
    });
    post("/api/v1/restart", [this](AsyncWebServerRequest* r, JsonObjectConst) { if (core_.state().busy) replyError(r, 409, "busy"); else restartSoon(r); });
    post("/api/v1/sensor_test", [this](AsyncWebServerRequest* r, JsonObjectConst b) {
        const bool on = b["on"] | false;
        game_.sensorTest(on);
        if (!on) game_.wake();
        replyOk(r);
    });
    post("/api/v1/game/change_sides", [this](AsyncWebServerRequest* r, JsonObjectConst) {
        const char* e = game_.changeSides();
        if (e) replyError(r, 409, e); else replyOk(r);
    });
    post("/api/v1/game/move", [this](AsyncWebServerRequest* r, JsonObjectConst b) {
        GameController::Played done;
        int at;
        if (!halfMove(r, b["ply"], at)) return;
        const char* e = game_.play(b["move"] | "", b["physical"] | true, at, done);
        if (e) { refuse(r, e, done.ply); return; }
        JsonDocument d; d["ok"] = true; d["ply"] = done.ply;
        if (done.repeated) d["repeated"] = true;
        if (done.id) d["id"] = done.id;
        reply(r, 200, d);
    });
    post("/api/v1/engine", [this](AsyncWebServerRequest* r, JsonObjectConst b) { postEngine(r, b); });

    auto page = [this](AsyncWebServerRequest* r) {
        if (tooMany(r, MAX_PAGES)) return;
        r->send(new PageResponse(PAGE_GZ, sizeof PAGE_GZ));
    };
    server_.on("/", HTTP_GET, page);
    server_.on("/index.html", HTTP_GET, page);
    server_.onNotFound([](AsyncWebServerRequest* r) { replyError(r, 404, "not_found"); });
    server_.begin();
}

// Counts what is long to send; true if this one has been turned away.
bool RestAdapter::tooMany(AsyncWebServerRequest* r, int most) {
    if (pages_ >= most) { replyBusy(r); return true; }
    pages_++;
    r->onDisconnect([this]() { pages_--; requests_--; });     // takes the place of the one in begin()
    return false;
}

// Free memory has a new low: what is going on?
void RestAdapter::noteLow(const char* path) {
    const uint32_t lowest = lowestMemory();
    const MotionState s = core_.state();
    Lock l(lowLock_);
    if (path) strlcpy(lastPath_, path, sizeof lastPath_);
    if (lowest < low_.bytes)
        low_.note({ lowest, (uint32_t)largestMemory(), (uint32_t)millis(), s.phase, game_.thinking(),
                    (uint8_t)ws_.count(), (uint8_t)max(0, requests_.load()), lastPath_ });
}

void RestAdapter::tick() {
    noteLow();
    ws_.cleanupClients(4);
    // A sign of life, so that a page notices when the board has gone
    if (millis() - aliveAt_ >= ALIVE_MS) {
        aliveAt_ = millis();
        // With the half-move, so that a client notices when it has missed one
        if (ws_.count()) { char buf[64]; snprintf(buf, sizeof buf, "{\"type\":\"alive\",\"ply\":%d,\"at_ms\":%u}", game_.ply(), (unsigned)millis()); ws_.textAll(buf); }
    }
    char gone[Lease::NAME + 1] = "";
    {
        Lock l(leaseLock_);
        if (lease_.ranOut(millis())) strlcpy(gone, lease_.name(), sizeof gone);
    }
    if (gone[0]) leaseEvent("expired", gone);
    if (restartAt_ && (int32_t)(millis() - restartAt_) >= 0) {
        if (eraseFirst_) { settings_.forget(); net_.forget(); }      // this drops the WiFi connection
        net_.leave();
        ESP.restart();
    }
}

void RestAdapter::getStatus(AsyncWebServerRequest* r) {
    const MotionState s = core_.state();
    JsonDocument d;
    d["firmware"] = OPENPHANTOM_VERSION;
    d["safe_mode"] = OPENPHANTOM_SAFE_MODE != 0;
    d["board_version"] = boardPins().version;             // 0 = not recognised
    d["board_tested"] = boardPins().version == TESTED_BOARD_VERSION;
    d["state"] = s.phase; d["homed"] = s.homed; d["busy"] = s.busy;
    d["x"] = s.pos.x; d["y"] = s.pos.y;
    if (s.error) d["last_error"] = s.error;
    const String hit = core_.lastHit();
    if (hit.length()) d["last_hit"] = serialized(hit);
    const String home = core_.lastHome();
    if (home.length()) d["last_home"] = home;
    d["queue_len"] = s.queued;
    d["uptime_s"] = (uint32_t)(esp_timer_get_time() / 1000000);
    d["drivers_answered"] = core_.driversAnswered();
    d["pieces_detected"] = core_.board().count();
    if (s.battery >= 0) d["battery_pct"] = s.battery; else d["battery_pct"] = nullptr;
    d["external_power"] = s.wall; d["charging"] = s.charging; d["charged"] = s.charged;
    d["setup_ap"] = net_.isAccessPoint();
    d["hostname"] = net_.hostname();
    d["ip"] = (net_.online() ? WiFi.localIP() : WiFi.softAPIP()).toString();
    d["wifi_ssid"] = net_.ssid();                         // the stored network, joined or not
    if (net_.error()) d["wifi_error"] = net_.error();
    d["password_set"] = login_.required();
    d["heap_free"] = freeMemory(); d["heap_low"] = lowestMemory();
    {
        Lock l(lowLock_);
        JsonObject o = d["low_point"].to<JsonObject>();
        o["bytes"] = low_.bytes; o["at_ms"] = low_.ms; o["largest"] = low_.largest;
        o["state"] = low_.doing; o["engine"] = low_.engine; o["viewers"] = low_.viewers; o["requests"] = low_.requests;
        o["last_request"] = String(low_.path);
    }
    for (const char* f : { "ply", "lease", "alive", "times", "online", "practice" }) d["features"].add(f);     // so that a client need not compare versions
    leaseJson(d);
    reply(r, 200, d);
}

void RestAdapter::getBoard(AsyncWebServerRequest* r) {
    const Matrix m = core_.board();
    JsonDocument d;
    JsonArray rows = d["matrix"].to<JsonArray>();
    for (int i = 0; i < BOARD_N; i++) {
        JsonArray row = rows.add<JsonArray>();
        for (int f = 0; f < BOARD_N; f++) row.add(m.cell[i][f] ? 1 : 0);
    }
    d["pieces_detected"] = m.count();
    reply(r, 200, d);
}

void RestAdapter::getConfig(AsyncWebServerRequest* r) {
    JsonDocument d; JsonArray a = d["settings"].to<JsonArray>();
    for (int i = 0; i < Settings::count(); i++) {
        const SettingDef& s = Settings::def(i);
        JsonObject o = a.add<JsonObject>();
        o["name"] = s.key; o["title"] = s.title; o["group"] = s.group;
        o["min"] = s.min; o["max"] = s.max; o["default"] = s.preset; o["value"] = settings_.get((Set)i);
    }
    reply(r, 200, d);
}

static void describe(const pgn::Record& g, JsonObject o) {
    char t[44];
    o["id"] = g.id;
    pgn::dateText(g.date, t);          o["date"] = t;
    pgn::playerText(g, true, t);       o["white"] = t;
    pgn::playerText(g, false, t);      o["black"] = t;
    o["result"] = pgn::scoreText(g.score); o["moves"] = g.count;
}

// /games?before=ID, /games/ID/moves, /games/ID.pgn, /games/current.pgn, /games/all.pgn
void RestAdapter::getGames(AsyncWebServerRequest* r) {
    static constexpr int PER_REPLY = 20;
    GameArchive& kept = game_.archive();
    const String what = r->url().substring(strlen("/api/v1/games"));
    if (!what.length()) {
        uint32_t id = GameArchive::NEWEST;
        if (r->hasParam("before")) {
            char* end; const String& s = r->getParam("before")->value();
            id = strtoul(s.c_str(), &end, 10);
            if (!isdigit((unsigned char)s[0]) || *end) { replyError(r, 400, "bad_id"); return; }
        }
        JsonDocument d; JsonArray a = d["games"].to<JsonArray>();
        for (int n = 0; n < PER_REPLY; n++) {
            const RecordPtr g = kept.before(id);
            if (!g) break;
            id = g->id;
            describe(*g, a.add<JsonObject>());
        }
        reply(r, 200, d);
        return;
    }
    if (what.endsWith("/moves")) {                         // for a page that shows the game
        char* end; const uint32_t id = strtoul(what.c_str() + 1, &end, 10);
        const RecordPtr k = isdigit((unsigned char)what[1]) && !strcmp(end, "/moves") && id && id < GameArchive::NEWEST ? kept.before(id + 1) : RecordPtr();
        if (!k || k->id != id) { replyError(r, 404, "not_found"); return; }
        JsonDocument d; JsonObject o = d.to<JsonObject>();
        describe(*k, o);
        o["fen"] = k->fen; o["moves"] = GameController::moveList(*k);
        reply(r, 200, d);
        return;
    }
    RecordPtr g; String name = what.substring(1, what.length() - 4);        // between "/" and ".pgn"
    if (what.endsWith(".pgn")) {
        if (name == "current") g = game_.record();
        else if (name == "all") g = kept.after(0);
        else if (isdigit((unsigned char)name[0])) {
            char* end; const uint32_t id = strtoul(name.c_str(), &end, 10);
            if (!*end && id && id < GameArchive::NEWEST) g = kept.before(id + 1);
            if (g && g->id != id) g.reset();
        }
    }
    if (!g) { replyError(r, 404, "not_found"); return; }
    if (tooMany(r, MAX_PAGES - 1)) return;                 // slow downloads must not lock out the page and its stop button
    auto* out = new PgnResponse(std::move(g), name == "all" ? &kept : nullptr, name, r->version());
    r->send(out);
}

// The board asks no server for the time; the page tells it. The system clock then runs
// in local time, which is all that the date of a game needs.
void RestAdapter::postTime(AsyncWebServerRequest* r, JsonObjectConst b) {
    const JsonVariantConst off = b["offset_minutes"];
    const uint32_t t = b["unix"] | 0u; const int minutes = off | 0;
    if (t < pgn::CLOCK_SET + 86400 || t > INT32_MAX - 86400 || (!off.isNull() && !off.is<int>()) || abs(minutes) > 14 * 60) { replyError(r, 400, "bad_time"); return; }
    const timeval now = { (time_t)(t + minutes * 60), 0 };
    settimeofday(&now, nullptr);
    replyOk(r);
}

// All or nothing: check every value before storing the first.
void RestAdapter::postConfig(AsyncWebServerRequest* r, JsonObjectConst b) {
    for (JsonPairConst p : b) {
        const int i = Settings::find(p.key().c_str());
        if (i < 0) { replyError(r, 400, "unknown_setting", p.key().c_str()); return; }
        if (!p.value().is<int32_t>()) { replyError(r, 400, "not_a_number", p.key().c_str()); return; }
        const int32_t v = p.value().as<int32_t>();
        if (v < Settings::def(i).min || v > Settings::def(i).max) { replyError(r, 400, "out_of_range", p.key().c_str()); return; }
    }
    // The radio is chosen at start, so another one means a restart
    const bool other = b["radio"].is<int32_t>() && b["radio"].as<int32_t>() != settings_.get(Set::Radio);
    if (other && core_.state().busy) { replyError(r, 409, "busy"); return; }
    for (JsonPairConst p : b) settings_.set((Set)Settings::find(p.key().c_str()), p.value().as<int32_t>());
    if (other) { restartSoon(r); return; }
    game_.wake();
    replyOk(r);
}

// {"mode": "bluetooth"}. "wifi" is accepted too: it is what the board has now.
void RestAdapter::postRadio(AsyncWebServerRequest* r, JsonObjectConst b) {
    const char* mode = b["mode"] | "";
    if (!strcmp(mode, "wifi")) { replyOk(r); return; }
    if (strcmp(mode, "bluetooth")) { replyError(r, 400, "bad_mode", "bluetooth or wifi"); return; }
    if (core_.state().busy) { replyError(r, 409, "busy"); return; }
    settings_.set(Set::Radio, 1);
    restartSoon(r);
}

// The show of famous games. Every value is checked before anything is changed
void RestAdapter::postShow(AsyncWebServerRequest* r, JsonObjectConst b) {
    GameController::ShowOrder o;
    uint8_t list[50];
    if (!b["action"].isNull()) { o.action = b["action"] | "?"; }
    if (!b["list"].isNull()) {
        const JsonArrayConst a = b["list"];
        if (!a.size() || a.size() > sizeof list) { replyError(r, 400, "bad_list"); return; }
        for (JsonVariantConst v : a) {
            const int g = v | 0;
            if (!v.is<int>() || g < 0 || g > famous::COUNT) { replyError(r, 400, "bad_list"); return; }
            list[o.count++] = (uint8_t)g;
        }
        o.list = list;
    }
    if (!b["position"].isNull() && (o.position = b["position"] | -1) < 1) { replyError(r, 400, "bad_position"); return; }
    if (!b["repeat"].isNull()) {
        const char* t = b["repeat"] | "";
        o.repeat = !strcmp(t, "off") ? 0 : !strcmp(t, "all") ? 1 : !strcmp(t, "one") ? 2 : -1;
        if (o.repeat < 0) { replyError(r, 400, "bad_repeat"); return; }
    }
    if (!b["seconds"].isNull() && ((o.seconds = b["seconds"] | -1) < 0 || o.seconds > 3600)) { replyError(r, 400, "out_of_range", "seconds"); return; }
    if (!b["autoplay"].isNull()) o.autoplay = b["autoplay"] | false;
    const char* e = game_.show(o);
    if (e) replyError(r, !strcmp(e, "bad_action") || !strcmp(e, "bad_position") ? 400 : 409, e); else replyOk(r);
}

void RestAdapter::postEngine(AsyncWebServerRequest* r, JsonObjectConst b) {
    int on = -1, side = -1; int32_t ms = -1;
    if (!b["enabled"].isNull()) { if (!b["enabled"].is<bool>()) { replyError(r, 400, "enabled_must_be_boolean"); return; } on = b["enabled"].as<bool>(); }
    if (!b["side"].isNull()) {
        const char* s = b["side"] | "";
        side = !strcmp(s, "white") ? 0 : !strcmp(s, "black") ? 1 : -1;
        if (side < 0) { replyError(r, 400, "bad_side"); return; }
    }
    if (!b["max_millis"].isNull()) {
        const SettingDef& d = Settings::def((int)Set::EngineMillis);
        ms = b["max_millis"] | -1;
        if (ms < d.min || ms > d.max) { replyError(r, 400, "out_of_range", "max_millis"); return; }
    }
    // The engine's own settings, by the names listed in GET /engine.
    JsonObjectConst own = b["settings"];
    for (int dry = 1; dry >= 0; dry--) for (JsonPairConst p : own) {
        const char* e = p.value().is<int32_t>() ? game_.engineSet(p.key().c_str(), p.value().as<int32_t>(), dry) : "not_a_number";
        if (e) { replyError(r, 400, e, p.key().c_str()); return; }
    }
    if (on >= 0)   settings_.set(Set::EngineOn, on);
    if (side >= 0) settings_.set(Set::EngineSide, side);
    if (ms >= 0)   settings_.set(Set::EngineMillis, ms);
    game_.wake();
    replyOk(r);
}

void RestAdapter::postWifi(AsyncWebServerRequest* r, JsonObjectConst b) {
    const String ssid = b["ssid"] | "", pass = b["pass"] | "", host = b["hostname"] | "openphantom";
    if (!ssid.length() || ssid.length() > 32) { replyError(r, 400, "bad_ssid"); return; }
    if (pass.length() && (pass.length() < 8 || pass.length() > 63)) { replyError(r, 400, "bad_password", "8 to 63 characters, or empty"); return; }
    bool ok = host.length() >= 1 && host.length() <= 32 && host[0] != '-';
    for (char ch : host) ok &= isalnum((unsigned char)ch) || ch == '-';
    if (!ok) { replyError(r, 400, "bad_hostname"); return; }
    const String own = b["page_password"] | "";          // so that one form can set up everything
    if (own.length() && !Login::acceptable(own)) { replyError(r, 400, "bad_page_password", "8 to 63 plain characters"); return; }
    if (core_.state().busy) { replyError(r, 409, "busy"); return; }
    net_.saveWifi(ssid, pass, host);
    if (own.length()) login_.setPassword(own);
    restartSoon(r, 8000);                     // on a phone the page closes with the setup network
}

// An empty password removes the login.
void RestAdapter::postPassword(AsyncWebServerRequest* r, JsonObjectConst b) {
    if (!b["password"].is<const char*>()) { replyError(r, 400, "bad_page_password"); return; }
    const String p = b["password"].as<const char*>();
    if (p.length() && !Login::acceptable(p)) { replyError(r, 400, "bad_page_password", "8 to 63 plain characters"); return; }
    if (core_.state().busy) { replyError(r, 409, "busy"); return; }     // writes to flash
    login_.setPassword(p);
    replyOk(r);
    ws_.closeAll();                                       // everyone has to log in again
}

void RestAdapter::postReset(AsyncWebServerRequest* r, JsonObjectConst b) {
    if (!(b["confirm"] | false)) { replyError(r, 400, "not_confirmed"); return; }
    if (core_.state().busy) { replyError(r, 409, "busy"); return; }
    eraseFirst_ = true;
    restartSoon(r);
}

void RestAdapter::restartSoon(AsyncWebServerRequest* r, uint32_t ms) {
    restartAt_ = (millis() + ms) | 1;         // let the reply get out, and be read, first
    JsonDocument d; d["ok"] = true; d["restarting"] = true; d["in_ms"] = ms;
    reply(r, 200, d);
}
