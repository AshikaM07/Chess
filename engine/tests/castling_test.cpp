// Week 4: castling must be refused if the king starts in, passes through, or
// lands on an attacked square. Perft already covers this indirectly (Kiwipete
// and Positions 4-6 all have castling rights and match exactly), but these
// point straight at which of the three squares broke it, if one ever does.
#include <gtest/gtest.h>
#include <algorithm>
#include "../src/board.h"

namespace {
bool hasCastle(Board &board, MoveFlag side) {
    std::vector<Move> legal = board.generateLegalMoves();
    return std::any_of(legal.begin(), legal.end(),
                        [side](const Move &m) { return m.flag() == side; });
}
bool hasKingsideCastle(Board &board) { return hasCastle(board, KING_CASTLE); }
bool hasQueensideCastle(Board &board) { return hasCastle(board, QUEEN_CASTLE); }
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

// Queen-side only: b1 is on the *rook's* path (a1->d1), not the king's
// (e1->c1), so only its emptiness matters, not whether it's attacked. Only
// checking "is d1/c1 attacked" and forgetting b1 needs no attack check (or,
// the opposite mistake, requiring b1 to be unattacked too) is a common bug
// in queen-side castling specifically -- this pins the correct behavior.
TEST(Castling, LegalWhenOnlyRooksPathSquareIsAttacked) {
    Board board;
    // Black rook b7: attacks b1 (rook's path, not king's), not a1/c1/d1/e1.
    ASSERT_TRUE(board.setFromFEN("4k3/1r6/8/8/8/8/8/R3K3 w Q - 0 1"));
    ASSERT_FALSE(board.inCheck(WHITE));
    EXPECT_TRUE(hasQueensideCastle(board));
}
