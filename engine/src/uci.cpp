#include "uci.h"
#include <atomic>
#include <iostream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>
#include "bench.h"
#include "bitboard.h"
#include "search.h"

namespace UCI {
namespace {

constexpr const char *kStartFen = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1";

BitBoard g_board;
std::thread g_searchThread;
std::atomic<bool> g_stop{false};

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

Search::Limits parseGo(std::istringstream &iss) {
    Search::Limits limits;
    std::string token;
    while (iss >> token) {
        if (token == "depth") iss >> limits.depth;
        else if (token == "movetime") iss >> limits.movetimeMs;
        else if (token == "wtime") iss >> limits.wtimeMs;
        else if (token == "btime") iss >> limits.btimeMs;
        else if (token == "winc") iss >> limits.wincMs;
        else if (token == "binc") iss >> limits.bincMs;
        else if (token == "infinite") limits.infinite = true;
    }
    return limits;
}

void handleGo(std::istringstream &iss) {
    stopAndJoin();  // in case a previous search is somehow still running
    Search::Limits limits = parseGo(iss);
    g_stop.store(false, std::memory_order_relaxed);
    g_searchThread = std::thread(Search::think, g_board, limits, std::ref(g_stop));
}

}  // namespace

void loop() {
    g_board.setStartPos();
    std::string line;
    while (std::getline(std::cin, line)) {
        std::istringstream iss(line);
        std::string cmd;
        iss >> cmd;

        if (cmd == "uci") {
            std::cout << "id name ChessEngine\n";
            std::cout << "id author Ashika Maje\n";
            std::cout << "uciok\n" << std::flush;
        } else if (cmd == "isready") {
            std::cout << "readyok\n" << std::flush;
        } else if (cmd == "ucinewgame") {
            stopAndJoin();
            g_board.setStartPos();
        } else if (cmd == "position") {
            handlePosition(iss);
        } else if (cmd == "go") {
            handleGo(iss);
        } else if (cmd == "stop") {
            stopAndJoin();
        } else if (cmd == "bench") {
            // Depth 4, not 5: plain negamax has no bulk-counting shortcut
            // at the final ply the way perft does, so depth 5 across 50
            // positions turned out to be many minutes, not seconds --
            // impractical for a number meant to be checked often. See
            // docs/LOG.md.
            int depth = 4;
            iss >> depth;
            Bench::run(depth);
        } else if (cmd == "d") {
            // Not part of the UCI spec, but a near-universal engine
            // convention (Stockfish, etc.) for eyeballing board state
            // during manual testing -- e.g. confirming a castling or
            // promotion move from "position ... moves ..." actually
            // applied correctly, not just that some move applied.
            g_board.print();
        } else if (cmd == "quit") {
            stopAndJoin();
            break;
        }
        // Unknown/unhandled commands are silently ignored, per the UCI spec.
    }
    stopAndJoin();
}

}  // namespace UCI
