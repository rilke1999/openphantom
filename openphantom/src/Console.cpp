// SPDX-License-Identifier: MIT
#include "Console.h"
#include "BoardPins.h"

void Console::begin() {
    core_.onConsole([](const char* json) {
        if (!strstr(json, "\"type\":\"board\"")) Serial.printf("> %s\n", json);
    });
}

void Console::tick() {
    while (Serial.available()) {
        const char ch = (char)Serial.read();
        if (ch == '\r' || ch == '\n') { line_[len_] = 0; if (len_) run(line_); len_ = 0; }
        else if (len_ < sizeof line_ - 1) line_[len_++] = ch;
    }
}

void Console::run(char* line) {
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
                       "drag e2e4 (straight, without asking the sensors)");
        return;
    }
    if (!core_.enqueue(c)) Serial.println("queue full");
}
