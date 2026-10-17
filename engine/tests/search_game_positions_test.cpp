// The exactness checks of search_differential_test.cpp, on positions from
// real engine games instead of the 50 bench positions (44 of which come
// from a single random-move game, so they're mostly lopsided and rarely
// contain the close calls a null window or move ordering acts on).
//
// tests/data/game_positions.epd: 300 positions, one per game, sampled with
// tools/sample_game_positions.py (seed 20261007) from the PVS SPRT's games
// (Weeks 11-13; docs/LOG.md). Side to move not in check, moves 10-60.
//
// 1. Alpha-beta with PVS against the reference negamax, static leaves,
//    depths 1-3: no TT, with a TT, and iterative deepening with a TT.
//    Same score; a different move must reach the reference score. Depth
//    4 passes too (344M reference nodes, 2 min 39 s; docs/LOG.md) but is
//    left out of the default run to keep the slow tier quick. Set
//    GAME_POSITIONS_DEPTH=4 to run it.
// 2. The same with quiescence + SEE leaves, depths 1-2.
// 3. PVS on vs. off at depth 5, no TT: identical scores. The reference
//    can't go that deep in reasonable time, but plain alpha-beta is
//    already checked against it to depth 4, so this extends PVS's check
//    a ply further on the same positions.
// Everything that changes the tree on purpose is off (kExact).
#include <gtest/gtest.h>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <vector>
#include "../src/bitboard.h"
#include "../src/search.h"

#ifndef TEST_DATA_DIR
#error "TEST_DATA_DIR must point at engine/tests/data"
#endif

