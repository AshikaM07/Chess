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
//
// Weeks 7-8: the same checks with a transposition table, for a single
// fixed-depth search and for iterative deepening (entries carried across
// iterations), each with a fresh table. At depths 1-4 a TT can't change
// the score at all (DESIGN.md explains why), so it must match exactly.
//
// Weeks 7-8, quiescence: a chain of two checks.
//  1. Alpha-beta against the reference, run twice: with static-eval
//     leaves on both sides (depths 1-4, the pre-quiescence check), and
//     with quiescence on both sides (depths 1-2), where the reference's
//     leaves run a textbook fail-hard alpha-beta quiescence written
//     separately from the engine's. Depth 3 passes too, but its reference
//     takes 36 minutes (1.3 billion nodes), far past the slow tier's
//     5-minute test timeout; see docs/LOG.md.
//     Weeks 7-8 step 3, SEE: a third run, the engine with SEE pruning
//     against the same textbook oracle given the same pruning rule
//     (depths 1-2). Pruned quiescence is *not* compared to the unpruned
//     oracle: SEE pruning can legitimately change the value (DESIGN.md).
//  2. That textbook quiescence against the literal definition, a
//     full-width quiescence with no pruning, memoized per position.
//     Even memoized, the sharpest positions can exceed its node limit;
//     those are skipped and counted. See docs/LOG.md for which positions
//     that leaves out.
#include <gtest/gtest.h>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include "../src/bench_positions.h"
#include "../src/bitboard.h"
#include "../src/search.h"

