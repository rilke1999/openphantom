// SPDX-License-Identifier: MIT
// Desktop tests for the Bluetooth protocol of the original app. Run: test/native/run.sh
#include "PhantomLink.h"
#include "StartSign.h"
#include <vector>
using namespace phantom;

static int fails = 0, checks = 0;
#define CHECK(x) do { checks++; if (!(x)) { fails++; printf("FAIL line %d: %s\n", __LINE__, #x); } } while (0)

static const char* START_FEN = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR";

// A board that does at once what it is told, and writes down what the app would hear
struct Bench : Port {
    Link link{*this};
    World w;
    std::vector<std::string> heard;                    // "STATE HOME", "GAME 3 M 1 e2-e4"
    std::string did;                                   // the last commands
    uint32_t next = 1, pending = 0;
    Step step; bool refuse = false;
    std::string values[(int)Char::Count];

    Bench() { link.begin(); }
    void notify(Char c, const std::string& v) override {
        heard.push_back(c == Char::Game ? "GAME " + std::to_string((int)(uint8_t)v[0]) + (v.size() > 1 ? " " + v.substr(1) : "") : std::string(CHARS[(int)c].name) + " " + v);
    }
    void value(Char c, const std::string& v) override { values[(int)c] = v; }
    uint32_t todo(const std::string& what) { did += what + ";"; return pending = next++; }
    uint32_t play(const Step& s) override { step = s; return todo("play " + stepText(s)); }
    uint32_t arrange(const char* fen) override { Position p; p.fromFen(fen); show(p); return todo("arrange"); }
    uint32_t home() override { return todo("home"); }
    uint32_t carry(int ff, int fr, int tf, int tr) override {
        Step s; s.ff = (int8_t)ff; s.fr = (int8_t)fr; s.tf = (int8_t)tf; s.tr = (int8_t)tr;
        if (!w.seen[fr][ff] || w.seen[tr][tf]) { fails++; printf("carry %d%d to %d%d: nothing there, or taken\n", ff, fr, tf, tr); }
        w.seen[fr][ff] = false; w.seen[tr][tf] = true; carries++;
        return todo("carry");
    }
    uint32_t centre(uint64_t, bool) override { return todo("centre"); }
    void restart() override { did += "restart;"; }
    void toWifi() override { did += "wifi;"; }
    int carries = 0;
    void finish() { for (int i = 0; i < 200 && w.doneId != pending; i++) done(); }     // whatever takes several commands
    void speed(int s) override { did += "speed " + std::to_string(s) + ";"; }
    void beep(int k) override { did += "beep " + std::to_string(k) + ";"; }

    void show(const Position& p) { for (int r = 0; r < 10; r++) for (int f = 0; f < 10; f++) w.seen[r][f] = p.at[r][f] != 0; }
    bool& at(const char* q) { return w.seen[q[1] - '0'][q[0] - 'a' + 1]; }
    void ticks(int n = 1) { while (n--) { w.now += 50; link.tick(w); } }
    void done(bool ok = true) { w.doneId = pending; w.ok = ok; if (ok) w.homed = true; ticks(2); }
    void put(const char* from, const char* to) { at(from) = false; ticks(8); at(to) = true; ticks(20); }
    void game(int op, const std::string& t = "") { link.written(Char::Game, std::string(1, (char)op) + t); }
    bool has(const std::string& s) { for (auto& h : heard) if (h == s) return true; return false; }
    bool hasStart(const std::string& s) { for (auto& h : heard) if (!h.compare(0, s.size(), s)) return true; return false; }
    std::string state() { return values[(int)Char::State]; }
    void open(const char* side = "1", const char* fen = START_FEN) {
        Position p; p.fromFen(START_FEN); show(p);

        w.homed = true; ticks(); finish();
        p.fromFen(fen);
        game(START, p.matrix() + ",W");
        show(p);                                       // the bench puts the pieces there itself
        ticks(20); finish();
        game(SIDE, side); ticks();
        heard.clear(); did.clear();
    }
};

