// Weeks 7-8 step 3: SEE against exact answers. See DESIGN.md ("SEE: what
// it prunes, ...") for what SEE models and what it deliberately doesn't.
#include <gtest/gtest.h>
#include <algorithm>
#include <cstdio>
#include "../src/bench_positions.h"
#include "../src/bitboard.h"
#include "../src/eval.h"
#include "../src/see.h"

namespace {
Move findMove(BitBoard &board, const std::string &uci) {
    for (const Move &m : board.generateLegalMoves())
        if (moveToUCI(m) == uci) return m;
    ADD_FAILURE() << "no legal move " << uci;
    return Move{};
}

constexpr int kValue[] = {Eval::PAWN_VALUE, Eval::KNIGHT_VALUE, Eval::BISHOP_VALUE,
                          Eval::ROOK_VALUE, Eval::QUEEN_VALUE, 20000};

// SEE's own model, by brute force: recaptures on the square from
// pseudo-legal moves (a pinned piece may recapture), except that the king
// may only step onto a square that isn't attacked. Where SEE and the exact
// legal reference disagree, this must agree with SEE -- i.e. the only
// difference is legality (a pin), never SEE's arithmetic.
int pseudoExchange(BitBoard &b, Square to) {
    int best = 0;
    Color us = b.sideToMove();
    for (const Move &m : b.generatePseudoLegalMoves()) {
        if (m.to() != to || !m.isCapture() || m.flag() == EN_PASSANT || m.isPromotion()) continue;
        if (typeOfPiece(b.pieceAt(to)) == KING) continue;
        bool isKing = typeOfPiece(b.pieceAt(m.from())) == KING;
        int gain = kValue[typeOfPiece(b.pieceAt(to))];
        b.makeMove(m);
        if (isKing && b.inCheck(us)) {
            b.unmakeMove();
            continue;
        }
        best = std::max(best, gain - pseudoExchange(b, to));
        b.unmakeMove();
    }
    return best;
}

int pseudoReference(BitBoard b, const Move &m) {
    int gain = m.flag() == EN_PASSANT ? Eval::PAWN_VALUE : kValue[typeOfPiece(b.pieceAt(m.to()))];
    b.makeMove(m);
    return gain - pseudoExchange(b, m.to());
}
}  // namespace

TEST(See, HandCheckedExchanges) {
    struct Case {
        const char *fen, *move;
        int expected;
    } cases[] = {
        // Undefended pawn.
        {"4k3/8/8/3p4/4P3/8/8/4K3 w - - 0 1", "e4d5", 100},
        // Rook takes a pawn defended by a pawn: loses the exchange.
        {"4k3/2p5/3p4/8/8/8/3R4/4K3 w - - 0 1", "d2d6", 100 - 500},
        // X-ray: the second white rook behind the first recaptures, so
        // white ends a rook up. Without x-rays SEE would say 0.
        {"4k3/3r4/3r4/8/8/3R4/3R4/4K3 w - - 0 1", "d3d6", 500},
        // The king may recapture when nothing else attacks the square:
        // Rxd2 Rxd2 Kxd2 nets the queen.
        {"3rk3/8/8/8/8/8/3q4/3RK3 w - - 0 1", "d1d2", 900},
        // Same, but a bishop also covers d2: Rxd2 Bxd2, and the king can't
        // take back. White nets queen minus rook.
        {"3rk3/8/8/b7/8/8/3q4/3RK3 w - - 0 1", "d1d2", 900 - 500},
        // En passant: the victim isn't on the target square.
        {"4k3/8/8/3pP3/8/8/8/4K3 w - d6 0 1", "e5d6", 100},
    };
    for (const Case &c : cases) {
        SCOPED_TRACE(std::string(c.fen) + " " + c.move);
        BitBoard board;
        ASSERT_TRUE(board.setFromFEN(c.fen));
        Move m = findMove(board, c.move);
        EXPECT_EQ(Search::see(board, m), c.expected);
        EXPECT_EQ(Search::seeReference(board, m), c.expected) << "reference";
    }
}

// Every non-promotion capture in the bench positions. SEE must equal the
// exact legal reference, except where a pin makes a recapture illegal --
// and then it must equal the pseudo-legal reference, which shares SEE's
// model. Anything else is a bug in SEE's arithmetic.
TEST(See, MatchesExactReferenceExceptForPinsAcrossBenchPositions) {
    int captures = 0, exact = 0, pins = 0, pinsFlippingPrune = 0;
    for (const std::string &fen : kBenchPositions) {
        BitBoard board;
        ASSERT_TRUE(board.setFromFEN(fen));
        for (const Move &m : board.generateLegalMoves()) {
            if (!m.isCapture() || m.isPromotion()) continue;
            SCOPED_TRACE(fen + " " + moveToUCI(m));
            captures++;
            int s = Search::see(board, m), ref = Search::seeReference(board, m);
            if (s == ref) {
                exact++;
                continue;
            }
            EXPECT_EQ(pseudoReference(board, m), s) << "SEE " << s << " vs legal reference " << ref
                                                    << ", not explained by a pin";
            pins++;
            if ((s < 0) != (ref < 0)) pinsFlippingPrune++;
        }
    }
    std::printf("  %d captures: SEE exact on %d, differs only through a pin on %d "
                "(%d of those flip the prune decision)\n",
                captures, exact, pins, pinsFlippingPrune);
    EXPECT_GT(captures, 100);
}