namespace {
using Clock = std::chrono::steady_clock;
using Search::ReferenceLeaves;

// The features that keep the search exact (DESIGN.md, "Search (Weeks
// 11-13)"): PVS stays on, since these tests are its correctness check, and
// everything that prunes, reduces or extends on purpose is off.
Search::Features exactFeatures() {
    Search::Features f;
    f.nullMove = false;
    f.lmr = false;
    f.reverseFutility = false;
    f.futility = false;
    f.repetition = false;
    return f;
}
const Search::Features kExact = exactFeatures();

double msBetween(Clock::time_point a, Clock::time_point b) {
    return std::chrono::duration<double, std::milli>(b - a).count();
}

// The score of `move` at the root, according to the reference: search the
// position after it at depth-1 and negate. A mate found one ply deeper in
// that child search is one ply further from the root, so mate scores are
// shifted one step toward zero first (plain evaluations don't depend on
// ply and pass through unchanged).
int referenceScoreOfMove(BitBoard board, const Move &move, int depth, ReferenceLeaves leaves) {
    board.makeMove(move);
    int child = Search::negamaxReference(board, depth - 1, leaves).score;
    constexpr int kMateThreshold = Search::MATE_SCORE - 1000;
    if (child > kMateThreshold) child -= 1;
    if (child < -kMateThreshold) child += 1;
    return -child;
}

// The engine's leaves (quiescence on/off, SEE pruning on/off) and the
// reference leaves that must give the same answer.
enum class Mode { STATIC_LEAVES, QUIESCENCE, QUIESCENCE_SEE };

void matchesReferenceAcrossBenchPositions(Mode mode, int maxDepth) {
    const bool quiescence = mode != Mode::STATIC_LEAVES;
    const bool seePruning = mode == Mode::QUIESCENCE_SEE;
    const ReferenceLeaves leaves = mode == Mode::STATIC_LEAVES ? ReferenceLeaves::STATIC_EVAL
                                   : seePruning               ? ReferenceLeaves::QUIESCENCE_SEE
                                                              : ReferenceLeaves::QUIESCENCE;
    const char *modeName = mode == Mode::STATIC_LEAVES ? "[static leaves]"
                           : seePruning               ? "[quiescence+SEE]"
                                                      : "[quiescence]";
    for (int depth = 1; depth <= maxDepth; depth++) {
        uint64_t totalRefNodes = 0, totalAbNodes = 0, totalTTNodes = 0, ttCutoffs = 0;
        double ttMs = 0;
        Search::TranspositionTable tt(4);
        int sameMove = 0, tiedMove = 0;
        double refMs = 0, abMs = 0, checkMs = 0;

        for (size_t i = 0; i < kBenchPositions.size(); i++) {
            SCOPED_TRACE("depth " + std::to_string(depth) + " position " + std::to_string(i) +
                         ": " + kBenchPositions[i]);

            BitBoard board;
            ASSERT_TRUE(board.setFromFEN(kBenchPositions[i]));

            auto t0 = Clock::now();
            Search::SearchResult ref = Search::negamaxReference(board, depth, leaves);
            auto t1 = Clock::now();
            Search::SearchResult ab =
                Search::alphaBeta(board, depth, nullptr, nullptr, quiescence, seePruning, kExact);
            auto t2 = Clock::now();
            refMs += msBetween(t0, t1);
            abMs += msBetween(t1, t2);

            tt.clear();
            auto t4 = Clock::now();
            Search::SearchResult abTT =
                Search::alphaBeta(board, depth, nullptr, &tt, quiescence, seePruning, kExact);
            ttMs += msBetween(t4, Clock::now());
            tt.clear();
            Search::SearchResult idTT =
                Search::iterativeDeepening(board, depth, &tt, quiescence, seePruning, kExact);

            for (auto [label, res] : {std::pair{"alpha-beta", &ab}, std::pair{"alpha-beta+TT", &abTT},
                                      std::pair{"iterative deepening+TT", &idTT}}) {
                SCOPED_TRACE(label);
                ASSERT_EQ(res->score, ref.score);
                ASSERT_EQ(res->hasMove, ref.hasMove);
                EXPECT_EQ(res->ttStats.hashMoveIllegal, 0u);
                if (!ref.hasMove) continue;
                if (res->bestMove == ref.bestMove) {
                    sameMove++;
                } else {
                    auto t3 = Clock::now();
                    EXPECT_EQ(referenceScoreOfMove(board, res->bestMove, depth, leaves), ref.score)
                        << label << " picked " << moveToUCI(res->bestMove)
                        << ", which doesn't achieve the reference score (reference picked "
                        << moveToUCI(ref.bestMove) << ")";
                    checkMs += msBetween(t3, Clock::now());
                    tiedMove++;
                }
            }

            totalRefNodes += ref.nodes;
            totalAbNodes += ab.nodes;
            totalTTNodes += abTT.nodes;
            ttCutoffs += abTT.ttStats.cutoffs;
        }

        double ratio = totalAbNodes > 0 ? static_cast<double>(totalRefNodes) / totalAbNodes : 0.0;
        std::printf(
            "%s depth %d: reference=%llu nodes, alpha-beta=%llu nodes, ratio=%.2fx "
            "(best move over 3 searches: %d identical, %d different-but-equal)\n"
            "         with TT: %llu nodes, %llu TT cutoffs\n"
            "         time: reference %.0f ms, alpha-beta %.0f ms, alpha-beta+TT %.0f ms, "
            "tie checks %.0f ms\n",
            modeName, depth,
            static_cast<unsigned long long>(totalRefNodes),
            static_cast<unsigned long long>(totalAbNodes), ratio, sameMove, tiedMove,
            static_cast<unsigned long long>(totalTTNodes),
            static_cast<unsigned long long>(ttCutoffs), refMs, abMs, ttMs, checkMs);
        std::fflush(stdout);
    }
}
}  // namespace

TEST(SearchDifferential, AlphaBetaMatchesReferenceAcrossBenchPositions) {
    matchesReferenceAcrossBenchPositions(Mode::STATIC_LEAVES, 4);
}

TEST(SearchDifferential, QuiescenceMatchesReferenceQuiescenceAcrossBenchPositions) {
    matchesReferenceAcrossBenchPositions(Mode::QUIESCENCE, 2);
}

TEST(SearchDifferential, SeePrunedQuiescenceMatchesSeePrunedReferenceAcrossBenchPositions) {
    matchesReferenceAcrossBenchPositions(Mode::QUIESCENCE_SEE, 2);
}