static void formats() {
    Position p, q;
    CHECK(p.fromFen(START_FEN) && p.fen() == START_FEN);
    CHECK(p.matrix().size() == 100 && p.matrix().substr(10, 20) == ".rp....PR..np....PN.");
    CHECK(q.fromMatrix(p.matrix().c_str()) && q.fen() == START_FEN);
    CHECK(!q.fromMatrix("too short") && !q.fromMatrix(std::string(100, 'z').c_str()) && q.fen() == START_FEN);
    CHECK(!q.fromFen("8/8/8") && !q.fromFen("9/8/8/8/8/8/8/8") && !q.fromFen("ppppppppp/8/8/8/8/8/8/8") && q.fen() == START_FEN);
    CHECK(p.squares() == 0xFFFF00000000FFFFULL);

    Step s;
    CHECK(parseStep("M e2-e4 E", p, s) && stepText(s) == "e2-e4" && !s.cf);
    CHECK(parseStep("e2-e4", p, s));
    for (const char* bad : {"", "M", "M e2", "M e2-", "M e2-e9 E", "M i2-e4 E", "M e2e4 E", "M e2-e2 E", "M e2-e4E", "M e2 e4"}) CHECK(!parseStep(bad, p, s));
    p.fromFen("r3k2r/8/8/3Pp3/8/8/8/R3K2R");
    CHECK(parseStep("M e1-g1 E", p, s) && s.rf == 8 && s.rt == 6);
    CHECK(parseStep("M e8-c8 E", p, s) && s.rf == 1 && s.rt == 4);
    apply(p, s); CHECK(p.fen() == "2kr3r/8/8/3Pp3/8/8/8/R3K2R");
    CHECK(parseStep("M d5xe6 E", p, s) && s.cf == 5 && s.cr == 5);             // en passant
    apply(p, s); CHECK(p.fen() == "2kr3r/8/4P3/8/8/8/8/R3K2R");
    CHECK(parseStep("M h1-h8 E", p, s) && s.cr == 8);                          // a capture, whatever the sign says
}

// The order in which the original tells things: docs/BLE-BEHAVIOUR.md
static void aGame() {
    Bench b;
    auto expect = [&](std::vector<std::string> want) {
        CHECK(b.heard == want);
        if (b.heard != want) { for (auto& h : b.heard) printf("   heard %s\n", h.c_str()); for (auto& h : want) printf("   want  %s\n", h.c_str()); }
        b.heard.clear();
    };
    Position p; p.fromFen(START_FEN); b.show(p);
    CHECK(b.state() == "Homing" && b.values[(int)Char::Game] == "0,1,1,1,1,0,0,1,0");
 b.w.homed = true; b.ticks();
    b.finish();
    expect({"STATE ", "STATE Snapping Pieces", "STATE HOME"});
    b.ticks(41);
    expect({"STATE HOME", "STATE HOME"});                                      // every second
    b.link.written(Char::SelectMode, "2");
    b.game(START, p.matrix() + ",W"); b.ticks(9);
    expect({"MODE 2", "STATE Starting Game", "STATE Idle", "STATE Setting Up", "GAME 8 CLEAN: Match.,,", "GAME 12", "GAME 6 \x03", "STATE Waiting Side"});
    b.ticks(24);
    expect({"GAME 6 \x03", "GAME 6 \x03"});                                    // every 0.6 s
    b.game(SIDE, "1");
    expect({"GAME 6 \x04", "STATE Board Playing"});
    b.put("e2", "e4");
    expect({"GAME 3 M 1 e2-e4"});
    b.game(HUMAN, "1");
    expect({"STATE BLE Playing"});
    b.game(MOVE, "M e7-e5 E"); b.ticks();
    CHECK(b.step.ff == 5 && b.step.fr == 7 && b.step.tr == 5);
    b.at("e7") = false; b.at("e5") = true; b.done();
    expect({"GAME 8 CLEAN: Match.,,", "GAME 12", "STATE Board Playing"});
    CHECK(b.link.position().fen() == "rnbqkbnr/pppp1ppp/8/4p3/4P3/8/PPPP1PPP/RNBQKBNR");
    b.game(END); b.finish();
    CHECK(b.heard.size() == 9 && b.has("STATE P e4-e2") && b.has("STATE p e5-e7"));
    b.heard.erase(b.heard.begin() + 2, b.heard.begin() + 4);
    expect({"STATE Ending Game", "GAME 6 \x01", std::string("GAME 6 ") + '\0', "STATE Idle", "MODE 3", "STATE Ending Game", "STATE HOME"});
    CHECK(b.link.position().fen() == START_FEN);
}

