// Phase 2, Weeks 1-2: material eval and negamax with mate/stalemate
// scoring. Search::think writes UCI output straight to stdout (it's meant
// to be driven by the UCI loop, not called for its return value), so
// these tests redirect std::cout the same way BoardPrint's tests do and
// parse the "bestmove"/"info" lines back out.
#include <gtest/gtest.h>
#include <atomic>
#include <iostream>
#include <sstream>
#include "../src/eval.h"
#include "../src/search.h"

namespace {
// A fresh history table unless the caller passes one: most tests want
// each search fully independent; the history tests pass one explicitly.
std::string captureThink(BitBoard board, const Search::Limits &limits,
                          Search::History *history = nullptr) {
    Search::History fresh;
    std::ostringstream captured;
    std::streambuf *old = std::cout.rdbuf(captured.rdbuf());
    std::atomic<bool> stop{false};
    Search::think(board, limits, stop, history ? *history : fresh);
    std::cout.rdbuf(old);
    return captured.str();
}

std::string lastLine(const std::string &text) {
    size_t end = text.find_last_not_of('\n');
    if (end == std::string::npos) return "";
    size_t start = text.rfind('\n', end);
    return text.substr(start == std::string::npos ? 0 : start + 1, end - start);
}

// think()'s output with the wall-clock "time N" fields removed, so two runs
// of the same deterministic search compare equal.
std::string withoutTimes(std::string text) {
    size_t pos;
    while ((pos = text.find(" time ")) != std::string::npos) {
        size_t end = text.find(' ', pos + 6);
        text.erase(pos, end - pos);
    }
    return text;
}

// Kiwipete: tactical, full of quiet refutations, so its killer slots fill
// up. Position B is unrelated: a different, quieter middlegame.
constexpr const char *kPositionA =
    "r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1";
constexpr const char *kPositionB =
    "r4rk1/1pp1qppp/p1np1n2/2b1p1B1/2B1P1b1/P1NP1N2/1PP1QPPP/R4RK1 w - - 0 10";
}  // namespace

// Nothing from one search may influence the next. Killers are the obvious
// risk (a killer from an unrelated position is worse than none), but the
// test checks the stronger property directly: searching B after A must
// give exactly the same result as searching B on its own. Node counts are
// deterministic, so any leaked state -- killers or anything else -- would
// change them, without needing to expose the killer table to tests.
//
// These tests assume each runs in its own process, as ctest does (one
// process per test, via gtest_discover_tests). If a leak existed and the
// whole binary ran in one process, earlier tests' searches would already
// have polluted the "fresh" baseline, and the second test could pass
// anyway. Verified by planting a leak (killer table made global): both
// tests fail when run individually; the think() test alone passed when
// both ran in one process. See docs/LOG.md, Weeks 5-6 step 3.
TEST(Search, NoStateLeaksBetweenSearches_IterativeDeepening) {
    BitBoard a, b;
    ASSERT_TRUE(a.setFromFEN(kPositionA));
    ASSERT_TRUE(b.setFromFEN(kPositionB));

    Search::SearchResult fresh = Search::iterativeDeepening(b, 5);
    Search::iterativeDeepening(a, 5);
    Search::SearchResult afterA = Search::iterativeDeepening(b, 5);

    EXPECT_EQ(afterA.nodes, fresh.nodes);
    EXPECT_EQ(afterA.score, fresh.score);
    EXPECT_TRUE(afterA.bestMove == fresh.bestMove);
    EXPECT_EQ(afterA.stats.all.cutoffs, fresh.stats.all.cutoffs);
    EXPECT_EQ(afterA.stats.all.byKiller, fresh.stats.all.byKiller);
    // Sanity: B's search really does use killers, so a leak would have
    // something to affect.
    EXPECT_GT(fresh.stats.all.byKiller, 0u);
}

TEST(History, RewardAgeAndClear) {
    Search::History h;
    Move m(strToSquare("g1"), strToSquare("f3"), QUIET);
    EXPECT_EQ(h.score(WHITE, m), 0);

    h.reward(WHITE, m, 3);
    h.reward(WHITE, m, 4);
    EXPECT_EQ(h.score(WHITE, m), 9 + 16);  // depth * depth, accumulated
    EXPECT_EQ(h.score(BLACK, m), 0);        // per side

    h.age();
    EXPECT_EQ(h.score(WHITE, m), 12);  // halved

    h.clear();
    EXPECT_EQ(h.score(WHITE, m), 0);
}

