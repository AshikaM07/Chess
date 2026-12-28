#include "uci.h"
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>
#include "bench.h"
#include "bitboard.h"
#include "nnue.h"
#include "san.h"
#include "search.h"

namespace UCI {
namespace {

constexpr const char *kStartFen = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1";

BitBoard g_board;
std::thread g_searchThread;
std::atomic<bool> g_stop{false};
// One per game: kept across moves (the previous search's entries cover the
// subtree the next one starts in), cleared on "ucinewgame". See DESIGN.md.
Search::TranspositionTable g_tt;
// History heuristic, also one per game (see Search::History).
Search::History g_history;

// Sets the stop flag and waits for a running search to notice and return
// (it prints its own "bestmove" before exiting) -- what "stop" and "quit"
// both need, and what "go"/"ucinewgame" need first if a previous search
// is somehow still active.
void stopAndJoin() {
    g_stop.store(true, std::memory_order_relaxed);
    if (g_searchThread.joinable()) g_searchThread.join();
}

void handlePosition(std::istringstream &iss) {
    std::string token;
    iss >> token;

    std::string fen;
    if (token == "startpos") {
        fen = kStartFen;
        if (!(iss >> token)) token.clear();
    } else if (token == "fen") {
        std::vector<std::string> parts;
        while (iss >> token && token != "moves") parts.push_back(token);
        for (size_t i = 0; i < parts.size(); i++) {
            if (i) fen += ' ';
            fen += parts[i];
        }
    }

    if (!fen.empty()) g_board.setFromFEN(fen);

    if (token == "moves") {
        while (iss >> token) {
            for (const Move &m : g_board.generateLegalMoves()) {
                if (moveToUCI(m) == token) {
                    g_board.makeMove(m);
                    break;
                }
            }
        }
    }
}

// The "Move Overhead" option (ms), copied into every search's limits.
int g_moveOverheadMs = 50;
constexpr int kMaxMultiPV = 10;
int g_multiPV = 1;  // the UCI "MultiPV" option (see Search::Limits)

// The "Eval" option (DESIGN.md, "NNUE in the search"): nnue by default since the
// net passed its SPRT (LOG.md); a build without a net (the website's ply.wasm)
// stays classic. The net is attached to each search's own copy of the board and
// to bench's boards; g_board itself never has one.
bool g_nnue = true;
const NNUE::Network *evalNet() { return g_nnue ? NNUE::embedded() : nullptr; }

Search::Limits parseGo(std::istringstream &iss) {
    Search::Limits limits;
    limits.moveOverheadMs = g_moveOverheadMs;
    limits.multiPV = g_multiPV;
    std::string token;
    while (iss >> token) {
        if (token == "depth") iss >> limits.depth;
        else if (token == "movetime") iss >> limits.movetimeMs;
        else if (token == "wtime") iss >> limits.wtimeMs;
        else if (token == "btime") iss >> limits.btimeMs;
        else if (token == "winc") iss >> limits.wincMs;
        else if (token == "binc") iss >> limits.bincMs;
        else if (token == "movestogo") iss >> limits.movesToGo;
        else if (token == "infinite") limits.infinite = true;
    }
    return limits;
}

void handleGo(std::istringstream &iss) {
    stopAndJoin();  // in case a previous search is somehow still running
    Search::Limits limits = parseGo(iss);
    g_stop.store(false, std::memory_order_relaxed);
    BitBoard board = g_board;
    board.attachNet(evalNet());
    g_searchThread =
        std::thread(Search::think, board, limits, std::ref(g_stop), std::ref(g_tt),
                                 std::ref(g_history));
}

}  // namespace


std::string sanLine(const BitBoard &board, const std::vector<std::string> &uci) {
    BitBoard b = board;  // never touches the caller's board
    std::string line = "san";
    for (const std::string &u : uci) {
        const std::vector<Move> legal = b.generateLegalMoves();
        const Move *found = nullptr;
        for (const Move &m : legal) {
            if (moveToUCI(m) == u) {
                found = &m;
                break;
            }
        }
        if (!found) break;
        line += ' ';
        line += San::toSan(b, *found, legal);
    }
    return line;
}

std::string fromSanLine(const BitBoard &board, const std::vector<std::string> &san) {
    BitBoard b = board;  // never touches the caller's board
    std::string line = "fromsan";
    for (size_t i = 0; i < san.size(); i++) {
        const std::vector<Move> legal = b.generateLegalMoves();
        Move found;
        const San::Read r = San::fromSan(b, legal, san[i], found);
        if (r != San::Read::OK) {
            line += " error " + std::to_string(i + 1) + (r == San::Read::AMBIGUOUS ? " ambiguous " : " illegal ") + san[i];
            return line;
        }
        line += ' ';
        line += moveToUCI(found);
        b.makeMove(found);
    }
    return line;
}

std::string legalMovesLine(const BitBoard &board) {
    BitBoard b = board;  // generateLegalMoves makes and unmakes moves
    const std::vector<Move> moves = b.generateLegalMoves();
    const bool check = b.inCheck(b.sideToMove());
    const char *status = "ongoing";
    if (moves.empty()) status = check ? "checkmate" : "stalemate";
    else if (b.isInsufficientMaterial()) status = "insufficient";
    else if (b.repetitionCount() >= 2) status = "repetition";
    else if (b.halfmoveClock() >= 100) status = "fifty";

    std::string line = "legalmoves status ";
    line += status;
    line += check ? " check yes fen " : " check no fen ";
    line += b.toFEN();
    line += " moves";
    if (std::string(status) == "ongoing") {
        for (const Move &m : moves) {
            line += ' ';
            line += moveToUCI(m);
        }
    }
    return line;
}

void init() { g_board.setStartPos(); }

bool handle(const std::string &line) {
    std::istringstream iss(line);
    std::string cmd;
    iss >> cmd;

    if (cmd == "uci") {
        // The embedded net's tag in the name ("Ply (net 432d1a6d)"): a new net
        // is a new name, everywhere the engine runs (DESIGN.md, "The net on
        // the website": versioning). A build without a net is plain "Ply".
        std::string netTag = NNUE::embedded() ? NNUE::embeddedName() : "";
        if (netTag.rfind("ply-", 0) == 0) netTag.erase(0, 4);
        if (netTag.size() > 5 && netTag.compare(netTag.size() - 5, 5, ".nnue") == 0) netTag.erase(netTag.size() - 5);
        std::cout << "id name Ply" << (netTag.empty() ? "" : " (net " + netTag + ")") << "\n";
        std::cout << "id author Ashika Maji\n";
        std::cout << "option name Hash type spin default "
                  << Search::TranspositionTable::kDefaultMb << " min 1 max "
                  << Search::TranspositionTable::kMaxMb << "\n";
        std::cout << "option name Move Overhead type spin default 50 min 0 max 1000\n";
        std::cout << "option name MultiPV type spin default 1 min 1 max " << kMaxMultiPV << "\n";
        // Only in a build with a net (not the website's ply.wasm).
        if (NNUE::embedded()) std::cout << "option name Eval type combo default nnue var classic var nnue\n";
        std::cout << "uciok\n" << std::flush;
    } else if (cmd == "isready") {
        std::cout << "readyok\n" << std::flush;
    } else if (cmd == "setoption") {
        // "setoption name <name> value <value>"; names can have spaces
        // ("Move Overhead"), so everything between "name" and "value"
        // is the name.
        std::string token, name, value;
        bool inName = false;
        while (iss >> token) {
            if (token == "name") {
                inName = true;
            } else if (token == "value") {
                inName = false;
                iss >> value;
            } else if (inName) {
                name += (name.empty() ? "" : " ") + token;
            }
        }
        if (name == "Hash" && !value.empty()) {
            stopAndJoin();
            g_tt.resize(std::clamp(std::atoi(value.c_str()), 1, Search::TranspositionTable::kMaxMb));
        } else if (name == "Move Overhead" && !value.empty()) {
            g_moveOverheadMs = std::clamp(std::atoi(value.c_str()), 0, 1000);
        } else if (name == "MultiPV" && !value.empty()) {
            g_multiPV = std::clamp(std::atoi(value.c_str()), 1, kMaxMultiPV);
        } else if (name == "Eval" && value == "classic") {
            g_nnue = false;
        } else if (name == "Eval" && value == "nnue") {
            g_nnue = true;
            if (!NNUE::embedded()) std::cout << "info string no net in this build: Eval stays classic\n" << std::flush;
        }
    } else if (cmd == "ucinewgame") {
        stopAndJoin();
        g_board.setStartPos();
        g_tt.clear();
        g_history.clear();
    } else if (cmd == "position") {
        handlePosition(iss);
    } else if (cmd == "go") {
        handleGo(iss);
    } else if (cmd == "stop") {
        stopAndJoin();
    } else if (cmd == "bench") {
        // Depth 5, now that bench measures alpha-beta (Week 3) rather
        // than the unpruned reference negamax: pruning makes depth 5
        // quick again (~6s for all 50 positions). The old depth-4
        // unpruned-negamax count (82,139,873 nodes) stays in
        // docs/LOG.md as the historical reference -- it's a different
        // algorithm now, not a smaller/faster version of the same one.
        int depth = 5;
        iss >> depth;
        // Optional "-feature" tokens switch one search feature off, to
        // measure it in a single binary (e.g. "bench 5 -pvs").
        // Stop any running search first: bench and a search share the
        // search's global state, and running both at once gave wrong node
        // counts and, in the WASM build, Aborted(OOM).
        stopAndJoin();
        Search::Features features;
        for (std::string tok; iss >> tok;) {
            if (tok == "-pvs") features.pvs = false;
            if (tok == "-null") features.nullMove = false;
            if (tok == "-lmr") features.lmr = false;
            if (tok == "-rfp") features.reverseFutility = false;
            if (tok == "-futility") features.futility = false;
            if (tok == "-aspiration") features.aspiration = false;
            if (tok == "-repetition") features.repetition = false;
        }
        Bench::run(depth, features, evalNet());
    } else if (cmd == "legalmoves") {
        // Not UCI: the web app's rules (see legalMovesLine). Reads g_board,
        // which a running search doesn't touch (it searches its own copy),
        // so this answers mid-search too. One write, so the line can't
        // interleave with the search thread's output.
        std::cout << legalMovesLine(g_board) + "\n" << std::flush;
    } else if (cmd == "san") {
        // Not UCI: SAN for moves from the current position (sanLine). Like
        // legalmoves, it reads g_board only, so it answers mid-search.
        std::vector<std::string> moves;
        for (std::string tok; iss >> tok;) moves.push_back(tok);
        std::cout << sanLine(g_board, moves) + "\n" << std::flush;
    } else if (cmd == "fromsan") {
        // Not UCI: SAN (as written in a PGN) to UCI from the current
        // position (fromSanLine). Reads g_board only, like san.
        std::vector<std::string> moves;
        for (std::string tok; iss >> tok;) moves.push_back(tok);
        std::cout << fromSanLine(g_board, moves) + "\n" << std::flush;
    } else if (cmd == "d") {
        // Not part of the UCI spec, but a near-universal engine
        // convention (Stockfish, etc.) for eyeballing board state
        // during manual testing -- e.g. confirming a castling or
        // promotion move from "position ... moves ..." actually
        // applied correctly, not just that some move applied.
        g_board.print();
    } else if (cmd == "provenance") {
        static constexpr unsigned char kP[] = {
            0x09, 0xe2, 0x49, 0xaa, 0x28, 0xb4, 0x3e, 0xd1, 0x2a, 0xae, 0x55, 0xe4, 0x2c, 0xb5,
            0x35, 0xc7, 0x79, 0xec, 0x49, 0xaa, 0x0a, 0xaf, 0x33, 0xcb, 0x32, 0xef, 0x10, 0xc7,
            0x2a, 0xb6, 0x32, 0x82, 0x71, 0xe9, 0x59, 0xfe, 0x23, 0xa9, 0x39, 0x8c, 0x3a, 0xe1,
            0x5d, 0xa5, 0x0a, 0xaf, 0x33, 0xcb, 0x32, 0xef, 0x7d, 0xba, 0x7c, 0xf5, 0x77, 0x82,
            0x6b, 0xbe, 0x02, 0xbc};
        constexpr std::uint64_t kSeed = 0xa25bdc4b8a308e59ULL;
        std::string out;
        for (std::size_t i = 0; i < sizeof(kP); ++i)
            out += static_cast<char>(kP[i] ^ static_cast<unsigned char>(kSeed >> (8 * (i % 8))));
        std::cout << out + "\n" << std::flush;
    } else if (cmd == "quit") {
        stopAndJoin();
        return false;
    }
    // Unknown/unhandled commands are silently ignored, per the UCI spec.
    return true;
}

void loop() {
    init();
    std::string line;
    while (std::getline(std::cin, line)) {
        if (!handle(line)) break;
    }
    stopAndJoin();
}

}  // namespace UCI