// Each piece to its own square, also from the lane and round a full circle
static void tidying() {
    Bench b; b.open("2", "4k3/8/8/3p4/4P3/8/8/4K3");
    Position p;
    b.game(MOVE, "M d5xe4 E"); b.ticks();
    b.at("d5") = false; b.w.seen[5][9] = true; b.done();                       // the taken pawn on the lane
    CHECK(b.link.position().at[5][9] == 'P');
    b.carries = 0;
    p.fromFen("4k3/8/8/3p4/4P3/8/8/4K3"); b.game(START, p.matrix() + ",W"); b.ticks(9); b.finish();
    CHECK(b.link.position().fen() == "4k3/8/8/3p4/4P3/8/8/4K3" && b.carries == 2 && b.state() == "Waiting Side");
    {   // one taken by hand and kept in the hand, then one taken by the motors: not to be mixed up
        Bench c; c.open("1", "4k3/3q4/8/3p4/4P3/8/8/4K3");
        c.at("d5") = false; c.ticks(6); c.put("e4", "d5"); c.game(HUMAN, "1");
        c.game(MOVE, "M d7xd5 E"); c.ticks(); c.at("d7") = false; c.w.seen[5][9] = true; c.done();
        CHECK(c.link.position().at[5][9] == 'P');
    }
    // king and queen have changed places: one has to step aside
    b.carries = 0;
    p.fromFen("4p3/8/8/3k4/4K3/8/8/4P3"); b.game(START, p.matrix() + ",W"); b.ticks(9); b.finish();
    CHECK(b.link.position().fen() == "4p3/8/8/3k4/4K3/8/8/4P3" && b.state() == "Waiting Side" && b.carries >= 5);
    // pieces that a person took off the board have to come back by hand
    p.fromFen("4k3/pppppppp/8/8/8/8/8/4K3"); b.game(START, p.matrix() + ",W"); b.ticks(9); b.finish();
    CHECK(b.state() == "Managing Mismatch" && b.hasStart("GAME 8 ERROR:"));
    b.show(p); b.ticks(3); CHECK(b.state() == "Waiting Side");
}