// Crossing the cap halves the whole table, not just the entry that crossed
// it, so every entry's relative order is preserved and nothing overflows.
TEST(History, CapHalvesWholeTable) {
    Search::History h;
    Move hot(strToSquare("e2"), strToSquare("e4"), QUIET);
    Move other(strToSquare("d2"), strToSquare("d4"), QUIET);
    h.reward(WHITE, other, 10);  // 100
    while (h.score(WHITE, hot) <= Search::History::kMax - 64 * 64) h.reward(WHITE, hot, 64);
    int before = h.score(WHITE, hot);
    h.reward(WHITE, hot, 64);
    EXPECT_LE(h.score(WHITE, hot), Search::History::kMax);
    EXPECT_EQ(h.score(WHITE, hot), (before + 64 * 64) / 2);
    EXPECT_LT(h.score(WHITE, other), 100);  // halved too, at least once
    EXPECT_GT(h.score(WHITE, hot), h.score(WHITE, other));
}

// History is the one piece of state meant to carry across searches, and
// only when the caller passes the same table in. Searching B with a table
// already warmed up by a search of B must differ from searching B with a
// fresh table -- otherwise the table isn't actually influencing the
// search. (Warming it with an unrelated position isn't a reliable test:
// history's effect is small enough that it can leave every node count in
// B unchanged, which is what the first version of this test found.)
TEST(History, CarriesAcrossSearchesOnlyWhenPassedIn) {
    BitBoard b;
    ASSERT_TRUE(b.setFromFEN(kPositionB));
    Search::Limits limits;
    limits.depth = 5;

    std::string fresh = withoutTimes(captureThink(b, limits));

    Search::History shared;
    captureThink(b, limits, &shared);
    std::string warmed = withoutTimes(captureThink(b, limits, &shared));

    EXPECT_NE(warmed, fresh);
}

// Same property through think(), the path every UCI "go" takes.
TEST(Search, NoStateLeaksBetweenSearches_Think) {
    BitBoard a, b;
    ASSERT_TRUE(a.setFromFEN(kPositionA));
    ASSERT_TRUE(b.setFromFEN(kPositionB));
    Search::Limits limits;
    limits.depth = 5;

    std::string fresh = withoutTimes(captureThink(b, limits));
    captureThink(a, limits);
    std::string afterA = withoutTimes(captureThink(b, limits));

    EXPECT_EQ(afterA, fresh);
}

TEST(Eval, StartPositionIsBalanced) {
    BitBoard board;
    EXPECT_EQ(Eval::evaluate(board), 0);
}

TEST(Eval, MaterialAdvantageFavorsTheSideThatHasIt) {
    BitBoard board;
    // White is up a queen (900); side to move is White, so eval should
    // report a positive score from White's perspective.
    ASSERT_TRUE(board.setFromFEN("4k3/8/8/8/8/8/8/Q3K3 w - - 0 1"));
    EXPECT_EQ(Eval::evaluate(board), Eval::QUEEN_VALUE);

    // Same material difference, but Black to move: eval is always from
    // the side-to-move's perspective, so the down-a-queen side sees it as
    // negative.
    ASSERT_TRUE(board.setFromFEN("4k3/8/8/8/8/8/8/Q3K3 b - - 0 1"));
    EXPECT_EQ(Eval::evaluate(board), -Eval::QUEEN_VALUE);
}

TEST(Search, FindsMateInOne) {
    BitBoard board;
    // White rook a1, king e1; Black king g8 boxed in by its own pawns --
    // Ra8 is mate.
    ASSERT_TRUE(board.setFromFEN("6k1/5ppp/8/8/8/8/8/R3K3 w - - 0 1"));

    Search::Limits limits;
    limits.depth = 2;
    std::string output = captureThink(board, limits);

    EXPECT_EQ(lastLine(output), "bestmove a1a8");
    EXPECT_NE(output.find("score mate 1"), std::string::npos)
        << "expected UCI's mate-in-N-moves notation (not a raw cp value); got:\n"
        << output;
}

TEST(Search, StalemateScoresZero) {
    BitBoard board;
    // Classic stalemate: Black king a8 has no legal move and isn't in
    // check (White king b6, White queen c7 covers every escape square).
    ASSERT_TRUE(board.setFromFEN("k7/2Q5/1K6/8/8/8/8/8 b - - 0 1"));
    ASSERT_FALSE(board.inCheck(BLACK));
    ASSERT_TRUE(board.generateLegalMoves().empty());

    Search::Limits limits;
    limits.depth = 1;
    std::string output = captureThink(board, limits);

    EXPECT_NE(output.find("score cp 0"), std::string::npos) << output;
    EXPECT_EQ(lastLine(output), "bestmove 0000");
}
