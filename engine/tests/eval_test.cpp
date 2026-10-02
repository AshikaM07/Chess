// Weeks 9-10: the evaluation has no reference to match exactly -- changing
// the score is the point -- so it's tested two other ways (DESIGN.md,
// "Evaluation"): an exact colour-mirror symmetry, and textbook judgments
// that assert a sign and a sensible range, not exact values.
#include <gtest/gtest.h>
#include <cctype>
#include <sstream>
#include <string>
#include "../src/bench_positions.h"
#include "../src/bitboard.h"
#include "../src/eval.h"

namespace {

// The same position with colours swapped: board mirrored top to bottom,
// every piece's colour flipped, the other side to move, castling rights
// and the en-passant square mirrored to match.
std::string mirrorFen(const std::string &fen) {
    std::istringstream in(fen);
    std::string placement, side, castling, ep, halfmove = "0", fullmove = "1";
    in >> placement >> side >> castling >> ep >> halfmove >> fullmove;

    std::vector<std::string> ranks;
    std::stringstream ps(placement);
    for (std::string r; std::getline(ps, r, '/');) ranks.push_back(r);
    std::string mirrored;
    for (auto it = ranks.rbegin(); it != ranks.rend(); ++it) {
        if (!mirrored.empty()) mirrored += '/';
        for (char c : *it)
            mirrored += std::isalpha(static_cast<unsigned char>(c))
                            ? static_cast<char>(std::isupper(static_cast<unsigned char>(c))
                                                    ? std::tolower(c)
                                                    : std::toupper(c))
                            : c;
    }
    std::string newCastling;
    for (char c : std::string("KQkq")) {  // keep FEN's canonical order
        char from = static_cast<char>(std::isupper(static_cast<unsigned char>(c)) ? std::tolower(c)
                                                                                    : std::toupper(c));
        if (castling.find(from) != std::string::npos) newCastling += c;
    }
    if (newCastling.empty()) newCastling = "-";
    std::string newEp = ep;
    if (ep != "-") newEp = std::string(1, ep[0]) + static_cast<char>('1' + ('8' - ep[1]));
    return mirrored + ' ' + (side == "w" ? "b" : "w") + ' ' + newCastling + ' ' + newEp + ' ' +
           halfmove + ' ' + fullmove;
}

int evalOf(const std::string &fen) {
    BitBoard board;
    EXPECT_TRUE(board.setFromFEN(fen)) << fen;
    return Eval::evaluate(board);
}

}  // namespace

TEST(Eval, MirrorFenHelperRoundTrips) {
    const std::string fen = "r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1";
    EXPECT_EQ(mirrorFen(mirrorFen(fen)), fen);
    EXPECT_EQ(mirrorFen("4k3/8/8/3pP3/8/8/8/4K3 w - d6 0 1"), "4k3/8/8/8/3Pp3/8/8/4K3 b - d3 0 1");
}

// Exact: the side to move's eval of a position equals the side to move's
// eval of its colour-mirror. Catches a table read from the wrong side and
// any term that treats the colours differently.
TEST(Eval, ColourMirrorSymmetryAcrossBenchPositions) {
    for (const std::string &fen : kBenchPositions) {
        SCOPED_TRACE(fen);
        EXPECT_EQ(evalOf(fen), evalOf(mirrorFen(fen)));
    }
}

// Piece-square judgments (middlegame tables). Each compares two positions
// that differ only in where one piece stands, from White's point of view,
// so material cancels out.
TEST(Eval, PieceSquareJudgments) {
    // A knight in the centre beats a knight in the corner.
    EXPECT_GT(evalOf("4k3/8/8/8/3N4/8/8/4K3 w - - 0 1") - evalOf("4k3/8/8/8/8/8/8/N3K3 w - - 0 1"),
              50);
    // A pawn on the 7th is worth more than one on its starting square.
    EXPECT_GT(evalOf("4k3/4P3/8/8/8/8/8/4K3 w - - 0 1") - evalOf("4k3/8/8/8/8/8/4P3/4K3 w - - 0 1"),
              30);
    // A centre pawn advanced two squares beats one left at home.
    EXPECT_GT(evalOf("4k3/8/8/8/3P4/8/8/4K3 w - - 0 1") - evalOf("4k3/8/8/8/8/8/3P4/4K3 w - - 0 1"),
              0);
    // In the middlegame, a castled king (g1) beats a king walking in the
    // centre (e4). (The endgame reversal comes with tapered eval.)
    EXPECT_GT(evalOf("4k3/8/8/8/8/8/8/6K1 w - - 0 1") - evalOf("4k3/8/8/8/4K3/8/8/8 w - - 0 1"), 30);
    // Material still dominates: a knight up, however badly placed, is
    // clearly better, and no square is worth anything like a piece.
    EXPECT_GT(evalOf("4k3/8/8/8/8/8/8/N3K3 w - - 0 1"), 150);
}