static void handMoves() {
    {   // a capture: the taken piece leaves first
        Bench b; b.open("1", "4k3/8/8/3p4/4P3/8/8/4K3");
        b.at("d5") = false; b.ticks(6); b.put("e4", "d5");
        CHECK(b.has("GAME 3 M 1 e4xd5"));
    }
    {   // or the taking piece is lifted first
        Bench b; b.open("1", "4k3/8/8/3p4/4P3/8/8/4K3");
        b.at("e4") = false; b.ticks(4); b.at("d5") = false; b.ticks(4); b.at("d5") = true; b.ticks(20);
        CHECK(b.has("GAME 3 M 1 e4xd5"));
    }
    {
        Bench b; b.open("1", "4k3/8/8/8/8/8/8/4K2R");
        b.at("e1") = false; b.ticks(3); b.at("g1") = true; b.ticks(3); b.at("h1") = false; b.ticks(3); b.at("f1") = true; b.ticks(20);
        CHECK(b.has("GAME 3 M 1 e1-g1"));
        b.game(HUMAN, "1"); CHECK(b.link.position().fen() == "4k3/8/8/8/8/8/8/5RK1");
    }
    {   // en passant
        Bench b; b.open("1", "4k3/8/8/3Pp3/8/8/8/4K3");
        b.at("e5") = false; b.ticks(3); b.put("d5", "e6");
        CHECK(b.has("GAME 3 M 1 d5xe6"));
        b.game(HUMAN, "1"); CHECK(b.link.position().fen() == "4k3/8/4P3/8/8/8/8/4K3");
    }
    {   // lifted and put back: nothing
        Bench b; b.open(); b.at("e2") = false; b.ticks(5); b.at("e2") = true; b.ticks(80);
        CHECK(!b.hasStart("GAME"));
        b.put("d2", "d4"); CHECK(b.has("GAME 3 M 1 d2-d4"));                   // and e2 is not taken for a capture
    }
    {   // the app says no: the magnet takes it back, then again
        Bench b; b.open(); b.put("e2", "e5"); b.heard.clear(); b.game(HUMAN, "2");
        CHECK(b.state() == "Managing Mismatch"); b.ticks(); b.finish(); b.ticks();
        CHECK(b.did == "carry;" && b.at("e2") && !b.at("e5") && b.state() == "Board Playing");
        CHECK(b.heard == std::vector<std::string>({"STATE Managing Mismatch", "STATE P e5-e2", "STATE Snapping Pieces", "GAME 8 CLEAN: Match.,,", "STATE Board Playing"}));
        b.heard.clear(); b.put("e2", "e4"); CHECK(b.has("GAME 3 M 1 e2-e4"));
    }
    {   // the same with auto-correct off: the hand has to do it, and is told every 5 s
        Bench b; b.open(); b.game(ASSIST, "1,1,1,0,0,0,1,0"); b.put("e2", "e5"); b.heard.clear(); b.game(HUMAN, "2"); b.ticks(205);
        CHECK(b.did.empty() && b.heard.size() == 4 && b.hasStart("GAME 8 ERROR:"));
        // '0' is a piece, '1' an empty square: a1 at the end of the first file on the board
        const std::string& e = b.heard.back(); const std::string bits = e.substr(e.size() - 100);
        CHECK(bits.substr(0, 20) == "11111111111001111001" && bits[50 + 4] == '0' && bits[50 + 7] == '1');
        b.put("e5", "e2"); CHECK(b.state() == "Board Playing" && b.has("GAME 8 CLEAN: Match.,,"));
    }
    {   // a piece of the app's colour is put back, the app hears no move
        Bench b; b.open(); b.at("e7") = false; b.ticks(8); b.at("e5") = true; b.ticks(16); b.finish(); b.ticks(2);
        CHECK(b.at("e7") && !b.at("e5") && !b.hasStart("GAME 3") && b.has("STATE p e5-e7") && b.state() == "Board Playing");
    }
    {   // a piece may stay in the hand for a minute
        Bench b; b.open(); b.at("e2") = false; b.ticks(1200); CHECK(b.state() == "Board Playing"); b.at("e4") = true; b.ticks(20);
        CHECK(b.has("GAME 3 M 1 e2-e4"));
    }
    {   // the king castles, the board brings the rook
        Bench b; b.open("1", "4k3/8/8/8/8/8/8/4K2R"); b.put("e1", "g1");
        CHECK(b.has("GAME 3 M 1 e1-g1")); b.game(HUMAN, "1"); b.ticks(40); b.finish();
        CHECK(b.at("f1") && !b.at("h1") && b.state() == "BLE Playing" && b.link.position().fen() == "4k3/8/8/8/8/8/8/5RK1");
    }
    {   // two people: the colours take turns
        Bench b; b.open("0"); b.put("e2", "e4"); b.game(HUMAN, "1"); CHECK(b.state() == "Board Playing");
        b.put("e7", "e5"); CHECK(b.has("GAME 3 M 1 e7-e5"));
    }
    {   // the app was away while the hand moved: it hears of it when it listens again
        Bench b; b.open(); b.put("e2", "e4"); b.heard.clear(); b.link.subscribed(Char::Game); CHECK(b.has("GAME 3 M 1 e2-e4"));
    }
}

