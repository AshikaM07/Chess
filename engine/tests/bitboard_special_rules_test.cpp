// BitBoard versions of special_rules_test.cpp's scenarios, plus the
// promotion-capture case -- all three are exactly the "common bugs" Week 8
// flags, and BitBoard just got an entirely new pin/check-mask legality
// algorithm (replacing make/unmake+inCheck), so these need their own
// verification against it, not just against Board's.
#include <gtest/gtest.h>
#include <algorithm>
#include "../src/bitboard.h"

namespace {
Move findMove(BitBoard &board, Square from, Square to, MoveFlag flag) {
    for (const Move &m : board.generateLegalMoves()) {
        if (m.from() == from && m.to() == to && m.flag() == flag) return m;
    }
    ADD_FAILURE() << "expected move " << squareToStr(from) << squareToStr(to)
                  << " (flag " << flag << ") not found among legal moves";
    return Move{};
}
}  // namespace

TEST(BitBoardSpecialRules, CastlingRightLostWhenRookIsCaptured) {
    BitBoard board;
    ASSERT_TRUE(board.setFromFEN("4k3/8/8/8/8/6n1/8/4K2R b K - 0 1"));
    ASSERT_TRUE(board.castlingRights() & WK_CASTLE);

    Square g3 = strToSquare("g3");
    Square h1 = strToSquare("h1");
    Move capture = findMove(board, g3, h1, CAPTURE);
    board.makeMove(capture);

    EXPECT_FALSE(board.castlingRights() & WK_CASTLE);
}

TEST(BitBoardSpecialRules, EnPassantCannotExposeKingOnRank) {
    BitBoard board;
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

// A rook pinned against its own king along a file may still slide along
// that file (including capturing the pinner), but not step off it.
TEST(BitBoardSpecialRules, PinnedRookRestrictedToPinRay) {
    BitBoard board;
    // White king e1, white rook e4, black rook e8: rook is pinned along the
    // e-file. It may move to e2/e3/e5/e6/e7 or capture on e8, but a2 (off
    // the file) must not appear.
    ASSERT_TRUE(board.setFromFEN("4r1k1/8/8/8/4R3/8/8/4K3 w - - 0 1"));
    std::vector<Move> legal = board.generateLegalMoves();

    Square e4 = strToSquare("e4"), a4 = strToSquare("a4"), e8 = strToSquare("e8");
    bool canMoveOffFile = std::any_of(legal.begin(), legal.end(),
                                       [&](const Move &m) { return m.from() == e4 && m.to() == a4; });
    bool canCapturePinner = std::any_of(legal.begin(), legal.end(), [&](const Move &m) {
        return m.from() == e4 && m.to() == e8 && m.flag() == CAPTURE;
    });

    EXPECT_FALSE(canMoveOffFile);
    EXPECT_TRUE(canCapturePinner);
}

// Double check: only the king may move. A piece that could otherwise
// capture one checker, or block the other, still can't -- one move can't
// address two checkers at once.
TEST(BitBoardSpecialRules, DoubleCheckOnlyKingMoves) {
    BitBoard board;
    // White king e1 double-checked by rook e8 (file) and knight d3 (which
    // white's own knight on b2 could otherwise capture).
    ASSERT_TRUE(board.setFromFEN("4r1k1/8/8/8/8/3n4/1N6/4K3 w - - 0 1"));
    std::vector<Move> legal = board.generateLegalMoves();

    Square e1 = strToSquare("e1");
    bool allKingMoves =
        std::all_of(legal.begin(), legal.end(), [&](const Move &m) { return m.from() == e1; });

    EXPECT_TRUE(allKingMoves);
    EXPECT_FALSE(legal.empty());
}

// A pawn one step from promoting, with an enemy piece on both diagonals,
// must generate all 4 promotion-capture flags on each capture -- easy to
// miss if promotion and capture are handled as separate code paths that
// don't compose.
TEST(BitBoardSpecialRules, PromotionCapturesAreGenerated) {
    BitBoard board;
    ASSERT_TRUE(board.setFromFEN("2n1n3/3P4/8/8/8/8/8/4K2k w - - 0 1"));

    Square d7 = strToSquare("d7");
    Square c8 = strToSquare("c8");
    Square e8 = strToSquare("e8");
    std::vector<Move> legal = board.generateLegalMoves();

    for (Square to : {c8, e8}) {
        for (MoveFlag flag : {PROMO_Q_CAPTURE, PROMO_R_CAPTURE, PROMO_B_CAPTURE, PROMO_N_CAPTURE}) {
            bool present = std::any_of(legal.begin(), legal.end(), [&](const Move &m) {
                return m.from() == d7 && m.to() == to && m.flag() == flag;
            });
            EXPECT_TRUE(present) << "missing promotion-capture to " << squareToStr(to) << " flag "
                                  << flag;
        }
    }
}

// Null move (Weeks 11-13, for null-move pruning): only the side to move and
// the en passant square change, the hash follows incrementally, and unmake
// restores everything -- including through a real move made after the pass.
TEST(BitBoardSpecialRules, NullMoveFlipsSideClearsEnPassantAndUnmakes) {
    const std::string fen = "rnbqkbnr/ppp1pppp/8/3pP3/8/8/PPPP1PPP/RNBQKBNR w KQkq d6 0 3";
    BitBoard board;
    ASSERT_TRUE(board.setFromFEN(fen));
    const uint64_t before = board.hash();

    board.makeNullMove();
    BitBoard expected;
    ASSERT_TRUE(expected.setFromFEN("rnbqkbnr/ppp1pppp/8/3pP3/8/8/PPPP1PPP/RNBQKBNR b KQkq - 0 3"));
    EXPECT_EQ(board.sideToMove(), BLACK);
    EXPECT_EQ(board.epSquare(), NO_SQUARE);
    EXPECT_EQ(board.hash(), board.computeZobristHash());
    EXPECT_EQ(board.hash(), expected.hash());
    EXPECT_EQ(board.generateLegalMoves().size(), expected.generateLegalMoves().size());

    // A real move after the pass, then both undone in order.
    std::vector<Move> moves = board.generateLegalMoves();
    ASSERT_FALSE(moves.empty());
    board.makeMove(moves.front());
    EXPECT_EQ(board.hash(), board.computeZobristHash());
    board.unmakeMove();
    board.unmakeNullMove();

    EXPECT_EQ(board.toFEN(), fen);
    EXPECT_EQ(board.hash(), before);
    EXPECT_EQ(board.hash(), board.computeZobristHash());
    // The en passant capture exd6 is legal again after the unmake.
    findMove(board, makeSquare(4, 4), makeSquare(3, 5), EN_PASSANT);
}
