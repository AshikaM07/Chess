// Training data for the NNUE (DESIGN.md, Phase 4, "Training data").
//
//   datagen gen --out FILE --seed N --games G [--nodes 5000] [--random-plies 8]
//               [--book FILE.epd] [--hash MB] [--hard-mult 1] [--eval classic]
//       Self-play: G games, one at a time. Each search stops after the
//       first iteration that ends past --nodes (soft) or, mid-iteration, at
//       --hard-mult x --nodes (hard). Writes FILE.tmp as it goes (flushed
//       after each game), then FILE.json (the shard's counts) and renames
//       FILE.tmp to FILE: a FILE exists only once the shard is complete.
//       Deterministic: the same seed, games and settings give the same bytes.
//       --eval nnue searches with the embedded net (DESIGN.md, experiment 2)
//       as the engine does with "setoption name Eval value nnue": a copy of
//       the board with the net attached for each search. The shard's .json
//       then names the eval and the net. The default, classic, writes exactly the
//       bytes it wrote before the option existed.
//   datagen encode IN OUT     lines "FEN | scoreWhite | w/d/b" -> records
//   datagen decode IN         records -> lines "FEN | scoreWhite | w/d/b"
//   datagen label FEN NODES w/d/b OUT
//       Searches FEN for NODES and writes one record with that result (the
//       sign tests: tools/nnue/test_format.py).
//
// Kept positions: from the 16th ply after the start position (counting the
// random plies; for a book line, from the 8th ply after it), not in check,
// best move neither a capture nor a promotion, |score| <= 2000, not a mate
// score. Scores and results are stored from White's point of view.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include "../src/bitboard.h"
#include "../src/nnue.h"
#include "../src/packed.h"
#include "../src/search.h"
#include "../src/tt.h"