// Link 2 of the chain: the textbook reference quiescence equals the
// full-width one (the definition) wherever the full-width one can finish.
// Depth 0 is quiescence at the root itself.
//
// Full width can't finish on sharp crowded positions: every bench position
// whose capture tree passes ~1,200 nodes blows through the node limit
// (37 of 50 at depth 0), so bench alone would only ever verify quiet
// positions. So the positions that must finish, at depths 0-2, are small
// sharp ones chosen to exercise every rule of the definition: the four
// horizon positions from search_test.cpp (captures, recaptures, stand
// pat) plus one each for a capture that mates (a quiescence node in check
// with no evasion), a queen promotion, a capture that stalemates, and
// being in check at the quiescence root. Bench positions add quiet-
// position coverage at depths 0-1 under a smaller limit.
TEST(SearchDifferential, TextbookQuiescenceMatchesFullWidthDefinition) {
    const char *rulePositions[] = {
        "4k3/8/4p3/3p4/8/8/8/3QK3 w - - 0 1",      // Qxd5?? exd5
        "4k3/8/2p5/3n4/4P3/8/8/3RK3 w - - 0 1",    // exd5, not Rxd5? cxd5
        "3rk3/8/8/8/8/8/3Q4/4K3 w - - 0 1",        // Qxd8+? Kxd8
        "3qk3/8/8/8/3P4/4P3/8/4K3 b - - 0 1",      // Qxd4?? exd4
        "3r2k1/5ppp/8/8/8/8/5PPP/3R2K1 w - - 0 1", // Rxd8#: capture that mates
        "1r6/P7/8/8/8/8/k7/4K3 w - - 0 1",         // axb8=Q: queen promotion
        "k7/2r5/8/1K6/8/8/8/2Q5 w - - 0 1",        // only capture, Qxc7, stalemates
        "4k3/8/8/8/8/8/4r3/4K3 w - - 0 1",         // in check at the root
    };
    for (int depth = 0; depth <= 2; depth++) {
        int verified = 0, skipped = 0;
        auto check = [&](const char *fen, bool mustFinish, uint64_t nodeLimit) {
            SCOPED_TRACE("depth " + std::to_string(depth) + ": " + fen);
            BitBoard board;
            ASSERT_TRUE(board.setFromFEN(fen));
            Search::SearchResult full = Search::negamaxReference(
                board, depth, ReferenceLeaves::QUIESCENCE_FULL_WIDTH, nodeLimit);
            if (!full.completed) {
                EXPECT_FALSE(mustFinish) << "full-width reference didn't finish";
                skipped++;
                return;
            }
            EXPECT_EQ(Search::negamaxReference(board, depth, ReferenceLeaves::QUIESCENCE).score,
                      full.score);
            // And the engine itself, straight against the definition. Link 1
            // only runs on bench positions, which never put a stalemate or a
            // promotion inside quiescence; these positions do. (Depth 0 is
            // quiescence at the root.)
            EXPECT_EQ(Search::alphaBeta(board, depth, nullptr, nullptr, true, false, kExact).score,
                      full.score)
                << "engine (without SEE pruning)";
            verified++;
        };
        for (const char *fen : rulePositions) check(fen, true, 5'000'000);
        if (depth <= 1) {
            for (const std::string &fen : kBenchPositions) check(fen.c_str(), false, 1'000'000);
        }
        std::printf("depth %d: textbook == full width on %d positions; %d bench positions "
                    "skipped (over the node limit)\n",
                    depth, verified, skipped);
        std::fflush(stdout);
        EXPECT_GE(verified, depth <= 1 ? 16 : 8) << "too few positions verified at depth " << depth;
    }
}

// Aspiration windows on the bench positions, depths 5-6: with every
// tree-changing feature off and no TT, identical scores with aspiration on
// and off (see search_game_positions_test.cpp for why that's exact).
TEST(SearchDifferential, AspirationOnAndOffAgreeWithoutTT) {
    Search::Features on = kExact, off = kExact;
    on.aspiration = true;
    off.aspiration = false;
    uint64_t windows = 0;
    for (int depth = 5; depth <= 6; depth++) {
        for (size_t i = 0; i < kBenchPositions.size(); i++) {
            SCOPED_TRACE("depth " + std::to_string(depth) + " position " + std::to_string(i));
            BitBoard board;
            ASSERT_TRUE(board.setFromFEN(kBenchPositions[i]));
            Search::SearchResult a = Search::iterativeDeepening(board, depth, nullptr, true, true, on);
            Search::SearchResult b = Search::iterativeDeepening(board, depth, nullptr, true, true, off);
            ASSERT_EQ(a.score, b.score);
            windows += a.stats.aspirationSearches;
        }
    }
    EXPECT_GT(windows, 0u);
}