namespace {
using Search::ReferenceLeaves;

Search::Features exactFeatures(bool pvs = true) {
    Search::Features f;
    f.pvs = pvs;
    f.nullMove = false;
    f.lmr = false;
    f.reverseFutility = false;
    f.futility = false;
    f.repetition = false;
    return f;
}

std::vector<std::string> gamePositions() {
    std::vector<std::string> fens;
    std::ifstream in(std::string(TEST_DATA_DIR) + "/game_positions.epd");
    for (std::string line; std::getline(in, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (!line.empty()) fens.push_back(line);
    }
    return fens;
}

// The reference score of playing `m`: the negated reference search of the
// resulting position, one ply shorter, with mate distances adjusted.
int referenceScoreOfMove(BitBoard board, const Move &m, int depth, ReferenceLeaves leaves) {
    board.makeMove(m);
    int child = Search::negamaxReference(board, depth - 1, leaves).score;
    constexpr int kMateThreshold = Search::MATE_SCORE - 1000;
    if (child > kMateThreshold) child -= 1;
    if (child < -kMateThreshold) child += 1;
    return -child;
}

void matchesReference(bool quiescence, int maxDepth) {
    const std::vector<std::string> fens = gamePositions();
    ASSERT_EQ(fens.size(), 300u) << "tests/data/game_positions.epd missing or changed";
    const ReferenceLeaves leaves =
        quiescence ? ReferenceLeaves::QUIESCENCE_SEE : ReferenceLeaves::STATIC_EVAL;
    const Search::Features exact = exactFeatures();
    for (int depth = 1; depth <= maxDepth; depth++) {
        int same = 0, tied = 0;
        uint64_t refNodes = 0, abNodes = 0;
        Search::TranspositionTable tt(4);
        for (size_t i = 0; i < fens.size(); i++) {
            SCOPED_TRACE("depth " + std::to_string(depth) + " game position " + std::to_string(i) +
                         ": " + fens[i]);
            BitBoard board;
            ASSERT_TRUE(board.setFromFEN(fens[i]));
            Search::SearchResult ref = Search::negamaxReference(board, depth, leaves);
            Search::SearchResult ab =
                Search::alphaBeta(board, depth, nullptr, nullptr, quiescence, true, exact);
            tt.clear();
            Search::SearchResult abTT =
                Search::alphaBeta(board, depth, nullptr, &tt, quiescence, true, exact);
            tt.clear();
            Search::SearchResult idTT =
                Search::iterativeDeepening(board, depth, &tt, quiescence, true, exact);
            refNodes += ref.nodes;
            abNodes += ab.nodes;
            for (auto [label, res] : {std::pair{"alpha-beta", &ab}, std::pair{"alpha-beta+TT", &abTT},
                                      std::pair{"iterative deepening+TT", &idTT}}) {
                SCOPED_TRACE(label);
                ASSERT_EQ(res->score, ref.score);
                ASSERT_EQ(res->hasMove, ref.hasMove);
                if (!ref.hasMove) continue;
                if (res->bestMove == ref.bestMove) {
                    same++;
                } else {
                    EXPECT_EQ(referenceScoreOfMove(board, res->bestMove, depth, leaves), ref.score)
                        << label << " picked " << moveToUCI(res->bestMove);
                    tied++;
                }
            }
        }
        std::printf("[game positions, %s] depth %d: %zu positions match the reference "
                    "(reference %llu nodes, alpha-beta %llu; best move over 3 searches: "
                    "%d identical, %d different-but-equal)\n",
                    quiescence ? "quiescence+SEE" : "static leaves", depth, fens.size(),
                    static_cast<unsigned long long>(refNodes),
                    static_cast<unsigned long long>(abNodes), same, tied);
        std::fflush(stdout);
    }
}
}  // namespace

TEST(SearchGamePositions, StaticLeavesMatchReference) {
    const char *env = std::getenv("GAME_POSITIONS_DEPTH");
    matchesReference(false, env ? std::atoi(env) : 3);
}

TEST(SearchGamePositions, QuiescenceSeeMatchesReference) {
    matchesReference(true, 2);
}

TEST(SearchGamePositions, PvsOnAndOffAgreeAtDepth5) {
    const std::vector<std::string> fens = gamePositions();
    ASSERT_EQ(fens.size(), 300u);
    uint64_t onNodes = 0, offNodes = 0;
    for (size_t i = 0; i < fens.size(); i++) {
        SCOPED_TRACE("game position " + std::to_string(i) + ": " + fens[i]);
        BitBoard board;
        ASSERT_TRUE(board.setFromFEN(fens[i]));
        Search::SearchResult on =
            Search::alphaBeta(board, 5, nullptr, nullptr, true, true, exactFeatures(true));
        Search::SearchResult off =
            Search::alphaBeta(board, 5, nullptr, nullptr, true, true, exactFeatures(false));
        ASSERT_EQ(on.score, off.score);
        onNodes += on.nodes;
        offNodes += off.nodes;
    }
    std::printf("[game positions] depth 5, quiescence+SEE: PVS on == off on %zu positions "
                "(%llu vs %llu nodes, %.1f%% fewer with PVS)\n",
                fens.size(), static_cast<unsigned long long>(onNodes),
                static_cast<unsigned long long>(offNodes),
                offNodes ? 100.0 * (1.0 - static_cast<double>(onNodes) / offNodes) : 0.0);
}

// Aspiration windows (Weeks 11-13) are exact without a TT: a root search
// whose score lands strictly inside its window returns the same value as a
// full-window one, and every result on or outside the window is searched
// again. So with every tree-changing feature off and no TT, iterative
// deepening must return identical scores with aspiration on and off. The
// windows start at depth 5, so the depth 1-4 tests never exercise them.
// With a TT the claim isn't made: different windows leave different bounds
// in the table (DESIGN.md).
TEST(SearchGamePositions, AspirationOnAndOffAgreeWithoutTT) {
    std::vector<std::string> fens = gamePositions();
    ASSERT_EQ(fens.size(), 300u);
    Search::Features on = exactFeatures(), off = exactFeatures();
    on.aspiration = true;
    off.aspiration = false;
    for (int depth = 5; depth <= 6; depth++) {
        // Depth 6 on the first 100 positions only, to keep the slow tier quick.
        const size_t count = depth == 5 ? fens.size() : 100;
        uint64_t onNodes = 0, offNodes = 0, windows = 0, fails = 0;
        for (size_t i = 0; i < count; i++) {
            SCOPED_TRACE("depth " + std::to_string(depth) + " game position " + std::to_string(i) +
                         ": " + fens[i]);
            BitBoard board;
            ASSERT_TRUE(board.setFromFEN(fens[i]));
            Search::SearchResult a = Search::iterativeDeepening(board, depth, nullptr, true, true, on);
            Search::SearchResult b = Search::iterativeDeepening(board, depth, nullptr, true, true, off);
            ASSERT_EQ(a.score, b.score);
            onNodes += a.nodes;
            offNodes += b.nodes;
            windows += a.stats.aspirationSearches;
            fails += a.stats.aspirationFailLow + a.stats.aspirationFailHigh;
        }
        EXPECT_GT(windows, 0u) << "aspiration never ran: the test exercises nothing";
        std::printf("[game positions] depth %d, no TT: aspiration on == off on %zu positions "
                    "(%llu vs %llu nodes; %llu windows, %llu fail-lows/highs)\n",
                    depth, count, static_cast<unsigned long long>(onNodes),
                    static_cast<unsigned long long>(offNodes),
                    static_cast<unsigned long long>(windows), static_cast<unsigned long long>(fails));
        std::fflush(stdout);
    }
}
