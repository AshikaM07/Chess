// NNUE in the search (DESIGN.md, "NNUE in the search"): the board's
// accumulator stack, the search with the net against the reference, and
// the two bench numbers. In every build that runs the unit tests, the
// WebAssembly one included, so the NNUE bench is checked there too.
#include <gtest/gtest.h>

#include <cstdint>
#include <string>
#include <vector>

#include "../src/bench.h"
#include "../src/bench_positions.h"
#include "../src/bitboard.h"
#include "../src/nnue.h"
#include "../src/search.h"

namespace {

// The bench numbers: every build must give exactly these (classic is the
// number every commit message carries).
constexpr uint64_t kClassicBench = 289924;
constexpr uint64_t kNnueBench = 232118;

uint64_t xorshift(uint64_t &s) {
    s ^= s << 13;
    s ^= s >> 7;
    s ^= s << 17;
    return s;
}

void expectFresh(const BitBoard &b, const char *where) {
    NNUE::Accumulator fresh;
    NNUE::refresh(*b.net(), b, fresh);
    ASSERT_EQ(b.accumulator().v, fresh.v) << where << ": " << b.toFEN();
    ASSERT_EQ(b.accumulator().bucket, fresh.bucket) << where << ": " << b.toFEN();
}

// An experiment build (another hidden size, or no embedded net: CMake's
// PLY_NNUE_HIDDEN and PLY_NET) has no shipped net to check.
#define REQUIRE_NET() \
    if (!NNUE::embedded()) GTEST_SKIP() << "no embedded net in this build"
#define REQUIRE_SHIPPED_NET() \
    if (NNUE::kHidden != 256 || NNUE::kBuckets != 1 || !NNUE::embedded()) GTEST_SKIP() << "an experiment build, not the shipped net"

TEST(NnueSearch, EmbeddedNetLoads) {
    REQUIRE_SHIPPED_NET();
    ASSERT_NE(NNUE::embedded(), nullptr);
    EXPECT_STREQ(NNUE::embeddedName(), "ply-432d1a6d.nnue");
    EXPECT_EQ(NNUE::embedded(), NNUE::embedded());  // parsed once
}

// makeMove/unmakeMove/null moves keep the stack equal to a refresh, for
// every move kind, all the way out and all the way back.
TEST(NnueSearch, BoardStackEqualsRefresh) {
    REQUIRE_NET();
    const NNUE::Network *net = NNUE::embedded();
    ASSERT_NE(net, nullptr);
    uint64_t s = 99;
    int castles = 0, enPassant = 0, promotions = 0, nulls = 0;
    for (int game = 0; game < 40; game++) {
        BitBoard b;
        b.attachNet(net);
        int made = 0;
        for (int ply = 0; ply < 160; ply++) {
            const std::vector<Move> legal = b.generateLegalMoves();
            if (legal.empty()) break;
            const Move m = legal[xorshift(s) % legal.size()];
            castles += m.flag() == KING_CASTLE || m.flag() == QUEEN_CASTLE;
            enPassant += m.flag() == EN_PASSANT;
            promotions += m.isPromotion();
            b.makeMove(m);
            made++;
            expectFresh(b, "after make");
            if (!b.inCheck(b.sideToMove()) && xorshift(s) % 8 == 0) {
                b.makeNullMove();
                expectFresh(b, "after null");
                EXPECT_EQ(b.evaluateNnue(), NNUE::evaluate(*net, b));
                b.unmakeNullMove();
                nulls++;
            }
            EXPECT_EQ(b.evaluateNnue(), NNUE::evaluate(*net, b));
        }
        for (; made > 0; made--) {
            b.unmakeMove();
            expectFresh(b, "after unmake");
        }
    }
    EXPECT_GT(castles, 0);
    EXPECT_GT(enPassant, 0);
    EXPECT_GT(promotions, 0);
    EXPECT_GT(nulls, 0);
}

// Attached mid-game: unmaking past that point (repetitionCount() does, on
// a copy) refreshes instead of popping, and a copy carries its own stack.
TEST(NnueSearch, AttachedMidGame) {
    REQUIRE_NET();
    const NNUE::Network *net = NNUE::embedded();
    BitBoard b;
    uint64_t s = 5;
    for (int i = 0; i < 30; i++) {
        const std::vector<Move> legal = b.generateLegalMoves();
        b.makeMove(legal[xorshift(s) % legal.size()]);
    }
    b.attachNet(net);
    EXPECT_GE(b.repetitionCount(), 0);
    expectFresh(b, "after repetitionCount");
    BitBoard copy = b;
    for (int i = 0; i < 30; i++) {
        copy.unmakeMove();
        expectFresh(copy, "unmake past the attach");
    }
    expectFresh(b, "the original after the copy's unmakes");
    ASSERT_TRUE(b.setFromFEN("r3k2r/8/8/3pP3/8/8/8/R3K2R w KQkq d6 0 1"));
    expectFresh(b, "after setFromFEN");
    b.attachNet(nullptr);
    EXPECT_EQ(b.net(), nullptr);
}

// The search with the net returns the reference's score exactly (the
// features that keep it exact; static leaves to depth 3, quiescence with
// SEE to depth 2) on the first 20 bench positions.
TEST(NnueSearch, MatchesReference) {
    REQUIRE_NET();
    Search::Features exact;
    exact.nullMove = exact.lmr = exact.reverseFutility = exact.futility = exact.repetition = false;
    for (size_t i = 0; i < 20; i++) {
        BitBoard b;
        ASSERT_TRUE(b.setFromFEN(kBenchPositions[i]));
        b.attachNet(NNUE::embedded());
        for (int depth = 1; depth <= 3; depth++) {
            EXPECT_EQ(Search::alphaBeta(b, depth, nullptr, nullptr, false, true, exact).score,
                      Search::negamaxReference(b, depth, Search::ReferenceLeaves::STATIC_EVAL).score)
                << "static leaves, depth " << depth << ": " << kBenchPositions[i];
        }
        for (int depth = 1; depth <= 2; depth++) {
            EXPECT_EQ(Search::alphaBeta(b, depth, nullptr, nullptr, true, true, exact).score,
                      Search::negamaxReference(b, depth, Search::ReferenceLeaves::QUIESCENCE_SEE).score)
                << "quiescence, depth " << depth << ": " << kBenchPositions[i];
        }
    }
}

uint64_t benchNodes(const NNUE::Network *net) {
    // As Bench::run: one 64 MiB table, cleared before each position. Freed
    // after, as the WASM unit tests share a fixed 128 MiB heap.
    Search::TranspositionTable tt(Bench::kHashMb);
    uint64_t total = 0;
    for (const std::string &fen : kBenchPositions) {
        BitBoard b;
        EXPECT_TRUE(b.setFromFEN(fen));
        b.attachNet(net);
        tt.clear();
        total += Search::iterativeDeepening(b, 5, &tt).nodes;
    }
    return total;
}

TEST(NnueSearch, BenchNumbers) {
    EXPECT_EQ(benchNodes(nullptr), kClassicBench);
    REQUIRE_SHIPPED_NET();
    EXPECT_EQ(benchNodes(NNUE::embedded()), kNnueBench) << "SIMD path: " << NNUE::simdPath();
}

}  // namespace
