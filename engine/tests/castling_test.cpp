// Week 4: castling must be refused if the king starts in, passes through, or
// lands on an attacked square. Perft already covers this indirectly (Kiwipete
// and Positions 4-6 all have castling rights and match exactly), but these
// point straight at which of the three squares broke it, if one ever does.
#include <gtest/gtest.h>
#include <algorithm>
#include "../src/board.h"

namespace {
bool hasKingsideCastle(Board &board) {
    std::vector<Move> legal = board.generateLegalMoves();
    return std::any_of(legal.begin(), legal.end(),
                        [](const Move &m) { return m.flag() == KING_CASTLE; });
}
}  // namespace

// Control case: nothing attacking e1/f1/g1, so White O-O must be legal. If
// this one fails, the FEN skeleton itself is wrong, not the attacked-square
// check -- the three cases below build on this position.
TEST(Castling, LegalWhenNothingAttacksTheRelevantSquares) {
    Board board;
    ASSERT_TRUE(board.setFromFEN("4k3/8/8/8/8/8/8/4K2R w K - 0 1"));
    EXPECT_TRUE(hasKingsideCastle(board));
}

TEST(Castling, IllegalWhenKingStartsInCheck) {
    Board board;
    // Black rook e7: open e-file down to e1, king is in check.
    ASSERT_TRUE(board.setFromFEN("4k3/4r3/8/8/8/8/8/4K2R w K - 0 1"));
    ASSERT_TRUE(board.inCheck(WHITE));
    EXPECT_FALSE(hasKingsideCastle(board));
}

TEST(Castling, IllegalWhenPassingThroughAttackedSquare) {
    Board board;
    // Black rook f7: attacks f1 (the square the king passes through), not e1.
    ASSERT_TRUE(board.setFromFEN("4k3/5r2/8/8/8/8/8/4K2R w K - 0 1"));
    ASSERT_FALSE(board.inCheck(WHITE));
    EXPECT_FALSE(hasKingsideCastle(board));
}

TEST(Castling, IllegalWhenLandingOnAttackedSquare) {
    Board board;
    // Black rook g7: attacks g1 (where the king would land), not e1 or f1.
    ASSERT_TRUE(board.setFromFEN("4k3/6r1/8/8/8/8/8/4K2R w K - 0 1"));
    ASSERT_FALSE(board.inCheck(WHITE));
    EXPECT_FALSE(hasKingsideCastle(board));
}
