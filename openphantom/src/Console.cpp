// SPDX-License-Identifier: MIT
#include "Console.h"
#include "BoardPins.h"
#include <WiFi.h>

void Console::begin() {
    core_.onConsole([](const char* json) {
        if (!strstr(json, "\"type\":\"board\"")) Serial.printf("> %s\n", json);
    });
}

void Console::tick() {
    while (Serial.available()) {
        const char ch = (char)Serial.read();
        if (ch != '\r' && ch != '\n') { if (line_.length() < LONGEST) line_ += ch; else tooLong_ = true; continue; }
        if (tooLong_) Serial.println("line too long");
        else if (line_.length()) run(line_.begin());
        line_ = String(); tooLong_ = false;                    // gives the memory back
    }
}

// Asks our own web server, so it knows all of the REST API and none of its rules twice.
//   ~7 200                      number of the answer, HTTP status (0: no web server, 598: cut short)
//   ~7 {"firmware":"...         the body in pieces; a line break is \\n, a backslash \\\\
//   ~7 end
void Console::api(char* rest) {
    static uint32_t count = 0;
    const unsigned n = ++count;
    char method[8] = "", path[96] = ""; int at = 0;
    if (sscanf(rest, "%7s %95s %n", method, path, &at) < 2 || path[0] != '/') { Serial.printf("~%u 0\n~%u use: api GET /status, api POST /game/move {\"move\":\"e2e4\"}\n~%u end\n", n, n, n); return; }
    const char* body = at ? rest + at : "";
    WiFiClient c;
    if (!radioReport && c.connect(IPAddress(127, 0, 0, 1), 80, 2000)) {
        c.printf("%s /api/v1%s HTTP/1.0\r\nHost: localhost\r\nConnection: close\r\n", method, path);
        if (*body) c.printf("Content-Type: application/json\r\nContent-Length: %u\r\n", (unsigned)strlen(body));
        c.print("\r\n"); c.print(body);
    } else { Serial.printf("~%u 0\n~%u no web server in this mode\n~%u end\n", n, n, n); return; }

    char out[200]; const int head = snprintf(out, sizeof out, "~%u ", n);
    int len = head, line = 0; bool inBody = false;
    auto put = [&] { out[len++] = '\n'; Serial.write((uint8_t*)out, len); len = head; };
    uint32_t last = millis();
    while (c.connected() || c.available()) {
        const int ch = c.read();
        if (ch < 0) { if (millis() - last > 8000) { put(); Serial.printf("~%u 598\n", n); break; } delay(2); continue; }
        last = millis();
        if (!inBody) {                                          // "HTTP/1.1 200 OK", the other lines, an empty one
            if (ch == '\r') continue;
            if (ch != '\n') { if (len < (int)sizeof out - 1) out[len++] = ch; continue; }
            out[len] = 0;
            if (!line++) { const char* s = strchr(out + head, ' '); const int code = s ? atoi(s) : 0; Serial.printf("~%u %d\n", n, code); }
            else if (len == head) inBody = true;
            len = head;
            continue;
        }
        if (ch == '\n' || ch == '\\') { out[len++] = '\\'; out[len++] = ch == '\n' ? 'n' : '\\'; }
        else if (ch != '\r') out[len++] = ch;
        if (len > (int)sizeof out - 4) put();
    }
    if (len > head && inBody) put();
    Serial.printf("~%u end\n", n);
}

