#include "eval.h"
#include <bit>
#include "pst_tables.h"

namespace Eval {
namespace {

constexpr int kMaterial[6] = {PAWN_VALUE, KNIGHT_VALUE, BISHOP_VALUE, ROOK_VALUE, QUEEN_VALUE, 0};

}  // namespace

int evaluate(const BitBoard &board) {
    int score = 0;  // from White's point of view
    for (int pt = PAWN; pt <= KING; pt++) {
        // PeSTO's tables run from a8 (see pst_tables.h): a white piece on s
        // reads [s ^ 56], a black piece on s reads [s].
        for (uint64_t bb = board.pieceBB(makePiece(WHITE, PieceType(pt))); bb; bb &= bb - 1) {
            int s = std::countr_zero(bb);
            score += kMaterial[pt] + PST::kMG[pt][s ^ 56];
        }
        for (uint64_t bb = board.pieceBB(makePiece(BLACK, PieceType(pt))); bb; bb &= bb - 1) {
            int s = std::countr_zero(bb);
            score -= kMaterial[pt] + PST::kMG[pt][s];
        }
    }
    return (board.sideToMove() == WHITE) ? score : -score;
}

}  // namespace Eval
