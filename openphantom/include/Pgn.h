// SPDX-License-Identifier: MIT
// ============================================================================
//  Pgn.h: a game as a compact record, and as PGN text
// ----------------------------------------------------------------------------
//  Record is what the board keeps of a game, in memory and in flash: 120 bytes
//  and 2 for each half-move, or 968 bytes if somebody has given the players names. Writer turns it into PGN a few bytes at a time, so
//  the text never has to fit into memory.
//
//  Plain C++ without Arduino, so test/native runs it on a desktop.
// ============================================================================
#pragma once
#include <vector>
#include "ChessBoard.h"
#include <stddef.h>
#include <time.h>

namespace pgn {

inline const char* startPos() { return "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1"; }

constexpr int      MAX_MOVES = 400;               // half-moves in one record
constexpr uint32_t CLOCK_SET = 1704067200;        // a clock before 2024 has never been set

enum class Score : uint8_t { Open, White, Black, Draw };
inline const char* scoreText(Score s) {
    static const char* const t[] = { "*", "1-0", "0-1", "1/2-1/2" };
    return t[(int)s & 3];
}

// A move in 16 bits: from 6, to 6, promotion 3, and whether Simon made it.
constexpr uint16_t BY_SIMON = 0x8000;
inline uint16_t pack(const chess::Move& m, bool simon) {
    const char* p = m.promo ? strchr("nbrq", m.promo) : nullptr;
    return (uint16_t)(m.from | m.to << 6 | (p ? p - "nbrq" + 1 : 0) << 12 | (simon ? BY_SIMON : 0));
}
inline chess::Move unpack(uint16_t v) {
    chess::Move m;
    m.from = v & 63; m.to = v >> 6 & 63; m.promo = "\0nbrq\0\0"[v >> 12 & 7];
    return m;
}

struct Record {
    enum : uint8_t { GOES_ON = 1, CONTINUED = 2, NAMED = 4, ONLINE = 8, PRACTICE = 16 };  // flags: a game longer than one record; it has names; played on a server; an exercise
    enum : uint8_t { HUMAN = 1, SIMON = 2 };                  // seats: who has played a side, or both

    uint32_t magic, crc;                          // see GameArchive
    uint32_t id;
    uint32_t date;                                // local time in seconds since 1970, 0 = unknown
    uint16_t count;                               // half-moves
    Score    score;
    chess::Result reason;
    uint8_t  seats[2];                            // white, black
    uint8_t  level[2];                            // Simon's lowest and highest
    uint8_t  flags;
    uint8_t  minutes, bonus;                      // the clock: minutes for the game, seconds a move; 0, 0 = none or another kind
    uint8_t  spare;
    char     fen[92];                             // where it starts
    uint16_t moves[MAX_MOVES];                    // only `count` of them are stored, unless NAMED
    static constexpr int NAME = 24;
    char     names[2][NAME];                      // of the people playing White and Black, "" = unknown; UTF-8

    static constexpr size_t HEAD = 120;
    size_t bytes() const { return flags & NAMED ? sizeof(Record) : HEAD + 2 * count; }

