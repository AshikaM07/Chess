// Week 3: alpha-beta must return the exact same score and best move as
// the untouched reference negamax at every depth -- pruning changes how
// much of the tree gets visited, never the answer. Also logs the node
// ratio (reference nodes / alpha-beta nodes) per depth: it should grow
// with depth (more of the tree gets cut the deeper it goes); a flat or
// shrinking ratio points at a pruning bug, not a slow day.
#include <gtest/gtest.h>
#include <cstdio>
#include "../src/bench_positions.h"
#include "../src/bitboard.h"
#include "../src/search.h"

TEST(SearchDifferential, AlphaBetaMatchesReferenceAcrossBenchPositions) {
    for (int depth = 1; depth <= 4; depth++) {
        uint64_t totalRefNodes = 0, totalAbNodes = 0;

        for (size_t i = 0; i < kBenchPositions.size(); i++) {
            SCOPED_TRACE("depth " + std::to_string(depth) + " position " + std::to_string(i) +
                         ": " + kBenchPositions[i]);

            BitBoard board;
            ASSERT_TRUE(board.setFromFEN(kBenchPositions[i]));

            Search::SearchResult ref = Search::negamaxReference(board, depth);
            Search::SearchResult ab = Search::alphaBeta(board, depth);

            ASSERT_EQ(ab.score, ref.score);
            ASSERT_EQ(ab.hasMove, ref.hasMove);
            if (ref.hasMove) {
                EXPECT_TRUE(ab.bestMove == ref.bestMove)
                    << "alpha-beta picked " << moveToUCI(ab.bestMove) << ", reference picked "
                    << moveToUCI(ref.bestMove);
            }

            totalRefNodes += ref.nodes;
            totalAbNodes += ab.nodes;
        }

        double ratio = totalAbNodes > 0 ? static_cast<double>(totalRefNodes) / totalAbNodes : 0.0;
        std::printf("depth %d: reference=%llu nodes, alpha-beta=%llu nodes, ratio=%.2fx\n", depth,
                    static_cast<unsigned long long>(totalRefNodes),
                    static_cast<unsigned long long>(totalAbNodes), ratio);
    }
}
