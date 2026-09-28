// Perft benchmark/bisection tool (not a correctness test -- see
// PerftFast/PerftSlow in perft_gtest.cpp/perft_slow_gtest.cpp for that).
// Runs the same counting/timing code against both board representations so
// the array-vs-bitboard nps numbers in docs/LOG.md are apples to apples:
// identical positions, depths, and timing code, just a different BoardT.
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <string>
#include <vector>
#include "../src/bitboard.h"
#include "../src/board.h"
#include "../src/perft.h"

struct PerftCase {
    std::string name;
    std::string fen;
    std::vector<uint64_t> expected; // expected[i] = node count at depth i+1
};

namespace {
const std::vector<PerftCase> kCases = {
    {"Start position",
     "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1",
     {20, 400, 8902, 197281, 4865609, 119060324}},
    {"Kiwipete",
     "r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1",
     {48, 2039, 97862, 4085603, 193690690}},
    {"Position 3",
     "8/2p5/3p4/KP5r/1R3p1k/8/4P1P1/8 w - - 0 1",
     {14, 191, 2812, 43238, 674624, 11030083}},
    {"Position 4",
     "r3k2r/Pppp1ppp/1b3nbN/nP6/BBP1P3/q4N2/Pp1P2PP/R2Q1RK1 w kq - 0 1",
     {6, 264, 9467, 422333, 15833292}},
    {"Position 5",
     "rnbq1k1r/pp1Pbppp/2p5/8/2B5/8/PPP1NnPP/RNBQK2R w KQ - 1 8",
     {44, 1486, 62379, 2103487, 89941194}},
    {"Position 6",
     "r4rk1/1pp1qppp/p1np1n2/2b1p1B1/2B1P1b1/P1NP1N2/1PP1QPPP/R4RK1 w - - 0 10",
     {46, 2079, 89890, 3894594, 164075551}},
};

// Depth cap per the Phase 1 "done when" checklist: depth 6 on the start
// position, depth 5 on the tricky positions. --full runs those depths;
// otherwise capped lower for a fast sanity check during development.
constexpr int kQuickCap = 4;

template <typename BoardT>
bool runSuite(const std::string &label, bool full) {
    bool allPassed = true;
    uint64_t totalNodes = 0;
    auto suiteStart = std::chrono::steady_clock::now();

    std::cout << "===== " << label << " =====\n";
    for (const auto &tc : kCases) {
        BoardT board;
        if (!board.setFromFEN(tc.fen)) {
            std::cout << "[FAIL] " << tc.name << ": could not parse FEN\n";
            allPassed = false;
            continue;
        }

        int maxDepth = full ? static_cast<int>(tc.expected.size())
                             : std::min(kQuickCap, static_cast<int>(tc.expected.size()));

        std::cout << "== " << tc.name << " ==\n";
        for (int depth = 1; depth <= maxDepth; depth++) {
            auto start = std::chrono::steady_clock::now();
            uint64_t nodes = perft(board, depth);
            auto end = std::chrono::steady_clock::now();
            double seconds = std::chrono::duration<double>(end - start).count();
            totalNodes += nodes;

            uint64_t expected = tc.expected[depth - 1];
            bool pass = (nodes == expected);
            allPassed = allPassed && pass;

            double nps = seconds > 0 ? nodes / seconds : 0;
            std::cout << "  depth " << depth << ": got " << nodes
                      << ", expected " << expected
                      << (pass ? "  [OK]" : "  [MISMATCH]")
                      << "  (" << seconds << "s, " << static_cast<uint64_t>(nps) << " nps)\n";

            if (!pass) break; // deeper depths are meaningless once one is wrong
        }
    }

    auto suiteEnd = std::chrono::steady_clock::now();
    double totalSeconds = std::chrono::duration<double>(suiteEnd - suiteStart).count();
    double avgNps = totalSeconds > 0 ? totalNodes / totalSeconds : 0;

    std::cout << (allPassed ? "ALL PASS" : "SOME FAILED") << " -- " << totalNodes << " nodes in "
              << totalSeconds << "s (" << static_cast<uint64_t>(avgNps) << " nps avg)\n\n";
    return allPassed;
}
}  // namespace

int main(int argc, char **argv) {
    bool full = false;
    for (int i = 1; i < argc; i++) {
        if (std::string(argv[i]) == "--full") full = true;
    }

    bool allPassed = true;
    allPassed &= runSuite<Board>("Array (mailbox)", full);
    allPassed &= runSuite<BitBoard>("Bitboard", full);

    // Re-run at depth 4 (per the Week 8 "check after every move in perft at
    // depth 4" checklist item) checking the incrementally-maintained
    // Zobrist hash against a from-scratch recompute, on both board types.
    constexpr int kZobristDepth = 4;
    for (const auto &tc : kCases) {
        int zDepth = std::min(kZobristDepth, static_cast<int>(tc.expected.size()));

        Board zboard;
        zboard.setFromFEN(tc.fen);
        if (!perftVerifyZobrist(zboard, zDepth)) {
            std::cout << "[FAIL] " << tc.name << " (array): zobrist hash mismatch within depth "
                       << zDepth << "\n";
            allPassed = false;
        }

        BitBoard zbb;
        zbb.setFromFEN(tc.fen);
        if (!perftVerifyZobrist(zbb, zDepth)) {
            std::cout << "[FAIL] " << tc.name << " (bitboard): zobrist hash mismatch within depth "
                       << zDepth << "\n";
            allPassed = false;
        }
    }

    if (!full) {
        std::cout << "(ran at depth cap " << kQuickCap << "; pass --full for the Phase 1 acceptance depths)\n";
    }

    return allPassed ? 0 : 1;
}