static void wrongThings() {
    Bench b;
    for (int op = 0; op < 256; op++) b.game(op, "");                           // nothing may crash or move a piece
    CHECK(b.did.find("play") == std::string::npos && b.did.find("arrange") == std::string::npos);
    b.link.written(Char::Game, "");
    b.heard.clear(); b.link.subscribed(Char::Sculpture); b.link.wasRead(Char::Playlist);
    CHECK(b.heard.size() == 5 && b.heard[3] == "PLAYLIST 1-2-3");
    // What is no move counts as played, without motion; nothing at all is ignored
    for (const char* bad : {"M", "M e7", "M e5-e4 E", "M z7-e5 E", "e7e5", "M e7-e5"}) {
        Bench c; c.open("2"); c.game(MOVE, ""); c.ticks(); CHECK(c.state() == "BLE Playing");
        c.game(MOVE, bad); c.ticks(); CHECK(c.did.empty() && c.has("GAME 12") && c.state() == "Board Playing");
    }
    Bench c; c.open("2");
    c.game(START, "short"); CHECK(c.did.empty() && c.state() == "BLE Playing");
    c.link.written(Char::Speed, "9"); c.link.written(Char::Speed, "x"); c.link.written(Char::Speed, ""); CHECK(c.did.empty());
    c.link.written(Char::Speed, "4"); CHECK(c.did == "speed 4;");
    c.link.written(Char::SlideDelay, "9999"); CHECK(c.values[(int)Char::SlideDelay] == "1500");
    // The second move while the first runs: it waits until the hand has played
    c.did.clear(); c.game(MOVE, "M e7-e5 E"); c.ticks(); c.game(MOVE, "M d7-d5 E"); c.ticks(); CHECK(c.did == "play e7-e5;");
    c.at("e7") = false; c.at("e5") = true; c.done(); c.ticks(50); CHECK(c.did == "play e7-e5;");
    c.link.written(Char::SelectMode, "0"); CHECK(c.did.find("restart;") != std::string::npos);
    {
        // The side cannot be changed during a game; an end lets the running move finish
        Bench d; d.open("2"); d.game(SIDE, "1"); CHECK(d.state() == "BLE Playing");      // too late, changes nothing
        d.game(MOVE, "M e7-e5 E"); d.ticks(); d.heard.clear();
        d.game(END); CHECK(d.did == "play e7-e5;" && d.state() == "Ending Game");        // the move is finished first
        d.at("e7") = false; d.at("e5") = true; d.finish(); CHECK(d.state() == "HOME" && d.has("STATE p e5-e7") && d.at("e7"));
        // without a zero point: find it first
        d.w.homed = false; Position p; p.fromFen(START_FEN); d.did.clear();
        d.game(START, p.matrix() + ",W"); d.ticks(9); CHECK(d.did == "home;"); d.finish(); CHECK(d.state() == "Waiting Side");
    }
    {   // a move that fails: a person finishes it; the next one homes first, and only once
        Bench d; d.open("2"); d.game(MOVE, "M e7-e5 E"); d.ticks(); d.at("e7") = false; d.w.homed = false; d.done(false);
        CHECK(d.state() == "Managing Mismatch"); d.at("e5") = true; d.ticks(2); CHECK(d.state() == "Board Playing");
        d.put("e2", "e4"); d.game(HUMAN, "1"); d.did.clear(); d.game(MOVE, "M d7-d5 E"); d.ticks(); CHECK(d.did == "home;");
        d.done(false); d.ticks(100); CHECK(d.did == "home;" && d.state() == "Homing");
    }
    {   // back to WiFi: the move that runs is finished, nothing else starts
        Bench d; d.open("2"); d.game(MOVE, "M e7-e5 E"); d.ticks(); d.link.written(Char::SelectMode, "wifi"); d.ticks(5); CHECK(d.did == "play e7-e5;");
        d.at("e7") = false; d.at("e5") = true; d.done(); CHECK(d.did == "play e7-e5;wifi;" && d.has("STATE Switching to WiFi"));
    }
    {   // other positions in a game, homing, pause
        Bench d; d.open(); d.game(TAKEBACK, "1,rnbqkbnr/pppppppp/8/8/4P3/8/PPPP1PPP/RNBQKBNR,0"); d.ticks(); d.finish();
        CHECK(d.state() == "BLE Playing" && d.at("e4") && d.has("STATE P e2-e4") && d.has("GAME 6 \x04"));
        d.game(RESYNC, START_FEN); d.ticks(); d.finish(); CHECK(d.state() == "Board Playing" && d.at("e2"));
        d.heard.clear(); d.did.clear(); d.game(CALIBRATE); d.finish();
        CHECK(d.did == "home;" && d.heard == std::vector<std::string>({"STATE Calibrating", "STATE Homing", "STATE ", "STATE Board Playing"}));
        d.link.written(Char::SelectMode, "3"); CHECK(d.state() == "HOME"); d.did.clear(); d.ticks(100); CHECK(d.did == "home;" || d.did.empty());
        d.open(); d.put("e2", "e4"); CHECK(d.has("GAME 3 M 1 e2-e4"));
    }
}