    void start(const chess::Board& b, uint8_t f = 0) {
        memset(this, 0, HEAD);
        flags = f; reason = chess::Result::Ongoing;
        b.fen(fen, sizeof fen);
    }
    // Without quotes, backslashes and control characters, and never cut in the middle of a letter
    void name(bool white, const char* text) {
        char* o = names[!white]; int n = 0;
        while (*text == ' ') text++;
        for (; *text && n < NAME - 1; text++) if ((unsigned char)*text >= ' ' && *text != 127 && *text != '"' && *text != '\\') o[n++] = *text;
        if (*text) { while (n && ((unsigned char)o[n - 1] & 0xC0) == 0x80 && ((unsigned char)*text & 0xC0) == 0x80) n--; if (n && (unsigned char)o[n - 1] >= 0xC0) n--; }
        while (n && o[n - 1] == ' ') n--;
        memset(o + n, 0, NAME - n);
        flags = (uint8_t)(names[0][0] || names[1][0] ? flags | NAMED : flags & ~NAMED);
    }
    void add(const chess::Move& m, bool white, bool simon, int lvl) {
        if (count == MAX_MOVES) return;
        moves[count++] = pack(m, simon);
        seats[!white] |= simon ? SIMON : HUMAN;
        if (!simon) return;
        const uint8_t l = (uint8_t)(lvl + 1);                 // 0 = Simon has not moved yet
        if (!level[0] || l < level[0]) level[0] = l;
        if (l > level[1]) level[1] = l;
    }
};
static_assert(offsetof(Record, moves) == Record::HEAD, "as stored in flash");

inline void dateText(uint32_t t, char out[11]) {
    const time_t v = (time_t)t; struct tm d;
    if (t < CLOCK_SET || !gmtime_r(&v, &d)) { strcpy(out, "\?\?\?\?.\?\?.\?\?"); return; }
    snprintf(out, 11, "%04u.%02u.%02u", (d.tm_year + 1900u) % 10000, (d.tm_mon + 1u) % 100, d.tm_mday % 100u);
}
// "Simon 5", or "Simon 3-5" if the level was changed during the game.
inline void simonText(const Record& r, char out[16]) {
    if (!r.level[0]) strcpy(out, "Simon");
    else if (r.level[0] == r.level[1]) snprintf(out, 16, "Simon %d", r.level[0] - 1);
    else snprintf(out, 16, "Simon %d-%d", r.level[0] - 1, r.level[1] - 1);
}
inline void playerText(const Record& r, bool white, char out[44]) {
    char simon[16]; simonText(r, simon);
    // Against Simon there is one person, whatever colour the name was given for
    const bool named = r.flags & Record::NAMED;
    const char* who = !named ? "" : r.names[!white][0] ? r.names[!white] : r.seats[white] == Record::SIMON ? r.names[white] : "";
    if (!*who) who = "Human";
    switch (r.seats[!white]) {
        case Record::HUMAN: strcpy(out, who); break;
        case Record::SIMON: strcpy(out, simon); break;
        case Record::HUMAN | Record::SIMON: snprintf(out, 44, "%s and %s", who, simon); break;
        default: strcpy(out, "?");
    }
}

// Standard algebraic notation of a legal move. Returns its length, at most 7 ("Qa1xb2#", "axb8=Q#").
inline int san(const chess::Board& b, const chess::Move& m, char out[8]) {
    char* o = out;
    const char piece = (char)toupper((unsigned char)b.at(m.from));
    if (b.isCastling(m)) o += snprintf(o, 6, "%s", m.to > m.from ? "O-O" : "O-O-O");
    else {
        const bool takes = b.captureSquare(m) >= 0;
        if (piece != 'P') {
            *o++ = piece;
            // Others of its kind that could go there: name the file, else the rank, else both.
            bool other = false, sameFile = false, sameRank = false;
            for (int s = 0; s < 64; s++) {
                chess::Move t = m; t.from = (uint8_t)s;
                if (s == m.from || b.at(s) != b.at(m.from) || !b.legal(t)) continue;
                other = true;
                sameFile |= chess::fileOf(s) == chess::fileOf(m.from);
                sameRank |= chess::rankOf(s) == chess::rankOf(m.from);
            }
            if (other && (!sameFile || sameRank)) *o++ = (char)('a' + chess::fileOf(m.from));
            if (sameFile) *o++ = (char)('1' + chess::rankOf(m.from));
        } else if (takes) *o++ = (char)('a' + chess::fileOf(m.from));
        if (takes) *o++ = 'x';
        chess::squareName(m.to, o); o += 2;
        if (m.promo) { *o++ = '='; *o++ = (char)toupper((unsigned char)m.promo); }
    }
    chess::Board t(b); t.apply(m);
    if (t.inCheck()) *o++ = t.moves(nullptr, 0) ? '+' : '#';
    *o = 0;
    return (int)(o - out);
}

// A move as people write it: "Nf3", "exd5", "0-0", "e8=Q", "Nbd7", also "e2e4". Checks, capture signs and
// "e.p." do not matter. Piece letters in English, or in German where they differ: S L T D.
// Returns how many legal moves it can mean; only with 1 is m the one.
inline int readSan(const chess::Board& b, const char* text, chess::Move& m) {
    char t[12]; int n = 0;
    for (const char* s = text; *s && n < 11; s++) if (!strchr(" x:+#!?=-.()", *s)) t[n++] = *s == '0' ? 'O' : *s;
    t[n] = 0;
    if (n > 4 && !strcmp(t + n - 2, "ep")) t[n -= 2] = 0;
    chess::Move all[218];
    int count = b.moves(all, 218);
    if (count > 218) count = 218;                              // with more queens than a game can have
    int found = 0;
    if (!strcasecmp(t, "OO") || !strcasecmp(t, "OOO")) {
        for (int i = 0; i < count; i++) if (b.isCastling(all[i]) && (all[i].to > all[i].from) == (n == 2)) { m = all[i]; found++; }
        return found;
    }
    auto letter = [](char c) -> char { switch (c) { case 'S': return 'N'; case 'L': return 'B'; case 'T': return 'R'; case 'D': return 'Q'; default: return c && strchr("KQRBN", c) ? c : 0; } };
    char promo = 0;
    if (n > 2 && !(t[n - 1] >= '1' && t[n - 1] <= '8')) {      // a letter at the end; a small one may be English only
        const char c = t[n - 1] >= 'a' && t[n - 1] <= 'z' ? (char)(t[n - 1] - 32) : t[n - 1];
        if (!(promo = letter(c)) || promo == 'K') return 0;
        promo = (char)(promo + 32); t[--n] = 0;
    }
    const char* p = t;
    const char piece = letter(*p) ? letter(*p++) : 'P';
    const int left = (int)strlen(p);
    if (left < 2 || left > 4) return 0;
    const int to = chess::parseSquare(p + left - 2);
    if (to < 0) return 0;
    int file = -1, rank = -1;
    for (int i = 0; i < left - 2; i++) {
        if (p[i] >= 'a' && p[i] <= 'h') file = p[i] - 'a'; else if (p[i] >= '1' && p[i] <= '8') rank = p[i] - '1'; else return 0;
    }
    for (int i = 0; i < count; i++) {
        const chess::Move& c = all[i];
        // Both squares given, "e1g1": any piece
        if ((char)toupper((unsigned char)b.at(c.from)) != piece && !(piece == 'P' && file >= 0 && rank >= 0)) continue;
        if (c.to != to || (file >= 0 && chess::fileOf(c.from) != file) || (rank >= 0 && chess::rankOf(c.from) != rank)) continue;
        if (c.promo && c.promo != (promo ? promo : 'q')) continue;
        if (promo && !c.promo) continue;
        m = c; found++;
    }
    return found;
}

// Is half-move number i of the record, counted from 0, the one in the text? In either notation, like above.
inline bool isMove(const Record& r, int i, const char* text) {
    if (i < 0 || i >= r.count) return false;
    chess::Board b;
    if (!b.setFen(r.fen)) return false;
    for (int k = 0; k < i; k++) b.apply(unpack(r.moves[k]));
    chess::Move m;
    if (!chess::parseMove(text, m) && readSan(b, text, m) != 1) return false;
    if (b.needsPromotion(m) && !m.promo) m.promo = 'q';
    const chess::Move was = unpack(r.moves[i]);
    return m.from == was.from && m.to == was.to && m.promo == was.promo;
}

// Reads the first game of a PGN: moves, players, start position. Comments, variations, numbers and
// signs are skipped. False if a move makes no sense; then `bad` says where, "12. Nxd4".
struct Reader {
    chess::Board start;
    std::vector<uint16_t> moves;
    char title[72] = "", bad[32] = "";