namespace {

struct Rng {  // splitmix64: small, fast, the same on every platform
    uint64_t s;
    explicit Rng(uint64_t seed) : s(seed) {}
    uint64_t next() {
        uint64_t z = (s += 0x9E3779B97F4A7C15ULL);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
        return z ^ (z >> 31);
    }
    size_t below(size_t n) { return static_cast<size_t>(next() % n); }
};

constexpr int kKeepFromPlyRandom = 16;
constexpr int kKeepAfterBook = 8;
constexpr int kMaxScore = 2000;
constexpr int kOpeningWindow = 200;
constexpr int kWinScore = 2500, kWinPlies = 8;      // 4 moves each
constexpr int kDrawScore = 10, kDrawPlies = 20;     // 10 moves each
constexpr int kDrawFromFullmove = 80;
constexpr int kMaxPlies = 600;

bool isMateScore(int s) {
    return std::abs(s) > Search::MATE_SCORE - Search::MATE_PLY_THRESHOLD;
}

Packed::Result parseResult(const std::string &s) {
    if (s == "w") return Packed::WHITE_WIN;
    if (s == "b") return Packed::BLACK_WIN;
    return Packed::DRAW;
}
const char *resultName(Packed::Result r) {
    return r == Packed::WHITE_WIN ? "w" : r == Packed::BLACK_WIN ? "b" : "d";
}

std::string trim(const std::string &s) {
    const size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    return s.substr(a, s.find_last_not_of(" \t\r\n") - a + 1);
}

struct Counts {
    uint64_t games = 0, plies = 0, kept = 0;
    uint64_t skipEarly = 0, skipCheck = 0, skipNotQuiet = 0, skipMate = 0, skipScore = 0;
    uint64_t whiteWins = 0, draws = 0, blackWins = 0;
    uint64_t adjudicatedWin = 0, adjudicatedDraw = 0, openingRetries = 0;
    uint64_t nodes = 0;
};

struct Settings {
    uint64_t nodes = 5000;
    int randomPlies = 8;
    std::vector<std::string> book;
    int hashMb = 16;
    uint64_t hardMult = 1;  // hard node limit = hardMult x nodes
    const NNUE::Network *net = nullptr;  // --eval nnue: the embedded net
};

// One node-limited search with the run's eval: classic on the board as it
// is, or the net attached to a copy (as the UCI engine does for each "go").
Search::SearchResult searchMove(const BitBoard &board, const Settings &set, Search::TranspositionTable &tt,
                                Search::History &history) {
    if (!set.net) return Search::searchNodes(board, set.nodes, set.nodes * set.hardMult, tt, history);
    BitBoard withNet = board;
    withNet.attachNet(set.net);
    return Search::searchNodes(withNet, set.nodes, set.nodes * set.hardMult, tt, history);
}

// The opening: a book line, or random legal plies kept only if a short
// search finds the position roughly level. Returns the ply to keep from.
int playOpening(BitBoard &board, Rng &rng, const Settings &set, Search::TranspositionTable &tt,
                Search::History &history, Counts &c) {
    for (;;) {
        if (!set.book.empty()) {
            board.setFromFEN(set.book[rng.below(set.book.size())]);
            return kKeepAfterBook;
        }
        board.setStartPos();
        bool ok = true;
        for (int i = 0; i < set.randomPlies && ok; i++) {
            std::vector<Move> moves = board.generateLegalMoves();
            if (moves.empty()) ok = false;
            else board.makeMove(moves[rng.below(moves.size())]);
        }
        if (ok && !board.generateLegalMoves().empty()) {
            tt.clear();
            history.clear();
            const Search::SearchResult r = searchMove(board, set, tt, history);
            if (std::abs(r.score) <= kOpeningWindow) return kKeepFromPlyRandom;
        }
        c.openingRetries++;
    }
}

struct Pending {
    Packed::Record rec;  // result filled in at the end of the game
};

// Plays one game; appends its kept positions to `out`.
void playGame(Rng &rng, const Settings &set, Search::TranspositionTable &tt, Search::History &history,
              std::vector<Packed::Record> &out, Counts &c) {
    BitBoard board;
    const int keepFrom = playOpening(board, rng, set, tt, history, c);
    const int openingPlies = set.book.empty() ? set.randomPlies : 0;
    tt.clear();
    history.clear();

    std::vector<Packed::Record> kept;
    Packed::Result result = Packed::DRAW;
    int ply = openingPlies;  // plies since the start position (random) or the book position
    int winStreak = 0, winSign = 0, drawStreak = 0;
    for (;;) {
        const std::vector<Move> moves = board.generateLegalMoves();
        const bool inCheck = board.inCheck(board.sideToMove());
        if (moves.empty()) {
            if (inCheck) result = board.sideToMove() == WHITE ? Packed::BLACK_WIN : Packed::WHITE_WIN;
            else result = Packed::DRAW;
            break;
        }
        if (board.repetitionCount() >= 2 || board.halfmoveClock() >= 100 ||
            board.isInsufficientMaterial() || ply - openingPlies >= kMaxPlies) {
            result = Packed::DRAW;
            break;
        }

        const Search::SearchResult r = searchMove(board, set, tt, history);
        c.nodes += r.nodes;
        const int white = Packed::whiteScore(r.score, board.sideToMove());

        // Keep the position?
        if (ply < keepFrom) c.skipEarly++;
        else if (inCheck) c.skipCheck++;
        else if (r.bestMove.isCapture() || r.bestMove.isPromotion()) c.skipNotQuiet++;
        else if (isMateScore(r.score)) c.skipMate++;
        else if (std::abs(r.score) > kMaxScore) c.skipScore++;
        else kept.push_back(Packed::encode(board, white, Packed::DRAW));

        // Adjudication, from White's point of view.
        if (std::abs(white) > kWinScore) {
            const int sign = white > 0 ? 1 : -1;
            winStreak = (sign == winSign) ? winStreak + 1 : 1;
            winSign = sign;
        } else {
            winStreak = 0;
            winSign = 0;
        }
        const int fullmove = ply / 2 + 1;
        drawStreak = (fullmove > kDrawFromFullmove && std::abs(white) < kDrawScore) ? drawStreak + 1 : 0;
        if (winStreak >= kWinPlies) {
            result = winSign > 0 ? Packed::WHITE_WIN : Packed::BLACK_WIN;
            c.adjudicatedWin++;
            break;
        }
        if (drawStreak >= kDrawPlies) {
            result = Packed::DRAW;
            c.adjudicatedDraw++;
            break;
        }

        board.makeMove(r.hasMove ? r.bestMove : moves.front());
        ply++;
        c.plies++;
    }

    for (Packed::Record &rec : kept) rec[28] = result;
    out.insert(out.end(), kept.begin(), kept.end());
    c.kept += kept.size();
    c.games++;
    if (result == Packed::WHITE_WIN) c.whiteWins++;
    else if (result == Packed::BLACK_WIN) c.blackWins++;
    else c.draws++;
}

int cmdGen(int argc, char **argv) {
    std::string out, bookPath;
    uint64_t seed = 1, games = 0;
    Settings set;
    for (int i = 2; i + 1 < argc; i += 2) {
        const std::string k = argv[i], v = argv[i + 1];
        if (k == "--out") out = v;
        else if (k == "--seed") seed = std::strtoull(v.c_str(), nullptr, 10);
        else if (k == "--games") games = std::strtoull(v.c_str(), nullptr, 10);
        else if (k == "--nodes") set.nodes = std::strtoull(v.c_str(), nullptr, 10);
        else if (k == "--random-plies") set.randomPlies = std::atoi(v.c_str());
        else if (k == "--book") bookPath = v;
        else if (k == "--hash") set.hashMb = std::atoi(v.c_str());
        else if (k == "--hard-mult") set.hardMult = std::max<uint64_t>(1, std::strtoull(v.c_str(), nullptr, 10));
        else if (k == "--eval" && v == "classic") set.net = nullptr;
        else if (k == "--eval" && v == "nnue") {
            set.net = NNUE::embedded();
            if (!set.net) {
                std::cerr << "--eval nnue: this build has no embedded net\n";
                return 2;
            }
        } else {
            std::cerr << "unknown option " << k << "\n";
            return 2;
        }
    }
    if (out.empty() || games == 0) {
        std::cerr << "usage: datagen gen --out FILE --seed N --games G [--nodes N] [--random-plies N] [--book FILE] [--hash MB] [--hard-mult N] [--eval classic|nnue]\n";
        return 2;
    }
    if (!bookPath.empty()) {
        std::ifstream in(bookPath);
        for (std::string line; std::getline(in, line);) {
            std::istringstream f(trim(line));
            std::string a, b, c, d;
            if (f >> a >> b >> c >> d) set.book.push_back(a + " " + b + " " + c + " " + d + " 0 1");
        }
        if (set.book.empty()) {
            std::cerr << "no positions in " << bookPath << "\n";
            return 2;
        }
    }

    const std::string tmp = out + ".tmp";
    std::FILE *f = std::fopen(tmp.c_str(), "wb");
    if (!f) {
        std::cerr << "can't write " << tmp << "\n";
        return 1;
    }
    Search::TranspositionTable tt(set.hashMb);
    Search::History history;
    Rng rng(seed);
    Counts c;
    std::vector<Packed::Record> batch;
    for (uint64_t g = 0; g < games; g++) {
        batch.clear();
        playGame(rng, set, tt, history, batch, c);
        for (const Packed::Record &r : batch) std::fwrite(r.data(), 1, r.size(), f);
        std::fflush(f);
    }
    std::fclose(f);

    std::ostringstream json;
    json << "{\"seed\": " << seed << ", \"games\": " << c.games << ", \"nodes_per_move\": " << set.nodes << ", \"hard_mult\": " << set.hardMult
         << ", \"random_plies\": " << (set.book.empty() ? set.randomPlies : 0)
         << ", \"book\": " << (set.book.empty() ? "false" : "true") << ", \"plies\": " << c.plies
         << ", \"positions\": " << c.kept << ", \"skipped_early\": " << c.skipEarly
         << ", \"skipped_check\": " << c.skipCheck << ", \"skipped_not_quiet\": " << c.skipNotQuiet
         << ", \"skipped_mate\": " << c.skipMate << ", \"skipped_score\": " << c.skipScore << ", \"white_wins\": " << c.whiteWins
         << ", \"draws\": " << c.draws << ", \"black_wins\": " << c.blackWins
         << ", \"adjudicated_wins\": " << c.adjudicatedWin << ", \"adjudicated_draws\": " << c.adjudicatedDraw
         << ", \"opening_retries\": " << c.openingRetries << ", \"nodes\": " << c.nodes;
    if (set.net) json << ", \"eval\": \"nnue\", \"net\": \"" << NNUE::embeddedName() << "\"";  // classic: the old bytes
    json << "}";
    {
        std::ofstream side(out + ".json");
        side << json.str() << "\n";
    }
    std::remove(out.c_str());
    if (std::rename(tmp.c_str(), out.c_str()) != 0) {
        std::cerr << "can't rename " << tmp << "\n";
        return 1;
    }
    std::cout << json.str() << std::endl;
    return 0;
}

int cmdEncode(const std::string &in, const std::string &out) {
    std::ifstream src(in);
    std::ofstream dst(out, std::ios::binary);
    int n = 0;
    for (std::string line; std::getline(src, line);) {
        line = trim(line);
        if (line.empty() || line[0] == '#') continue;
        std::vector<std::string> parts;
        std::stringstream ss(line);
        for (std::string p; std::getline(ss, p, '|');) parts.push_back(trim(p));
        BitBoard b;
        if (parts.size() != 3 || !b.setFromFEN(parts[0])) {
            std::cerr << "bad line: " << line << "\n";
            return 1;
        }
        const Packed::Record r = Packed::encode(b, std::atoi(parts[1].c_str()), parseResult(parts[2]));
        dst.write(reinterpret_cast<const char *>(r.data()), r.size());
        n++;
    }
    std::cout << n << " records\n";
    return 0;
}

int cmdDecode(const std::string &in) {
    std::ifstream src(in, std::ios::binary);
    Packed::Record r;
    while (src.read(reinterpret_cast<char *>(r.data()), r.size())) {
        const Packed::Decoded d = Packed::decode(r);
        std::cout << d.fen << " | " << d.scoreWhite << " | " << resultName(d.result) << "\n";
    }
    return 0;
}

int cmdLabel(const std::string &fen, uint64_t nodes, const std::string &res, const std::string &out) {
    BitBoard b;
    if (!b.setFromFEN(fen)) {
        std::cerr << "bad FEN\n";
        return 1;
    }
    Search::TranspositionTable tt(16);
    Search::History history;
    const Search::SearchResult r = Search::searchNodes(b, nodes, nodes * 8, tt, history);
    const Packed::Record rec = Packed::encode(b, Packed::whiteScore(r.score, b.sideToMove()), parseResult(res));
    std::ofstream dst(out, std::ios::binary);
    dst.write(reinterpret_cast<const char *>(rec.data()), rec.size());
    std::cout << "stm score " << r.score << "\n";
    return 0;
}

}  // namespace

int main(int argc, char **argv) {
    const std::string cmd = argc > 1 ? argv[1] : "";
    if (cmd == "gen") return cmdGen(argc, argv);
    if (cmd == "encode" && argc == 4) return cmdEncode(argv[2], argv[3]);
    if (cmd == "decode" && argc == 3) return cmdDecode(argv[2]);
    if (cmd == "label" && argc == 6)
        return cmdLabel(argv[2], std::strtoull(argv[3], nullptr, 10), argv[4], argv[5]);
    std::cerr << "usage: datagen gen|encode|decode|label ... (see the top of tools/datagen.cpp)\n";
    return 2;
}
