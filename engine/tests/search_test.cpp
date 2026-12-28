// Phase 2, Weeks 1-2: material eval and negamax with mate/stalemate
// scoring. Search::think writes UCI output straight to stdout (it's meant
// to be driven by the UCI loop, not called for its return value), so
// these tests redirect std::cout the same way BoardPrint's tests do and
// parse the "bestmove"/"info" lines back out.
#include <gtest/gtest.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <sstream>
#include <string>
#include "../src/eval.h"
#include "../src/bench_positions.h"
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
    // A fresh table per call: these tests are about one search at a time.
    Search::TranspositionTable tt(1);
    Search::think(board, limits, stop, tt, history ? *history : fresh);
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
// search.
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

namespace {
Move uciMove(BitBoard &board, const std::string &uci) {
    for (const Move &m : board.generateLegalMoves())
        if (moveToUCI(m) == uci) return m;
    ADD_FAILURE() << "no legal move " << uci;
    return Move{};
}
}  // namespace

// A mate score counts plies from the root, so the table stores it relative
// to the node and converts it back for whoever probes it.
TEST(TranspositionTable, MateScoresAreStoredRelativeToTheNode) {
    using namespace Search;
    // Found at ply 10, mating at ply 13: 3 plies from that node.
    EXPECT_EQ(scoreToTT(MATE_SCORE - 13, 10), MATE_SCORE - 3);
    // Probed from ply 4: mate at ply 7 on the prober's scale.
    EXPECT_EQ(scoreFromTT(MATE_SCORE - 3, 4), MATE_SCORE - 7);
    // Being mated: same, mirrored.
    EXPECT_EQ(scoreToTT(-(MATE_SCORE - 13), 10), -(MATE_SCORE - 3));
    EXPECT_EQ(scoreFromTT(-(MATE_SCORE - 3), 4), -(MATE_SCORE - 7));
    // Ordinary scores don't depend on ply.
    EXPECT_EQ(scoreToTT(-450, 10), -450);
    EXPECT_EQ(scoreFromTT(900, 4), 900);
}

// Always-replace, except that a fail-low store (no move) keeps the move
// already stored for the same position.
TEST(TranspositionTable, AlwaysReplaceButFailLowKeepsTheMove) {
    using namespace Search;
    TranspositionTable tt(1);
    const uint64_t a = 0x1234'5678'9ABC'DEF0ull;
    const uint64_t b = a + tt.entryCount();  // same slot, different position
    const Move m(12, 28, QUIET);             // e2e4

    tt.store(a, 6, 50, Bound::EXACT, m, 0);
    tt.store(a, 2, -20, Bound::UPPER, Move{}, 0);  // shallower, fail-low: still replaces
    TTEntry e;
    ASSERT_TRUE(tt.probe(a, 0, e));
    EXPECT_EQ(e.depth, 2);
    EXPECT_EQ(e.score, -20);
    EXPECT_EQ(e.bound, Bound::UPPER);
    EXPECT_TRUE(e.move == m) << "a fail-low store must not erase the stored move";

    tt.store(b, 1, 0, Bound::LOWER, Move(1, 18, QUIET), 0);
    EXPECT_FALSE(tt.probe(a, 0, e)) << "slot now holds b; a must read as a miss";
    EXPECT_EQ(tt.stats.collisions, 1u);
    EXPECT_EQ(tt.stats.evictions, 1u);
    ASSERT_TRUE(tt.probe(b, 0, e));
    EXPECT_TRUE(e.move == Move(1, 18, QUIET));
}