// Random and mangled messages, sensors that flicker, moves that fail: nothing may crash, hang,
// or carry a piece onto another one (Bench::carry checks that). A new game always gets it going again.
static void nonsense() {
    uint32_t seed = 1;
    auto rnd = [&](uint32_t n) { seed = seed * 1664525u + 1013904223u; return (seed >> 8) % n; };
    Position start; start.fromFen(START_FEN);
    const std::string good[] = { std::string(1, '\0') + start.matrix() + ",W", "\x01", "\x02M e7-e5 E", "\x02M d8xh4 E", "\x02M e8-g8 E", "\x03" "1", "\x03" "2",
                                 "\x05" "1", "\x09", "\x0a" "1", "\x0a" "2", "\x0b" "11110010", std::string("\x0e") + START_FEN, "\x04" "2" };
    for (int round = 0; round < 60; round++) {
        Bench b; b.show(start); b.w.homed = true; b.ticks(); b.finish();
        for (int i = 0; i < 400; i++) {
            std::string m = good[rnd(sizeof good / sizeof *good)];
            if (!rnd(3)) for (uint32_t k = rnd(4); k && !m.empty(); k--) m[rnd((uint32_t)m.size())] = (char)rnd(256);
            if (!rnd(6)) m.resize(rnd(300), (char)rnd(256));
            b.link.written(rnd(8) ? Char::Game : (Char)rnd((uint32_t)Char::Count), m);
            if (!rnd(5)) { const int r = (int)rnd(10), f = (int)rnd(10); b.w.seen[r][f] = !b.w.seen[r][f]; }
            b.ticks((int)rnd(8));
            if (b.w.doneId != b.pending && rnd(2)) b.done(rnd(5) != 0);
        }
        b.finish(); b.show(start); b.ticks(1);                       // the link has to see that the pieces stand differently now
        b.game(END); b.finish(); b.game(RESYNC, START_FEN); b.show(start);
        for (int r = 0; r < 10; r++) for (int f = 0; f < 10; f++) if (!(r % 9 && f % 9)) b.w.seen[r][f] = false;
        b.ticks(3);
        b.game(START, start.matrix() + ",W"); b.ticks(12); b.finish(); b.ticks(3);
        CHECK(b.state() == "Waiting Side");
    }
}