void Console::run(char* line) {
    if (!strncmp(line, "api ", 4)) { api(line + 4); return; }
    char cmd[16] = "", a[32] = "", b[16] = "";
    sscanf(line, "%15s %31s %15s", cmd, a, b);
    auto is = [&](const char* n) { return !strcmp(cmd, n); };
    Command c{}; c.id = ++id_; c.speed = 0;

    if (is("status")) {
        const MotionState s = core_.state();
        Serial.printf("up=%lus state=%s homed=%d busy=%d x=%.2f y=%.2f error=%s drivers=%d safe_mode=%d pieces=%d battery=%d%%%s%s%s board_version=%d%s\n", millis() / 1000, s.phase, s.homed, s.busy,
                      s.pos.x, s.pos.y, s.error ? s.error : "-", core_.driversAnswered(), OPENPHANTOM_SAFE_MODE, core_.board().count(),
                      s.battery, s.wall ? " external_power" : "", s.charging ? " charging" : "", s.charged ? " charged" : "",
                      boardPins().version, boardPins().version == TESTED_BOARD_VERSION ? "" : " (UNTESTED)");
        return;
    }
    if (is("board")) {
        const Matrix m = core_.board();
        for (int r = BOARD_N - 1; r >= 0; r--) {
            Serial.printf("%d ", r);
            for (int f = 0; f < BOARD_N; f++) Serial.print(m.cell[r][f] ? " #" : " .");
            Serial.println();
        }
        return;
    }
    if (is("config")) { for (int i = 0; i < Settings::count(); i++) Serial.printf("%s = %d\n", Settings::def(i).key, (int)settings_.get((Set)i)); return; }
    if (is("reset") && !strcmp(a, "settings")) {
        Serial.println("settings, network and password erased, restarting");
        settings_.forget(); net_.forget();
        delay(200); net_.leave(); ESP.restart();
    }
    if (is("net")) { if (radioReport) radioReport(); else net_.report(); return; }
    if (is("radio")) {
        const bool on = !strcmp(a, "bluetooth");
        if (!on && strcmp(a, "wifi")) { Serial.println("use: radio wifi | bluetooth"); return; }
        Serial.println("restarting");
        settings_.set(Set::Radio, on); settings_.flush();
        delay(200); ESP.restart();
    }
    if (is("set")) {
        const int i = Settings::find(a);
        Serial.println(i >= 0 && b[0] && settings_.set((Set)i, atoi(b)) ? "stored" : "unknown name or value out of range");
        return;
    }

    if      (is("raw"))       c.type = CmdType::RawScan;
    else if (is("drivers"))   c.type = CmdType::DriverInfo;
    else if (is("home"))      c.type = CmdType::Home;
    else if (is("centre"))    c.type = CmdType::Centre;             // only pieces the sensors see
    else if (is("stop"))      c.type = CmdType::Stop;
    else if (is("magnet"))    { c.type = CmdType::Magnet; c.magnet = atoi(a); }
    else if (is("jog"))       { c.type = CmdType::Jog; c.x = atof(a); c.y = atof(b); }
    else if (is("play")) {                 // e2e4, e4xd5 (capture), e1g1h1f1 (castling: king, then rook)
        int f[4] = {0}, r[4] = {0};
        const bool takes = strlen(a) == 5 && a[2] == 'x', castles = strlen(a) == 8;
        const char* to = a + (takes ? 3 : 2);
        if (!(takes || castles || strlen(a) == 4) || !kinematics::parseAlgebraic(a, f[0], r[0]) || !kinematics::parseAlgebraic(to, f[1], r[1])
            || (castles && (!kinematics::parseAlgebraic(a + 4, f[2], r[2]) || !kinematics::parseAlgebraic(a + 6, f[3], r[3])))) { Serial.println("use: play e4xd5"); return; }
        c.type = CmdType::Play; c.fromFile = f[0]; c.fromRank = r[0]; c.toFile = f[1]; c.toRank = r[1];
        if (takes) { c.capFile = f[1]; c.capRank = r[1]; }
        if (castles) { c.rookFromFile = f[2]; c.rookToFile = f[3]; }
    }
    else if (is("goto"))      { c.type = CmdType::GotoXY; c.x = atof(a); c.y = atof(b); }
    else if (is("move") || is("drag")) {
        int ff, fr, tf, tr;
        if (strlen(a) != 4 || !kinematics::parseAlgebraic(a, ff, fr) || !kinematics::parseAlgebraic(a + 2, tf, tr)) { Serial.println("use: move e2e4"); return; }
        c.blind = is("drag");
        c.type = CmdType::MoveSquare; c.fromFile = ff; c.fromRank = fr; c.toFile = tf; c.toRank = tr;
    } else {
        Serial.println("status | net | radio wifi/bluetooth | board | raw | drivers | config | set <name> <value> | reset settings\n"
                       "jog <x> <y> (squares, at most 1) | home | centre | goto <x> <y> | move e2e4 | play e4xd5 | magnet 0..4 | stop\n"
                       "drag e2e4 (straight, without asking the sensors) | api GET /status | api POST /game/move {\"move\":\"e2e4\"}");
        return;
    }
    if (!core_.enqueue(c)) Serial.println("queue full");
}