    bool read(const char* s) {
        char white[24] = "", black[24] = "", date[5] = "", fen[96] = "";
        for (;;) {                                     // [Name "value"]
            while (*s && (unsigned char)*s <= ' ') s++;
            if (!strncmp(s, "\xEF\xBB\xBF", 3)) { s += 3; continue; }
            if (*s != '[') break;
            auto value = [&](const char* name, char* out, size_t n) {
                const size_t l = strlen(name);
                if (strncmp(s + 1, name, l) || s[l + 1] != ' ') return;
                const char* q = strchr(s, '"');
                size_t i = 0;
                if (q) for (q++; *q && *q != '"' && *q != '\n' && i < n - 1; q++) if ((unsigned char)*q >= ' ') out[i++] = *q;
                while (i && ((unsigned char)out[i - 1] & 0xC0) == 0x80 && *q != '"') i--;       // not half a letter at the end
                if (i && (unsigned char)out[i - 1] >= 0xC0) i--;
                out[i] = 0;
            };
            value("White", white, sizeof white); value("Black", black, sizeof black); value("Date", date, sizeof date); value("FEN", fen, sizeof fen);
            while (*s && *s != '\n') s++;
        }
        start = chess::Board();
        if (*fen && !start.setFen(fen)) { strcpy(bad, "FEN"); return false; }
        const bool year = date[0] >= '0' && date[0] <= '9';
        if (*white || *black) snprintf(title, sizeof title, "%s - %s%s%s", *white ? white : "?", *black ? black : "?", year ? ", " : "", year ? date : "");
        else strcpy(title, "Game from a file");

        chess::Board b = start;
        moves.clear();
        int depth = 0;
        while (*s) {
            const char c = *s;
            if (c == '{') { while (*s && *s != '}') s++; if (*s) s++; continue; }
            if (c == ';' || (c == '%' && s[-1] == '\n')) { while (*s && *s != '\n') s++; continue; }
            if (c == '(') { depth++; s++; continue; }
            if (c == ')') { if (depth) depth--; s++; continue; }
            if ((unsigned char)c <= ' ' || c == '.') { s++; continue; }
            if (c == '[' && !depth) break;             // the next game
            char w[16]; size_t n = 0;
            const char* from = s;
            while (*s && (unsigned char)*s > ' ' && !strchr("{}();.", *s)) { if (n < sizeof w - 1) w[n++] = *s; s++; }
            w[n] = 0;
            if (s == from) { s++; continue; }
            if (depth || *w == '$' || *w == '!' || *w == '?' || strspn(w, "0123456789") == n) continue;
            if (!strcmp(w, "*") || !strcmp(w, "1-0") || !strcmp(w, "0-1") || !strncmp(w, "1/2", 3)) break;
            chess::Move m;
            if (moves.size() >= MAX_MOVES || readSan(b, w, m) != 1) { snprintf(bad, sizeof bad, "%d%s %s", (int)moves.size() / 2 + 1, moves.size() % 2 ? "..." : ".", w); return false; }
            moves.push_back(pack(m, false));
            b.apply(m);
        }
        if (moves.empty()) strcpy(bad, "no moves");
        return !moves.empty();
    }
};

// A chess clock written as people do: "10+5" is ten minutes and five seconds for each move, "0.5" half a minute
inline bool readClock(const char* t, uint32_t& time_ms, uint32_t& bonus_ms) {
    char* end;
    const double minutes = strtod(t, &end);
    double seconds = 0;
    if (end == t || *t < '0' || *t > '9') return false;
    if (*end == '+') { const char* p = end + 1; if (*p < '0' || *p > '9') return false; seconds = strtod(p, &end); }
    if (*end || !(minutes >= 0.1 && minutes <= 600) || !(seconds >= 0 && seconds <= 600)) return false;
    time_ms = (uint32_t)(minutes * 60000 + 0.5); bonus_ms = (uint32_t)(seconds * 1000 + 0.5);
    return true;
}

// The text of one game. The record must stay in place until it is finished.
class Writer {
public:
    explicit Writer(const Record& r) : r_(&r) {}