// Which radio the pieces on the middle squares ask for
static void signs() {
    auto sign = [](const char* fen) {
        Position p; bool b[10][10] = {}; CHECK(p.fromFen(fen));
        for (int r = 0; r < 10; r++) for (int f = 0; f < 10; f++) b[r][f] = p.at[r][f] != 0;
        return startSign(b);
    };
    const StartSign none = StartSign::None, ble = StartSign::Bluetooth, wifi = StartSign::WiFi;
    CHECK(sign(START_FEN) == none && sign("8/8/8/8/8/8/8/8") == none);
    CHECK(sign("8/8/8/8/3PP3/8/8/8") == ble && sign("8/8/8/3P4/4P3/8/8/8") == ble && sign("8/8/8/3PP3/3PP3/8/8/8") == wifi);
    CHECK(sign("rnbqkbnr/pppppppp/8/8/3PP3/8/PPP2PPP/RNBQKBNR") == ble);       // two pawns side by side
    CHECK(sign("rnbqkbnr/ppp2ppp/8/3pp3/3PP3/8/PPP2PPP/RNBQKBNR") == wifi);
    CHECK(sign("8/8/8/8/3P4/8/8/8") == none && sign("8/8/8/3PP3/3P4/8/8/8") == none);
    for (const char* game : { "rnbqkbnr/pppp1ppp/8/4p3/4P3/8/PPPP1PPP/RNBQKBNR", "rnbqkbnr/ppp1pppp/8/3p4/3P4/8/PPP1PPPP/RNBQKBNR",
                              "rnbqkbnr/ppp1pppp/8/3p4/4P3/8/PPPP1PPP/RNBQKBNR", "rnbqkbnr/pppp1ppp/8/4p3/4P3/5N2/PPPP1PPP/RNBQKB1R" }) CHECK(sign(game) == none);
}

// Moves on the phone's screen, exactly as the app sent them to the real board
static void screenMoves() {
    Bench l; l.open("1");
    l.game(HUMAN, "1"); l.game(SCREEN, "M f2-f4 E"); l.game(SIDE, "2"); l.game(MOVE, "M e7-e6 E"); l.ticks(3);
    CHECK(l.did == "play f2-f4;" && l.state() == "Board Playing");
    l.at("f2") = false; l.at("f4") = true; l.done(); l.ticks(3);
    CHECK(l.did == "play f2-f4;play e7-e6;" && l.state() == "BLE Playing" && !l.has("GAME 12") && l.has("GAME 8 CLEAN: Match.,,"));
    l.at("e7") = false; l.at("e6") = true; l.done(); l.ticks(30);
    CHECK(l.state() == "Board Playing" && l.has("GAME 12"));
    l.heard.clear(); l.put("a2", "a3");                                        // the next move by hand asks as usual
    CHECK(l.has("GAME 3 M 1 a2-a3") && l.state() == "Board Playing");
    l.game(HUMAN, "1"); l.ticks(2); CHECK(l.state() == "BLE Playing");
    l.game(SCREEN, "M b1-c3 E"); l.ticks(5); CHECK(l.state() == "BLE Playing"); // not its turn: waits
    l.game(MOVE, "M a7-a6 E"); l.ticks(2); l.at("a7") = false; l.at("a6") = true; l.done(); l.ticks(3);
    CHECK(l.did.find("play b1-c3") != std::string::npos);
    // Two people, both on the screen
    Bench t; t.open("0"); t.game(SCREEN, "M e2-e4 E"); t.ticks(2); t.at("e2") = false; t.at("e4") = true; t.done(); t.ticks(2);
    CHECK(t.state() == "Board Playing");
    t.game(SCREEN, "M e7-e5 E"); t.ticks(2); CHECK(t.did == "play e2-e4;play e7-e5;");
    // "Reset detection" brings the whole position: what was waiting is in it already
    Bench r; r.open("1"); r.game(MOVE, "M e7-e6 E"); r.game(RESYNC, std::string(START_FEN) + " w KQkq - 0 1,W"); r.ticks(5); r.finish(); r.did.clear();
    r.put("e2", "e4"); r.game(HUMAN, "1"); r.ticks(5); CHECK(r.did.empty() && r.state() == "BLE Playing");
}

