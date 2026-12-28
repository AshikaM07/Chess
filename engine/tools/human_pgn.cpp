#include "human_pgn.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>

#include "bitboard.h"
#include "packed.h"
#include "san.h"

namespace Human {

const char *reasonName(Reason r) {
    static const char *kNames[] = {"ok",         "not_blitz_or_rapid", "bot",      "termination",
                                   "time_control", "not_standard",     "band",     "no_id",
                                   "no_clock",   "bad_move",           "bad_result"};
    static_assert(sizeof(kNames) / sizeof(kNames[0]) == static_cast<size_t>(Reason::COUNT));
    return kNames[static_cast<int>(r)];
}

namespace {

const std::string *get(const std::map<std::string, std::string> &h, const char *key) {
    const auto it = h.find(key);
    return it == h.end() ? nullptr : &it->second;
}

bool startsWith(const std::string &s, const char *prefix) { return s.rfind(prefix, 0) == 0; }

bool readInt(const std::string &s, int &out) {
    if (s.empty() || s.size() > 6) return false;
    for (char c : s)
        if (!std::isdigit(static_cast<unsigned char>(c))) return false;
    out = std::atoi(s.c_str());
    return true;
}

void put16(Record &r, int at, int v) {
    const int c = std::clamp(v, 0, 65535);
    r[at] = static_cast<uint8_t>(c & 0xff);
    r[at + 1] = static_cast<uint8_t>(c >> 8);
}

bool isResultToken(const std::string &t) { return t == "1-0" || t == "0-1" || t == "1/2-1/2" || t == "*"; }

// The last whitespace-separated token of the move text (outside comments).
std::string lastToken(const std::string &movetext) {
    const size_t end = movetext.find_last_not_of(" \t\r\n");
    if (end == std::string::npos) return "";
    const size_t space = movetext.find_last_of(" \t\r\n}", end);
    const size_t start = space == std::string::npos ? 0 : space + 1;
    return movetext.substr(start, end - start + 1);
}

}  // namespace

int parseClock(const std::string &s) {
    // h:mm:ss with an optional fraction.
    int h = 0, m = 0, sec = 0;
    const size_t c1 = s.find(':');
    if (c1 == std::string::npos) return -1;
    const size_t c2 = s.find(':', c1 + 1);
    if (c2 == std::string::npos) return -1;
    std::string secs = s.substr(c2 + 1);
    const size_t dot = secs.find('.');
    if (dot != std::string::npos) secs = secs.substr(0, dot);
    if (!readInt(s.substr(0, c1), h) || !readInt(s.substr(c1 + 1, c2 - c1 - 1), m) || !readInt(secs, sec)) return -1;
    if (m > 59 || sec > 59) return -1;
    return h * 3600 + m * 60 + sec;
}

Reason checkHeaders(const std::map<std::string, std::string> &h, const Filter &filter, HeaderInfo &info) {
    info = HeaderInfo{};
    const std::string *event = get(h, "Event");
    if (!event) return Reason::NOT_BLITZ_OR_RAPID;
    if (startsWith(*event, "Rated Rapid")) info.rapid = true;
    else if (!startsWith(*event, "Rated Blitz")) return Reason::NOT_BLITZ_OR_RAPID;

    for (const char *t : {"WhiteTitle", "BlackTitle"})
        if (const std::string *title = get(h, t); title && *title == "BOT") return Reason::BOT;

    const std::string *term = get(h, "Termination");
    if (!term || (*term != "Normal" && *term != "Time forfeit")) return Reason::TERMINATION;
    info.timeForfeit = *term == "Time forfeit";

    const std::string *tc = get(h, "TimeControl");
    if (!tc) return Reason::TIME_CONTROL;
    const size_t plus = tc->find('+');
    if (plus == std::string::npos || !readInt(tc->substr(0, plus), info.base) ||
        !readInt(tc->substr(plus + 1), info.inc) || info.base <= 0)
        return Reason::TIME_CONTROL;

    if (get(h, "Variant") || get(h, "SetUp") || get(h, "FEN")) return Reason::NOT_STANDARD;

    const std::string *we = get(h, "WhiteElo"), *be = get(h, "BlackElo");
    if (!we || !be || !readInt(*we, info.whiteElo) || !readInt(*be, info.blackElo)) return Reason::BAND;
    for (size_t i = 0; i < filter.bands.size(); i++) {
        const int c = filter.bands[i];
        if (std::abs(info.whiteElo - c) <= filter.width && std::abs(info.blackElo - c) <= filter.width) {
            info.band = static_cast<int>(i);
            break;
        }
    }
    if (info.band < 0) return Reason::BAND;

    // Site: "https://lichess.org/AbCdEfGh".
    const std::string *site = get(h, "Site");
    if (!site) return Reason::NO_ID;
    const size_t slash = site->find_last_of('/');
    info.id = slash == std::string::npos ? "" : site->substr(slash + 1);
    if (info.id.size() != 8) return Reason::NO_ID;
    return Reason::OK;
}

Reason extractGame(const Game &game, const HeaderInfo &info, const Filter &filter, std::vector<Record> &out) {
    const std::string *res = get(game.headers, "Result");
    Packed::Result result;
    if (res && *res == "1-0") result = Packed::WHITE_WIN;
    else if (res && *res == "0-1") result = Packed::BLACK_WIN;
    else if (res && *res == "1/2-1/2") result = Packed::DRAW;
    else return Reason::BAD_RESULT;

    // Tokens: SAN moves, each followed by a { ... [%clk h:mm:ss] ... } comment.
    struct Ply {
        std::string san;
        int clock = -1;  // the mover's time left after the move
    };
    std::vector<Ply> plies;
    const std::string &t = game.movetext;
    size_t i = 0;
    while (i < t.size()) {
        const char c = t[i];
        if (std::isspace(static_cast<unsigned char>(c))) {
            i++;
        } else if (c == '{') {
            const size_t close = t.find('}', i);
            if (close == std::string::npos) return Reason::BAD_RESULT;
            const std::string comment = t.substr(i + 1, close - i - 1);
            const size_t clk = comment.find("[%clk ");
            if (clk != std::string::npos && !plies.empty()) {
                const size_t end = comment.find(']', clk);
                if (end != std::string::npos) plies.back().clock = parseClock(comment.substr(clk + 6, end - clk - 6));
            }
            i = close + 1;
        } else {
            size_t j = i;
            while (j < t.size() && !std::isspace(static_cast<unsigned char>(t[j])) && t[j] != '{') j++;
            std::string tok = t.substr(i, j - i);
            i = j;
            if (tok.empty() || isResultToken(tok) || tok[0] == '$') continue;
            // Move numbers: "12." or "12..." (possibly glued to the move: "12.e4").
            const size_t digits = tok.find_first_not_of("0123456789");
            if (digits != std::string::npos && digits > 0 && tok[digits] == '.') {
                const size_t after = tok.find_first_not_of('.', digits);
                if (after == std::string::npos) continue;
                tok = tok.substr(after);
            }
            plies.push_back({tok, -1});
        }
    }
    if (plies.empty()) return Reason::BAD_RESULT;
    for (const Ply &p : plies)
        if (p.clock < 0) return Reason::NO_CLOCK;

    std::vector<Record> records;
    BitBoard b;
    b.setStartPos();
    int left[2] = {info.base, info.base};  // each side's time left before its next move
    for (size_t k = 0; k < plies.size(); k++) {
        const int ply = static_cast<int>(k) + 1;
        const Color mover = b.sideToMove();
        const std::vector<Move> legal = b.generateLegalMoves();
        Move m;
        if (San::fromSan(b, legal, plies[k].san, m) != San::Read::OK) return Reason::BAD_MOVE;
        if (ply > filter.skipPlies) {
            Record r{};
            const Packed::Record board = Packed::encode(b, 0, result);
            std::copy(board.begin(), board.end(), r.begin());
            const int promo = m.isPromotion() ? static_cast<int>(m.promoType()) : 0;
            put16(r, 32, m.from() | m.to() << 6 | promo << 12);
            const bool white = mover == WHITE;
            put16(r, 34, white ? info.whiteElo : info.blackElo);
            put16(r, 36, white ? info.blackElo : info.whiteElo);
            put16(r, 38, left[mover]);
            put16(r, 40, left[mover ^ 1]);
            put16(r, 42, std::max(0, left[mover] - plies[k].clock + info.inc));
            put16(r, 44, info.base);
            put16(r, 46, info.inc);
            r[48] = static_cast<uint8_t>(info.band);
            r[49] = static_cast<uint8_t>((info.rapid ? 1 : 0) | (info.timeForfeit ? 2 : 0));
            put16(r, 50, ply);
            for (int c = 0; c < 8; c++) r[52 + c] = static_cast<uint8_t>(info.id[c]);
            records.push_back(r);
        }
        left[mover] = plies[k].clock;
        b.makeMove(m);
    }
    out.insert(out.end(), records.begin(), records.end());
    return Reason::OK;
}

bool Reader::next(Game &game) {
    game = Game{};
    if (!readPosSet_) {
        readPos_ = offset_;
        readPosSet_ = true;
    }
    bool inMoves = false;
    bool started = false;
    std::string line;
    auto take = [&](const std::string &l, uint64_t start) -> bool {
        // A header line: "[Key "Value"]".
        if (!l.empty() && l[0] == '[') {
            if (inMoves) return false;  // the next game begins
            if (!started) {
                started = true;
                game.startOffset = start;
            }
            const size_t sp = l.find(' ');
            const size_t q1 = l.find('"');
            const size_t q2 = l.rfind('"');
            if (sp != std::string::npos && q1 != std::string::npos && q2 > q1)
                game.headers[l.substr(1, sp - 1)] = l.substr(q1 + 1, q2 - q1 - 1);
            return true;
        }
        if (started && l.find_first_not_of(" \t\r") != std::string::npos) {
            inMoves = true;
            game.movetext += l;
            game.movetext += ' ';
        }
        return true;
    };
    if (!pending_.empty()) {
        take(pending_, pendingStart_);
        pending_.clear();
    }
    while (true) {
        const uint64_t lineStart = readPos_;
        if (!std::getline(in_, line)) {
            // End of input: the game counts only if its result was read.
            if (started && inMoves && isResultToken(lastToken(game.movetext))) {
                game.endOffset = readPos_;
                offset_ = readPos_;
                return true;
            }
            return false;
        }
        readPos_ += line.size() + (in_.eof() ? 0 : 1);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (!take(line, lineStart)) {
            pending_ = line;
            pendingStart_ = lineStart;
            game.endOffset = lineStart;
            offset_ = lineStart;
            if (!isResultToken(lastToken(game.movetext))) {
                // A game without its result (shouldn't happen mid-file): skip it.
                game = Game{};
                inMoves = started = false;
                take(pending_, pendingStart_);
                pending_.clear();
                continue;
            }
            return true;
        }
    }
}

}  // namespace Human