// The mate-distance test for the classic TT bug. Q is a mate in 3 (5 plies):
// 1.Re7 Kc8 (forced) 2.Rd2 Kb8 3.Rd8#. Searching Q stores entries for
// R (after 1.Re7, at ply 1) and P (after 1...Kc8, at ply 2). Then R and P
// are searched as new roots with that same table -- as happens on the next
// move of a game -- at depths 1-4. Whatever depth, any mate score must give
// the true distance from the new root: P mates in 2 (3 plies), R is mated
// in 2 (4 plies). Without the ply adjustment, P's stored mate reads as
// 2 plies too far away, and R's as 1.
TEST(Search, TTMateDistanceIsRightWhenReusedAtAnotherPly) {
    using Search::MATE_SCORE;
    BitBoard q, r, p;
    ASSERT_TRUE(q.setFromFEN("3k4/8/8/8/4R3/1K6/4R3/8 w - - 0 1"));
    Search::TranspositionTable tt(16);
    // Depth 7: the tuned eval (Week 15) orders 2.Rd2, a quiet move, late
    // enough for LMR to reduce it, so depth 6 no longer sees the mate.
    Search::SearchResult qr = Search::iterativeDeepening(q, 7, &tt);
    ASSERT_EQ(qr.score, MATE_SCORE - 5);
    ASSERT_EQ(moveToUCI(qr.bestMove), "e4e7");

    r = q;
    r.makeMove(uciMove(r, "e4e7"));
    p = r;
    p.makeMove(uciMove(p, "d8c8"));

    struct Case {
        const char *name;
        BitBoard board;
        int trueScore;  // relative to that board as the root
        int minDepthToSeeIt;
    };
    for (const Case &c : {Case{"P (mate in 2)", p, MATE_SCORE - 3, 3},
                          Case{"R (mated in 2)", r, -(MATE_SCORE - 4), 4}}) {
        SCOPED_TRACE(c.name);
        // The test is only meaningful if Q's search actually left a mate
        // score for this position in the table.
        Search::TTEntry e;
        ASSERT_TRUE(tt.probe(c.board.hash(), 0, e));
        ASSERT_GT(std::abs(e.score), MATE_SCORE - Search::MATE_PLY_THRESHOLD);

        for (int depth = 1; depth <= 4; depth++) {
            Search::TranspositionTable warm = tt;  // same warmed table for every depth
            Search::SearchResult res = Search::iterativeDeepening(c.board, depth, &warm);
            bool isMate = std::abs(res.score) > MATE_SCORE - Search::MATE_PLY_THRESHOLD;
            if (isMate || depth >= c.minDepthToSeeIt) {
                EXPECT_EQ(res.score, c.trueScore) << "depth " << depth;
            }
            // Reference check: without a table, the same depth reports the
            // same distance once it can see the mate at all.
            if (depth >= c.minDepthToSeeIt) {
                EXPECT_EQ(Search::negamaxReference(c.board, depth).score, c.trueScore);
            }
        }
    }
}

// The horizon effect, and quiescence fixing it. Each position has a
// capture whose refutation lands one ply past the search depth (a queen
// grabbing a defended piece, trading itself for a rook). Without
// quiescence, the score swings from depth to depth as the refutation
// falls just inside or just outside the horizon. With it, the score stays
// put, near the material that's really there once the captures play out.
//
// Since Weeks 9-10 the eval has piece-square tables, so deeper searches
// legitimately find small positional differences. The check is: with
// quiescence, the spread across depths 1-5 is at most 100 and within 110
// of the material outcome; without it, the spread is at least 100 and at
// least 3x the spread with it -- "well beyond positional noise". (Before
// PSTs it asserted exact equality; the pawn-grab cases it used then had a
// horizon swing too close to the PST noise, so they were swapped for
// queen-grabs-a-defended-knight. Step 2's tapered eval shrank the exd5
// case's swing to 107, under the first fixed threshold of 150, which is
// why the threshold became relative. The isolated-pawn term then shrank it
// to 87: that case's horizon error was only about a pawn by nature (exd5
// vs. Rxd5), too close to positional noise for any eval with structure
// terms, so it became the same idea at piece scale -- Rxd5? cxd5, a rook
// taking a pawn-defended knight, about a 500 cp swing. Week 15's tuned,
// tapered material made the target the position's own static eval,
// rather than hand-written piece-value sums.)
TEST(Search, QuiescenceRemovesHorizonOscillation) {
    struct Case {
        const char *fen;
    } cases[] = {
        {"4k3/8/4p3/3n4/8/8/8/3QK3 w - - 0 1"},  // Qxd5?? exd5
        {"4k3/8/2p5/3n4/8/8/8/3RK3 w - - 0 1"},  // Rxd5? cxd5
        {"3rk3/8/8/8/8/8/3Q4/4K3 w - - 0 1"},  // Qxd8+? Kxd8
        {"3qk3/8/8/8/3N4/4P3/8/4K3 b - - 0 1"},  // Qxd4?? exd4, Black to move
        {"r1bqkbnr/pppp1ppp/2n5/4p3/3PP3/5N2/PPP2PPP/RNBQKB1R b KQkq - 0 3"},  // open centre
    };
    for (const Case &c : cases) {
        SCOPED_TRACE(c.fen);
        BitBoard board;
        ASSERT_TRUE(board.setFromFEN(c.fen));
        // The true score: each capture is a blunder, so it's the position as
        // it stands -- its static eval. (Before Week 15 this was written in
        // as piece-value sums, e.g. 900 - 320 - 100; the tuned material is
        // tapered, so it's computed instead.)
        const int trueScore = Eval::evaluate(board);
        std::string without, with;
        int loQ = INT32_MAX, hiQ = INT32_MIN, loNoQ = INT32_MAX, hiNoQ = INT32_MIN;
        for (int depth = 1; depth <= 5; depth++) {
            int noQ = Search::alphaBeta(board, depth, nullptr, nullptr, false).score;
            int q = Search::alphaBeta(board, depth, nullptr, nullptr, true).score;
            loQ = std::min(loQ, q), hiQ = std::max(hiQ, q);
            loNoQ = std::min(loNoQ, noQ), hiNoQ = std::max(hiNoQ, noQ);
            without += " " + std::to_string(noQ);
            with += " " + std::to_string(q);
            EXPECT_LE(std::abs(q - trueScore), 110) << "with quiescence, depth " << depth;
        }
        EXPECT_LE(hiQ - loQ, 100) << "with quiescence the score still swings:" << with;
        // The position really is a horizon case: without quiescence its
        // score swings well beyond positional noise. Otherwise the checks
        // above prove nothing.
        EXPECT_GE(hiNoQ - loNoQ, 100) << "no real swing without quiescence:" << without;
        EXPECT_GE(hiNoQ - loNoQ, 3 * (hiQ - loQ))
            << "without quiescence the swing isn't clearly beyond positional noise:" << without
            << " vs" << with;
        std::printf("  %-66s without:%s | with:%s\n", c.fen, without.c_str(), with.c_str());
    }
}