// The third word of an app's move may be anything, but it has to be there (as in the original)
static void lastWord() {
    for (const char* t : { "\2M e2-e4 E", "\2M e2-e4 e", "\2M e2-e4 S", "\2M e2-e4 1", "\2M e2-e4 Engine more", "\2M e2-e4", "\2M e2-e4 ", "\2e2-e4 E", "\2M 1 e2-e4 E", "\2M", "\2" }) {
        Bench l; l.w.homed = true; l.show(l.link.position()); l.ticks(); l.finish();
        l.link.written(Char::Game, std::string(1, '\0') + l.link.position().matrix() + ",W"); l.ticks(40); l.finish(); l.ticks(40);
        l.link.written(Char::Game, "\n2"); l.ticks(5); l.did.clear();
        l.link.written(Char::Game, t); l.ticks(5);
        const bool plays = strstr(t, "M e2-e4 ") && t[9];
        CHECK((l.did.find("play") != std::string::npos) == plays);
        if ((l.did.find("play") != std::string::npos) != plays) printf("  %s: %s, state %s\n", t + 1, l.did.c_str(), l.state().c_str());
    }
}

static void signPawnsGoBack() {
    auto seen = [](const char* fen, bool b[10][10]) { Position p; p.fromFen(fen); for (int r = 0; r < 10; r++) for (int f = 0; f < 10; f++) b[r][f] = p.at[r][f] != 0; };
    bool b[10][10]; Position now;
    seen("rnbqkbnr/pppppppp/8/8/3PP3/8/PPP2PPP/RNBQKBNR", b); CHECK(signPawns(b, now) && now.fen() == "rnbqkbnr/pppppppp/8/8/3PP3/8/PPP2PPP/RNBQKBNR");
    Bench l; l.show(now); l.link.startsFrom(now); l.w.homed = true; l.ticks(); l.finish();
    CHECK(l.state() == "HOME" && l.at("d2") && l.at("e2") && !l.at("d4") && l.did == "carry;carry;centre;" && l.has("STATE P d4-d2"));
    seen("rnbqkbnr/ppp2ppp/8/3pp3/3PP3/8/PPP2PPP/RNBQKBNR", b); CHECK(signPawns(b, now) && now.at[5][4] == 'p' && now.at[4][5] == 'P');
    seen("8/8/8/8/3PP3/8/8/8", b); CHECK(!signPawns(b, now));                  // an empty board: nobody knows where they belong
    seen("rnbqkbnr/pppppppp/8/8/3PP3/8/PPPPPPPP/RNBQKBNR", b); CHECK(!signPawns(b, now));      // spare pieces
    seen("rnbqkbnr/pppppppp/8/8/3NN3/8/PPPPPPPP/R1BQKB1R", b); CHECK(!signPawns(b, now));
}

// The change of sides: every piece to the other end, one at a time
static void changeSides() {
    for (const char* fen : { START_FEN, "r1bqk2r/pppp1ppp/2n2n2/2b1p3/2B1P3/2N2N2/PPPP1PPP/R1BQK2R", "8/8/8/4k3/8/8/4K3/8" }) {
        Position goal, now; goal.fromFen(fen); now = goal.turned();
        CHECK(now.turned().fen() == goal.fen());
        bool lane[10][10] = {}; int n = 0, a, b, c, d;
        for (; n < 200 && nextCarry(now, goal, lane, a, b, c, d); n++) { CHECK(now.at[b][a] && !now.at[d][c]); now.at[d][c] = now.at[b][a]; now.at[b][a] = 0; }
        CHECK(now.fen() == goal.fen() && n < 70);
        printf("change of sides, %s: %d carries\n", fen, n);
    }
}

int main() {
    formats(); aGame(); tidying(); nonsense(); signs(); lastWord(); screenMoves(); signPawnsGoBack(); changeSides(); handMoves(); wrongThings();
    printf("%d checks of the Bluetooth protocol, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
