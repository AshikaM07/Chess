// Unit tests for individual special-move rules. Perft catches these too (a
// wrong node count somewhere), but only these tests point directly at which
// rule broke instead of "some node in a million-node tree is wrong."
#include <gtest/gtest.h>
#include <algorithm>
#include "../src/board.h"

namespace {
// Finds the one legal move from `from` to `to` with the given flag, or
// fails the test — every call site expects the move to exist.
Move findMove(Board &board, Square from, Square to, MoveFlag flag) {
    for (const Move &m : board.generateLegalMoves()) {
        if (m.from() == from && m.to() == to && m.flag() == flag) return m;
    }
    ADD_FAILURE() << "expected move " << squareToStr(from) << squareToStr(to)
                  << " (flag " << flag << ") not found among legal moves";
    return Move{};
}
}  // namespace

// A rook that's captured (never moved itself) must still lose its side the
// matching castling right -- the right is tied to the rook's square being
// occupied by *that* rook, not to the rook or king having moved.
TEST(SpecialRules, CastlingRightLostWhenRookIsCaptured) {
    Board board;
    ASSERT_TRUE(board.setFromFEN("4k3/8/8/8/8/6n1/8/4K2R b K - 0 1"));
    ASSERT_TRUE(board.castlingRights() & WK_CASTLE);

    Square g3 = strToSquare("g3");
    Square h1 = strToSquare("h1");
    Move capture = findMove(board, g3, h1, CAPTURE);
    board.makeMove(capture);

    EXPECT_FALSE(board.castlingRights() & WK_CASTLE);
}

// The en-passant pin: capturing en passant removes both the moving pawn and
// the captured pawn from the same rank in one move. If a king and an enemy
// rook/queen share that rank with only those two pawns between them, the
// capture must be illegal -- it would expose the king via discovered check
// along a rank that neither pawn was individually blocking.
TEST(SpecialRules, EnPassantCannotExposeKingOnRank) {
    Board board;
    // White king a5, white pawn e5, black pawn d5 (just double-pushed,
    // ep square d6), black rook h5. Legal right now: b5/c5/f5/g5 are empty
    // but the two pawns block the rook's view of the king. Removing both
    // pawns (the en passant capture) opens that rank.
    ASSERT_TRUE(board.setFromFEN("4k3/8/8/K2pP2r/8/8/8/8 w - d6 0 1"));
    ASSERT_FALSE(board.inCheck(WHITE));

    Square e5 = strToSquare("e5");
    Square d6 = strToSquare("d6");
    std::vector<Move> legal = board.generateLegalMoves();
    bool epMovePresent = std::any_of(legal.begin(), legal.end(), [&](const Move &m) {
        return m.from() == e5 && m.to() == d6 && m.flag() == EN_PASSANT;
    });

    EXPECT_FALSE(epMovePresent);
}