TEST(Eval, StartPositionIsBalanced) {
    BitBoard board;
    EXPECT_EQ(Eval::evaluate(board), 0);
}

TEST(Eval, MaterialAdvantageFavorsTheSideThatHasIt) {
    BitBoard board;
    // White is up a queen (900, give or take piece-square adjustments);
    // side to move is White, so the eval is clearly positive.
    ASSERT_TRUE(board.setFromFEN("4k3/8/8/8/8/8/8/Q3K3 w - - 0 1"));
    int whiteToMove = Eval::evaluate(board);
    EXPECT_GT(whiteToMove, Eval::QUEEN_VALUE - 150);
    EXPECT_LT(whiteToMove, Eval::QUEEN_VALUE + 150);

    // Same position, Black to move: eval is always from the side-to-move's
    // perspective, so it's exactly the negation.
    ASSERT_TRUE(board.setFromFEN("4k3/8/8/8/8/8/8/Q3K3 b - - 0 1"));
    EXPECT_EQ(Eval::evaluate(board), -whiteToMove);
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

// Null-move pruning (Weeks 11-13) must never fire in king-and-pawn endings,
// where zugzwang is common and "passing" is a fiction. So for the side to
// move having only pawns, the search must be identical with null move on
// and off. With the guard removed, at least one of these differs (the
// planted-bug check in docs/LOG.md): it's the guard that holds this, not
// the positions being too simple for null move to matter.
TEST(Search, NullMoveNeverFiresInPawnEndings) {
    const char *fens[] = {
        "8/8/3k4/3P4/3K4/8/8/8 w - - 0 1",      // opposition, either side to move
        "8/8/3k4/3P4/3K4/8/8/8 b - - 0 1",
        "8/8/8/4k3/4P3/4K3/8/8 w - - 0 1",
        "8/8/1k6/8/1KP5/8/8/8 w - - 0 1",
        "8/k7/3p4/p2P1p2/P2P1P2/8/8/K7 w - - 0 1",  // Lasker-Reichhelm (triangulation)
        "8/8/p1k5/P7/1K6/8/8/8 w - - 0 1",
        "8/5k2/8/5PK1/8/8/8/8 b - - 0 1",
        "8/8/4k3/4p3/4P3/4K3/8/8 w - - 0 1",      // blocked pawns, mutual zugzwang
        "8/pp3k2/8/PP6/8/5K2/8/8 w - - 0 1",
        "8/8/2p5/2P5/3k4/8/3K4/8 b - - 0 1",
    };
    Search::Features off;
    off.nullMove = false;
    int searchedWithNullOff = 0;
    for (const char *fen : fens) {
        SCOPED_TRACE(fen);
        BitBoard board;
        ASSERT_TRUE(board.setFromFEN(fen));
        Search::TranspositionTable ttOn(4), ttOff(4);
        Search::SearchResult on = Search::iterativeDeepening(board, 9, &ttOn);
        Search::SearchResult offRes =
            Search::iterativeDeepening(board, 9, &ttOff, true, true, off);
        EXPECT_EQ(on.score, offRes.score);
        EXPECT_EQ(on.bestMove, offRes.bestMove);
        EXPECT_EQ(on.nodes, offRes.nodes);
        EXPECT_EQ(on.stats.nullMoveTries, 0u);
        searchedWithNullOff++;
    }
    EXPECT_EQ(searchedWithNullOff, 10);
}

// With pieces on the board, null move does fire -- and must not hide a
// forced mate deep enough for it to be tried (depth 3+, unlike the mate in
// one above). Doubled rooks: Rd8+ Rxd8 Rxd8#.
TEST(Search, FindsMateInTwoWithNullMoveOn) {
    BitBoard board;
    ASSERT_TRUE(board.setFromFEN("2r3k1/5ppp/8/8/8/8/3R1PPP/3R2K1 w - - 0 1"));
    Search::TranspositionTable tt(4);
    Search::SearchResult r = Search::iterativeDeepening(board, 6, &tt);
    EXPECT_EQ(r.score, Search::MATE_SCORE - 3);
    // Null move isn't tried here any more: the mate is found by depth 3, and
    // from then on every window is a mate score, where null move is skipped
    // (counter tests, docs/LOG.md). NullMoveOnFindsAMateThatReallyMates
    // covers null move on a mating search.
}

namespace {
// Mate verification for the combined configuration (every search feature on,
// TT on). forcesMate: can the side to move force checkmate within `plies`
// plies? A small proof search, independent of the engine's pruning: at the
// attacker's nodes some move must work (`first` is tried first), at the
// defender's nodes every move must.
bool forcesMate(BitBoard &board, int plies, const Move *first = nullptr);

bool everyReplyIsMated(BitBoard &board, int plies) {
    std::vector<Move> replies = board.generateLegalMoves();
    if (replies.empty()) return board.inCheck(board.sideToMove());  // mate yes, stalemate no
    if (plies <= 0) return false;
    for (const Move &m : replies) {
        board.makeMove(m);
        bool ok = forcesMate(board, plies - 1);
        board.unmakeMove();
        if (!ok) return false;
    }
    return true;
}

bool forcesMate(BitBoard &board, int plies, const Move *first) {
    if (plies <= 0) return false;
    std::vector<Move> moves = board.generateLegalMoves();
    if (first) {
        auto it = std::find(moves.begin(), moves.end(), *first);
        if (it == moves.end()) return false;
        std::rotate(moves.begin(), it, it + 1);
        moves.resize(1);  // only the given move counts
    }
    for (const Move &m : moves) {
        board.makeMove(m);
        bool ok = everyReplyIsMated(board, plies - 1);
        board.unmakeMove();
        if (ok) return true;
    }
    return false;
}
}  // namespace

// Mate scores with every search feature on and the TT warm (Weeks 11-13).
// TTMateDistanceIsRightWhenReusedAtAnotherPly checks exact distances with
// the TT's ply adjustment; with every feature on, a later mate than the
// shortest is allowed (pruning can delay finding it; docs/LOG.md, check
// extensions), but a mate that isn't there is not. For every mate score returned: if the engine claims to mate
// in N plies, its best move must force mate within N plies against every
// defence; if it claims to be mated in N, every move it has must lose
// within N. Q and its successors R, P (as in the distance test), searched
// with one table carried along, plus the doubled-rook mate.
TEST(Search, MateScoresAreRealWithEveryFeatureOn) {
    using Search::MATE_SCORE;
    BitBoard q, r, p, rooks;
    ASSERT_TRUE(q.setFromFEN("3k4/8/8/8/4R3/1K6/4R3/8 w - - 0 1"));
    ASSERT_TRUE(rooks.setFromFEN("2r3k1/5ppp/8/8/8/8/3R1PPP/3R2K1 w - - 0 1"));
    r = q;
    r.makeMove(uciMove(r, "e4e7"));
    p = r;
    p.makeMove(uciMove(p, "d8c8"));

    Search::TranspositionTable tt(16);  // shared: warm from each search to the next
    int mateScoresChecked = 0;
    struct Case {
        const char *name;
        BitBoard *board;
    };
    for (const Case &c : {Case{"Q", &q}, Case{"R", &r}, Case{"P", &p}, Case{"doubled rooks", &rooks}}) {
        for (int depth = 1; depth <= 8; depth++) {
            SCOPED_TRACE(std::string(c.name) + " depth " + std::to_string(depth));
            Search::SearchResult res = Search::iterativeDeepening(*c.board, depth, &tt);
            int plies = MATE_SCORE - std::abs(res.score);
            if (plies > Search::MATE_PLY_THRESHOLD) continue;  // not a mate score
            mateScoresChecked++;
            BitBoard b = *c.board;
            if (res.score > 0) {
                EXPECT_TRUE(forcesMate(b, plies, &res.bestMove))
                    << "claims mate in " << plies << " plies with " << moveToUCI(res.bestMove);
            } else {
                EXPECT_TRUE(everyReplyIsMated(b, plies)) << "claims to be mated in " << plies;
            }
        }
    }
    EXPECT_GE(mateScoresChecked, 20) << "too few mate scores to test anything";
}

// Draw rules in the search (DESIGN.md, repetition and the fifty-move rule).
namespace {
void playMoves(BitBoard &board, std::initializer_list<const char *> moves) {
    for (const char *m : moves) board.makeMove(uciMove(board, m));
}
Search::Features withoutDrawRules() {
    Search::Features f;
    f.repetition = false;
    return f;
}
}  // namespace

// White Kb2 Qa1 vs. Black Kh8, clock 99. No mate in one, no capture, no
// pawn: every White move reaches half-move 100, a draw. One ply short (98)
// it's an ordinary queen-up position.
TEST(Search, FiftyMoveRuleDrawsAtTheHundredthHalfMove) {
    BitBoard board;
    ASSERT_TRUE(board.setFromFEN("7k/8/8/8/8/8/1K6/Q7 w - - 99 80"));
    // Depth 1 pins the limit to exactly 100: a deeper search would also
    // reach 101 one ply later and draw there.
    EXPECT_EQ(Search::iterativeDeepening(board, 1).score, 0);
    EXPECT_EQ(Search::iterativeDeepening(board, 4).score, 0);
    EXPECT_GT(Search::iterativeDeepening(board, 4, nullptr, true, true, withoutDrawRules()).score, 500);

    ASSERT_TRUE(board.setFromFEN("7k/8/8/8/8/8/1K6/Q7 w - - 98 80"));
    EXPECT_GT(Search::iterativeDeepening(board, 1).score, 500) << "half-move 99 is no draw yet";
}

// Mate takes precedence over the fifty-move rule: a mate on the hundredth
// half-move (Qa8# or Qg7#) is checkmate, not a draw.
TEST(Search, MateOnTheHundredthHalfMoveIsStillMate) {
    BitBoard board;
    ASSERT_TRUE(board.setFromFEN("6k1/8/6K1/8/8/8/8/Q7 w - - 99 80"));
    Search::SearchResult r = Search::iterativeDeepening(board, 3);
    EXPECT_EQ(r.score, Search::MATE_SCORE - 1);
    // Qa8# and Qg7# both mate; whichever is played must be checkmate.
    board.makeMove(r.bestMove);
    EXPECT_TRUE(board.inCheck(board.sideToMove()) && board.generateLegalMoves().empty())
        << moveToUCI(r.bestMove) << " doesn't mate";
}

// The game history counts, not just the search tree. White Kb2 Qa1, Black
// Kh8. After 1.Qb1 Kg8 2.Qa1 Kh8 3.Qb1, Black (a queen down) is to move;
// 3...Kg8 would repeat the position after 1...Kg8 -- a draw by the
// engine's rule, its best result by far. Without detection it's just a lost
// position.
TEST(Search, LosingSideTakesARepetitionFromTheGameHistory) {
    BitBoard board;
    ASSERT_TRUE(board.setFromFEN("7k/8/8/8/8/8/1K6/Q7 w - - 0 1"));
    playMoves(board, {"a1b1", "h8g8", "b1a1", "g8h8", "a1b1"});
    Search::SearchResult with = Search::iterativeDeepening(board, 4);
    EXPECT_EQ(with.score, 0);
    EXPECT_EQ(moveToUCI(with.bestMove), "h8g8");
    EXPECT_GT(with.stats.repetitionDraws, 0u);
    Search::SearchResult without =
        Search::iterativeDeepening(board, 4, nullptr, true, true, withoutDrawRules());
    EXPECT_LT(without.score, -500);
}

// The same history from the winning side: after 1.Qb1 Kg8 2.Qa1 Kh8,
// White is to move and 3.Qb1 would repeat the position after 1.Qb1. White
// must not choose it, and must still score its material.
TEST(Search, WinningSideAvoidsARepetitionFromTheGameHistory) {
    BitBoard board;
    ASSERT_TRUE(board.setFromFEN("7k/8/8/8/8/8/1K6/Q7 w - - 0 1"));
    playMoves(board, {"a1b1", "h8g8", "b1a1", "g8h8"});
    Search::SearchResult r = Search::iterativeDeepening(board, 4);
    EXPECT_NE(moveToUCI(r.bestMove), "a1b1");
    EXPECT_GT(r.score, 500);
}

// LMR and null-move invariants (counter tests). The search counts each
// reduction or null move that breaks a rule, from facts recorded apart from
// the condition that allowed it; over every bench position at depth 7 all
// of those counts must be 0, while reductions and null moves did happen.
//   LMR: never a capture or promotion, a killer, a checking move, a move at
//   a node in check, or one of the first three moves; the reduced depth is
//   at least 1 (reduction <= depth - 2); a reduced move that beats alpha is
//   always searched again at full depth.
//   Null move: never in check, never at a PV node, never with only king and
//   pawns, never right after another null move; R is 2, or 3 at depth > 6;
//   a null cutoff never returns a mate score.
void expectSearchInvariants(const Search::CutoffStats &s) {
    EXPECT_GT(s.lmrReduced, 0u) << "no reductions: the LMR checks test nothing";
    EXPECT_GT(s.nullMoveTries, 0u) << "no null moves: the null-move checks test nothing";
    EXPECT_EQ(s.lmrReducedCapture, 0u);
    EXPECT_EQ(s.lmrReducedKiller, 0u);
    EXPECT_EQ(s.lmrReducedCheck, 0u);
    EXPECT_EQ(s.lmrReducedInCheck, 0u);
    EXPECT_EQ(s.lmrReducedEarly, 0u);
    EXPECT_EQ(s.lmrReducedTooDeep, 0u);
    EXPECT_EQ(s.lmrBeatAlphaNoReSearch, 0u);
    EXPECT_EQ(s.nullTriedInCheck, 0u);
    EXPECT_EQ(s.nullTriedAtPv, 0u);
    EXPECT_EQ(s.nullTriedPawnsOnly, 0u);
    EXPECT_EQ(s.nullTriedAfterNull, 0u);
    EXPECT_EQ(s.nullWrongReduction, 0u);
    EXPECT_EQ(s.nullCutoffMateScore, 0u);
}

TEST(Search, LmrAndNullMoveInvariantsHoldOnBenchPositions) {
    Search::CutoffStats total;
    for (const std::string &fen : kBenchPositions) {
        BitBoard board;
        ASSERT_TRUE(board.setFromFEN(fen));
        Search::TranspositionTable tt(16);
        total += Search::iterativeDeepening(board, 7, &tt).stats;
    }
    expectSearchInvariants(total);
    std::printf("  invariants over 50 bench positions, depth 7: %llu reductions (%llu re-searched), "
                "%llu null moves (%llu cut)\n",
                static_cast<unsigned long long>(total.lmrReduced),
                static_cast<unsigned long long>(total.lmrReSearches),
                static_cast<unsigned long long>(total.nullMoveTries),
                static_cast<unsigned long long>(total.nullMoveCutoffs));
}

// Null move in a mating attack: Black mates the exposed white king in three
// (starting 1...Bc5+). Null move is tried in the search (before the mate is
// found, while windows are still ordinary scores), and the move played
// really forces mate within the claimed number of plies (proved by
// forcesMate, independent of the engine's pruning).
TEST(Search, NullMoveOnFindsAMateThatReallyMates) {
    BitBoard board;
    ASSERT_TRUE(board.setFromFEN("r1b1kb1r/pppp1ppp/5q2/4n3/3KP3/2N3PN/PPP4P/R1BQ1B1R b kq - 0 1"));
    Search::TranspositionTable tt(16);
    Search::SearchResult r = Search::iterativeDeepening(board, 8, &tt);
    EXPECT_GT(r.stats.nullMoveTries, 0u);
    const int plies = Search::MATE_SCORE - r.score;
    ASSERT_GT(r.score, Search::MATE_SCORE - Search::MATE_PLY_THRESHOLD) << "no mate found";
    EXPECT_TRUE(forcesMate(board, plies, &r.bestMove))
        << moveToUCI(r.bestMove) << " doesn't force mate in " << plies << " plies";
}

// The null-move mate clamp, on positions that reach it. In king-and-rook
// against king, the mating net holds even if the stronger side passes, so
// a null-move search can come back with a mate score against an ordinary
// beta. The clamp must turn that into beta. These four were found among
// 9,426 positions from the last 30 plies of games that ended in mate: with
// the clamp removed, each produces a null cutoff that returns a mate score
// (docs/LOG.md, counter tests). Bench, WAC and 1,500 game positions never
// reach it.
TEST(Search, NullMoveClampsMateScoresWhereThePassStillMates) {
    const char *fens[] = {
        "5R2/8/8/8/6K1/8/6k1/8 b - - 0 1",
        "8/8/8/1k1K4/2R5/8/8/8 b - - 0 1",
        "8/8/8/8/4r3/2k5/4K3/8 w - - 0 1",
        "8/4k3/2K5/4R3/8/8/8/8 b - - 0 1",
    };
    for (const char *fen : fens) {
        SCOPED_TRACE(fen);
        BitBoard board;
        ASSERT_TRUE(board.setFromFEN(fen));
        Search::TranspositionTable tt(16);
        Search::SearchResult r = Search::iterativeDeepening(board, 7, &tt);
        EXPECT_GT(r.stats.nullMoveTries, 0u);
        EXPECT_EQ(r.stats.nullCutoffMateScore, 0u);
    }
}

// Week 14a: soft and hard time limits (DESIGN.md, time management).
TEST(TimeBudget, SoftWithinHardAndHardWithinAQuarterOfWhatsLeft) {
    for (int time : {50, 100, 300, 999, 1000, 5000, 10000, 60000, 600000}) {
        for (int inc : {0, 10, 100, 1000}) {
            for (int overhead : {0, 50, 200}) {
                SCOPED_TRACE("time " + std::to_string(time) + " inc " + std::to_string(inc) +
                             " overhead " + std::to_string(overhead));
                Search::Limits l;
                l.wtimeMs = l.btimeMs = time;
                l.wincMs = l.bincMs = inc;
                l.moveOverheadMs = overhead;
                Search::TimeBudget tb = Search::timeBudget(l, WHITE);
                EXPECT_GE(tb.softMs, 1);
                EXPECT_LE(tb.softMs, tb.hardMs);
                EXPECT_LE(tb.hardMs, std::max(1, (time - overhead) / 4));
                if (time < 1000) {  // the low-time floor
                    EXPECT_LE(tb.softMs, std::max(1, time / 20));
                    EXPECT_LE(tb.hardMs, std::max(1, time / 8));
                }
            }
        }
    }
}

TEST(TimeBudget, MovesToGoMovetimeAndNoClock) {
    Search::Limits l;
    l.wtimeMs = l.btimeMs = 60000;
    Search::TimeBudget sudden = Search::timeBudget(l, WHITE);
    EXPECT_EQ(sudden.softMs, 60000 / 30);
    l.movesToGo = 10;
    EXPECT_EQ(Search::timeBudget(l, WHITE).softMs, 60000 / 12) << "time / (movestogo + 2)";

    Search::Limits mt;
    mt.movetimeMs = 1000;
    mt.moveOverheadMs = 50;
    Search::TimeBudget m = Search::timeBudget(mt, WHITE);
    EXPECT_EQ(m.softMs, 950);
    EXPECT_EQ(m.hardMs, 950);

    Search::Limits inf;
    inf.infinite = true;
    EXPECT_EQ(Search::timeBudget(inf, WHITE).hardMs, 0);
    Search::Limits depth;
    depth.depth = 5;
    EXPECT_EQ(Search::timeBudget(depth, WHITE).hardMs, 0);

    // Black's clock is used for Black.
    Search::Limits b;
    b.wtimeMs = 100000;
    b.btimeMs = 3000;
    EXPECT_EQ(Search::timeBudget(b, BLACK).softMs, 3000 / 30);
}

// The real thing: with 100 ms on the clock and the default 50 ms overhead,
// think() must answer well inside the 50 ms that are really there. Worst of
// five runs from the start position and a middlegame.
TEST(TimeBudget, ThinkAnswersInsideAShortClock) {
    using Clock = std::chrono::steady_clock;
    long long worst = 0;
    for (const char *fen : {"rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1",
                            "r1bq1rk1/pp2bppp/2n1pn2/3p4/2PP4/2N1PN2/PP3PPP/R2QKB1R w KQ - 0 9"}) {
        BitBoard board;
        ASSERT_TRUE(board.setFromFEN(fen));
        for (int i = 0; i < 5; i++) {
            Search::Limits l;
            l.wtimeMs = l.btimeMs = 100;
            auto t0 = Clock::now();
            std::string out = captureThink(board, l);
            long long ms = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - t0).count();
            worst = std::max(worst, ms);
            EXPECT_NE(out.find("bestmove"), std::string::npos);
        }
    }
    EXPECT_LT(worst, 50) << "worst " << worst << " ms";
    std::printf("  go wtime 100: worst %lld ms over 10 searches\n", worst);
}

