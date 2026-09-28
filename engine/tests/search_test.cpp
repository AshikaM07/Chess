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
std::string captureThink(BitBoard board, const Search::Limits &limits) {
    std::ostringstream captured;
    std::streambuf *old = std::cout.rdbuf(captured.rdbuf());
    std::atomic<bool> stop{false};
    Search::think(board, limits, stop);
    std::cout.rdbuf(old);
    return captured.str();
}

std::string lastLine(const std::string &text) {
    size_t end = text.find_last_not_of('\n');
    if (end == std::string::npos) return "";
    size_t start = text.rfind('\n', end);
    return text.substr(start == std::string::npos ? 0 : start + 1, end - start);
}
}  // namespace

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
