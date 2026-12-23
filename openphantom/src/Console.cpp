// SPDX-License-Identifier: MIT
#include "Console.h"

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
    Command c{}; c.id = ++id_; c.speed = SPEED_SLOW;

    if (is("status")) {
        const MotionState s = core_.state();
        Serial.printf("up=%lus state=%s homed=%d busy=%d x=%.2f y=%.2f error=%s drivers=%d safe_mode=%d pieces=%d\n", millis() / 1000, s.phase, s.homed, s.busy,
                      s.pos.x, s.pos.y, s.error ? s.error : "-", core_.driversAnswered(), OPENPHANTOM_SAFE_MODE, core_.board().count());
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
    if (is("set")) {
        const int i = Settings::find(a);
        Serial.println(i >= 0 && b[0] && settings_.set((Set)i, atoi(b)) ? "stored" : "unknown name or value out of range");
        return;
    }

    if      (is("raw"))       c.type = CmdType::RawScan;
    else if (is("drivers"))   c.type = CmdType::DriverInfo;
    else if (is("home"))      c.type = CmdType::Home;
    else if (is("calibrate")) c.type = CmdType::Calibrate;
    else if (is("stop"))      c.type = CmdType::Stop;
    else if (is("magnet"))    { c.type = CmdType::Magnet; c.magnet = atoi(a); }
    else if (is("jog"))       { c.type = CmdType::Jog; c.x = atof(a); c.y = atof(b); }
    else if (is("goto"))      { c.type = CmdType::GotoXY; c.x = atof(a); c.y = atof(b); }
    else if (is("move") || is("drag")) {
        int ff, fr, tf, tr;
        if (strlen(a) != 4 || !kinematics::parseAlgebraic(a, ff, fr) || !kinematics::parseAlgebraic(a + 2, tf, tr)) { Serial.println("use: move e2e4"); return; }
        c.blind = is("drag");
        c.type = CmdType::MoveSquare; c.fromFile = ff; c.fromRank = fr; c.toFile = tf; c.toRank = tr;
    } else {
        Serial.println("status | board | raw | drivers | config | set <name> <value>\n"
                       "jog <x> <y> (squares, at most 1) | home | calibrate | goto <x> <y> | move e2e4 | magnet 0..4 | stop\n"
                       "drag e2e4 (straight, without asking the sensors)");
        return;
    }
    if (!core_.enqueue(c)) Serial.println("queue full");
}