// Week 14c: insufficient material in the search. K+N vs K: every child is a
// certain draw, so the root scores exactly 0 (the root itself is never
// scored as a draw, it still returns a move). Without the draw rules the
// knight is worth its material.
TEST(Search, InsufficientMaterialScoresZero) {
    BitBoard board;
    ASSERT_TRUE(board.setFromFEN("8/8/4k3/8/8/3KN3/8/8 w - - 0 1"));
    Search::SearchResult r = Search::iterativeDeepening(board, 4);
    EXPECT_EQ(r.score, 0);
    EXPECT_TRUE(r.hasMove);
    EXPECT_GT(r.stats.insufficientMaterialDraws, 0u);
    EXPECT_GT(Search::iterativeDeepening(board, 4, nullptr, true, true, withoutDrawRules()).score, 100);

    // A near miss stays a normal search: K+N+N vs K scores its material.
    ASSERT_TRUE(board.setFromFEN("8/8/4k3/8/8/3KNN2/8/8 w - - 0 1"));
    EXPECT_GT(Search::iterativeDeepening(board, 4).score, 100);
}

// A capture into a certain draw is scored as one. White (K+B) is a rook
// down against Black (K+R), but Bxa2 takes the rook and leaves K+B vs K: a
// certain draw, which the side that's behind should take, and score as 0.
TEST(Search, CaptureIntoInsufficientMaterialIsADraw) {
    BitBoard board;
    // White Kc1 Bb1, Black Ke8 Ra2: Bxa2 wins the rook and reaches K+B vs K.
    ASSERT_TRUE(board.setFromFEN("4k3/8/8/8/8/8/r7/1BK5 w - - 0 1"));
    Search::SearchResult r = Search::iterativeDeepening(board, 3);
    EXPECT_EQ(moveToUCI(r.bestMove), "b1a2");
    EXPECT_EQ(r.score, 0);
}