    // Writes up to `max` bytes, as many as there are. 0 = finished.
    size_t fill(char* out, size_t max) {
        size_t n = 0;
        while (n < max) {
            if (!text_[at_]) { if (!next()) break; continue; }
            out[n++] = text_[at_++];
        }
        return n;
    }

private:
    static constexpr int WIDTH = 79;
    const Record* r_;
    chess::Board  b_;
    char  text_[128] = "";                        // the piece being written
    int   at_ = 0, step_ = 0, ply_ = 0, column_ = 0;
    bool  number_ = true;                         // Black's move needs its number too

    // One tag, one move or the end at a time.
    bool next() {
        char v[44]; at_ = 0; text_[0] = 0;
        const bool white = b_.whiteToMove();
        switch (step_++) {
            case 0: tag("Event", "Casual game"); return true;
            case 1: tag("Site", "OpenPhantom board"); return true;
            case 2: dateText(r_->date, v); tag("Date", v); return true;
            case 3: tag("Round", "-"); return true;
            case 4: playerText(*r_, true, v);  tag("White", v); return true;
            case 5: playerText(*r_, false, v); tag("Black", v); return true;
            case 6: tag("Result", scoreText(r_->score)); return true;
            case 7: if (strcmp(r_->fen, startPos())) tag("SetUp", "1"); return true;
            case 8: if (strcmp(r_->fen, startPos())) tag("FEN", r_->fen); return true;
            case 9: {
                int n = 0;
                if (r_->minutes) n = snprintf(text_, sizeof text_, r_->bonus ? "[TimeControl \"%d+%d\"]\n" : "[TimeControl \"%d\"]\n", r_->minutes * 60, r_->bonus);
                if (r_->reason == chess::Result::Time) snprintf(text_ + n, sizeof text_ - n, "[Termination \"time forfeit\"]\n");
                return true;
            }
            case 10: strcpy(text_, "\n"); if (!b_.setFen(r_->fen)) ply_ = r_->count; return true;
            case 11: if (r_->flags & Record::CONTINUED) words("{The beginning is in the game before this one}"); return true;
            case 12: {
                if (ply_ >= r_->count) return true;
                const uint16_t p = r_->moves[ply_]; const chess::Move m = unpack(p);
                if (!b_.legal(m)) return true;                          // cannot be, but never print nonsense
                char line[64]; int n = 0;
                if (ply_ > 1 && (r_->moves[ply_ - 2] ^ p) & BY_SIMON) { // somebody else goes on for this side
                    simonText(*r_, v);
                    n = snprintf(line, sizeof line, "{%s takes over} ", p & BY_SIMON ? v : "Human");
                    number_ = true;
                }
                if (white || number_) n += snprintf(line + n, sizeof line - n, "%u%s ", (unsigned)b_.fullmoves(), white ? "." : "...");
                san(b_, m, line + n);
                words(line);
                b_.apply(m); ply_++; number_ = false; step_--;
                return true;
            }
            case 13: {
                static const char* const why[] = { "", "", "{Stalemate} ", "{Draw by repetition} ", "{Draw by the fifty-move rule} ", "{Not enough material} ", "{Time is up} ", "", "{Draw agreed} " };
                char line[64];
                snprintf(line, sizeof line, "%s%s", r_->flags & Record::GOES_ON ? "{The game goes on in the next one} " : why[(int)r_->reason % 9], scoreText(r_->score));
                words(line);
                return true;
            }
            case 14: strcpy(text_, "\n\n"); return true;
        }
        return false;
    }
    void tag(const char* name, const char* value) { snprintf(text_, sizeof text_, "[%s \"%s\"]\n", name, value); }

    // Append words, each on a new line if this one is full.
    void words(const char* s) {
        char* o = text_;
        while (*s) {
            const int n = (int)strcspn(s, " ");
            if (column_ && column_ + 1 + n > WIDTH) { *o++ = '\n'; column_ = 0; }
            if (column_) { *o++ = ' '; column_++; }
            memcpy(o, s, n); o += n; column_ += n; s += n;
            while (*s == ' ') s++;
        }
        *o = 0;
    }
};

} // namespace pgn
