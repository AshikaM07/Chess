// Week 8's most important test, requested three times before it existed:
// perft's aggregate node counts can't tell two movegen bugs apart from
// zero bugs if they happen to cancel out (e.g. one path generates an
// illegal move, another path is missing a legal one, same total count).
// This instead compares the *actual move lists*, sorted, from both
// algorithms, at every node down to a few plies -- not just the leaves.
#include <gtest/gtest.h>
#include <algorithm>
#include <tuple>
#include "../src/bitboard.h"

namespace {
using MoveKey = std::tuple<Square, Square, MoveFlag>;

std::vector<MoveKey> sortedKeys(const std::vector<Move> &moves) {
    std::vector<MoveKey> keys;
    keys.reserve(moves.size());
    for (const Move &m : moves) keys.emplace_back(m.from(), m.to(), m.flag());
    std::sort(keys.begin(), keys.end());
    return keys;
}

// Recurses using the reference (make/unmake) move list to drive the tree,
// so a bug in the fast generator can never cause the two to silently walk
// different trees -- only ever get caught failing to agree on one.
void diffAtEveryNode(BitBoard &board, int depth, const std::string &rootFen) {
    std::vector<Move> fast = board.generateLegalMoves();
    std::vector<Move> reference = board.generateLegalMovesReference();

    ASSERT_EQ(sortedKeys(fast), sortedKeys(reference))
        << "pin/check-mask and make/unmake move lists disagree at " << board.toFEN()
        << " (from root " << rootFen << ")";

    if (depth == 0) return;
    for (const Move &m : reference) {
        board.makeMove(m);
        diffAtEveryNode(board, depth - 1, rootFen);
        board.unmakeMove();
        if (::testing::Test::HasFatalFailure()) return;  // stop at the first mismatch
    }
}

const char *kFens[] = {
    "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1",
    "r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1",
    "8/2p5/3p4/KP5r/1R3p1k/8/4P1P1/8 w - - 0 1",
    "r3k2r/Pppp1ppp/1b3nbN/nP6/BBP1P3/q4N2/Pp1P2PP/R2Q1RK1 w kq - 0 1",
    "rnbq1k1r/pp1Pbppp/2p5/8/2B5/8/PPP1NnPP/RNBQK2R w KQ - 1 8",
    "r4rk1/1pp1qppp/p1np1n2/2b1p1B1/2B1P1b1/P1NP1N2/1PP1QPPP/R4RK1 w - - 0 10",
};
}  // namespace

TEST(BitBoardDifferential, PinMaskMatchesMakeUnmakeToDepth4) {
    for (const char *fen : kFens) {
        SCOPED_TRACE(fen);
        BitBoard board;
        ASSERT_TRUE(board.setFromFEN(fen));
        diffAtEveryNode(board, 4, fen);
    }
}