// MultiPV (DESIGN.md): with 3 lines, every completed depth prints lines 1-3
// with three different first moves, best first, and bestmove is line 1's
// first move. Fewer legal moves than lines: one line per legal move.
TEST(Search, MultiPvReportsDistinctLinesBestFirst) {
    BitBoard board;
    ASSERT_TRUE(board.setFromFEN(kPositionB));
    Search::Limits limits;
    limits.depth = 5;
    limits.multiPV = 3;
    const std::string out = captureThink(board, limits);

    std::istringstream lines(out);
    std::string line;
    std::vector<std::string> firstMoves;
    std::vector<int> scores;
    int lastDepthSeen = 0;
    while (std::getline(lines, line)) {
        if (line.rfind("info depth 5 multipv ", 0) != 0) {
            if (line.rfind("info depth ", 0) == 0) {
                EXPECT_NE(line.find(" multipv "), std::string::npos) << line;
                lastDepthSeen = std::max(lastDepthSeen, std::atoi(line.c_str() + 11));
            }
            continue;
        }
        std::istringstream f(line);
        std::string tok, pvFirst;
        int index = 0, cp = 0;
        while (f >> tok) {
            if (tok == "multipv") f >> index;
            else if (tok == "cp") f >> cp;
            else if (tok == "pv") { f >> pvFirst; break; }
        }
        EXPECT_EQ(index, static_cast<int>(firstMoves.size()) + 1);
        firstMoves.push_back(pvFirst);
        scores.push_back(cp);
    }
    EXPECT_EQ(lastDepthSeen, 4);
    ASSERT_EQ(firstMoves.size(), 3u);
    EXPECT_NE(firstMoves[0], firstMoves[1]);
    EXPECT_NE(firstMoves[0], firstMoves[2]);
    EXPECT_NE(firstMoves[1], firstMoves[2]);
    EXPECT_GE(scores[0], scores[1]);
    EXPECT_GE(scores[1], scores[2]);
    EXPECT_EQ(lastLine(out), "bestmove " + firstMoves[0]);

    // Bare kings: Black's king on h8 has three moves (g8, g7, h7).
    BitBoard few;
    ASSERT_TRUE(few.setFromFEN("7k/8/8/8/8/8/8/K7 b - - 0 1"));
    const size_t legal = few.generateLegalMoves().size();
    ASSERT_EQ(legal, 3u);
    Search::Limits many;
    many.depth = 3;
    many.multiPV = 10;
    const std::string fewOut = captureThink(few, many);
    EXPECT_NE(fewOut.find("info depth 3 multipv " + std::to_string(legal) + " "), std::string::npos)
        << fewOut;
    EXPECT_EQ(fewOut.find("info depth 3 multipv " + std::to_string(legal + 1) + " "),
              std::string::npos);
}

// MultiPV 1 is the ordinary search: byte for byte the same output (times
// aside) as a search that never heard of the option.
TEST(Search, MultiPvOneIsTheOrdinarySearch) {
    BitBoard board;
    ASSERT_TRUE(board.setFromFEN(kPositionA));
    Search::Limits plain;
    plain.depth = 6;
    Search::Limits one = plain;
    one.multiPV = 1;
    EXPECT_EQ(withoutTimes(captureThink(board, plain)), withoutTimes(captureThink(board, one)));
}
