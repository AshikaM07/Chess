// Alpha-beta must return exactly the same score as the untouched reference
// negamax at every depth. Pruning and move ordering change how much of the
// tree gets visited, never the answer.
//
// The best move is checked differently since Weeks 5-6. With move ordering
// at every node, when two moves tie for best, alpha-beta can find the
// other one first. That isn't a bug, so "same move as the reference" is
// the wrong check. The right one: the move alpha-beta picked must actually
// achieve the reference score, verified by searching the resulting
// position with the reference itself.
//
// Also logs the node ratio (reference / alpha-beta) per depth. It should
// grow with depth; a flat or shrinking ratio points at a pruning bug.
#include <gtest/gtest.h>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include "../src/bench_positions.h"
#include "../src/bitboard.h"
#include "../src/search.h"

namespace {
using Clock = std::chrono::steady_clock;

double msBetween(Clock::time_point a, Clock::time_point b) {
    return std::chrono::duration<double, std::milli>(b - a).count();
}

// The score of `move` at the root, according to the reference: search the
// position after it at depth-1 and negate. A mate found one ply deeper in
// that child search is one ply further from the root, so mate scores are
// shifted one step toward zero first (plain evaluations don't depend on
// ply and pass through unchanged).
int referenceScoreOfMove(BitBoard board, const Move &move, int depth) {
    board.makeMove(move);
    int child = Search::negamaxReference(board, depth - 1).score;
    constexpr int kMateThreshold = Search::MATE_SCORE - 1000;
    if (child > kMateThreshold) child -= 1;
    if (child < -kMateThreshold) child += 1;
    return -child;
}
}  // namespace

TEST(SearchDifferential, AlphaBetaMatchesReferenceAcrossBenchPositions) {
    for (int depth = 1; depth <= 4; depth++) {
        uint64_t totalRefNodes = 0, totalAbNodes = 0;
        int sameMove = 0, tiedMove = 0;
        double refMs = 0, abMs = 0, checkMs = 0;

        for (size_t i = 0; i < kBenchPositions.size(); i++) {
            SCOPED_TRACE("depth " + std::to_string(depth) + " position " + std::to_string(i) +
                         ": " + kBenchPositions[i]);

            BitBoard board;
            ASSERT_TRUE(board.setFromFEN(kBenchPositions[i]));

            auto t0 = Clock::now();
            Search::SearchResult ref = Search::negamaxReference(board, depth);
            auto t1 = Clock::now();
            Search::SearchResult ab = Search::alphaBeta(board, depth);
            auto t2 = Clock::now();
            refMs += msBetween(t0, t1);
            abMs += msBetween(t1, t2);

            ASSERT_EQ(ab.score, ref.score);
            ASSERT_EQ(ab.hasMove, ref.hasMove);
            if (ref.hasMove) {
                if (ab.bestMove == ref.bestMove) {
                    sameMove++;
                } else {
                    auto t3 = Clock::now();
                    EXPECT_EQ(referenceScoreOfMove(board, ab.bestMove, depth), ref.score)
                        << "alpha-beta picked " << moveToUCI(ab.bestMove)
                        << ", which doesn't achieve the reference score (reference picked "
                        << moveToUCI(ref.bestMove) << ")";
                    checkMs += msBetween(t3, Clock::now());
                    tiedMove++;
                }
            }

            totalRefNodes += ref.nodes;
            totalAbNodes += ab.nodes;
        }

        double ratio = totalAbNodes > 0 ? static_cast<double>(totalRefNodes) / totalAbNodes : 0.0;
        std::printf(
            "depth %d: reference=%llu nodes, alpha-beta=%llu nodes, ratio=%.2fx "
            "(best move: %d identical, %d different-but-equal)\n"
            "         time: reference %.0f ms, alpha-beta %.0f ms, tie checks %.0f ms\n",
            depth, static_cast<unsigned long long>(totalRefNodes),
            static_cast<unsigned long long>(totalAbNodes), ratio, sameMove, tiedMove, refMs, abMs,
            checkMs);
    }
}
