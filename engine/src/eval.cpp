#include "eval.h"
#include <algorithm>
#include <bit>
#include "pst_tables.h"

namespace Eval {
namespace {

constexpr int kMaterial[6] = {PAWN_VALUE, KNIGHT_VALUE, BISHOP_VALUE, ROOK_VALUE, QUEEN_VALUE, 0};
// PeSTO's phase weights: how much of the "middlegame" each piece is.
constexpr int kPhaseWeight[6] = {0, 1, 1, 2, 4, 0};

}  // namespace

int gamePhase(const BitBoard &board) {
    int phase = 0;
    for (int pt = KNIGHT; pt <= QUEEN; pt++) {
        phase += kPhaseWeight[pt] * (std::popcount(board.pieceBB(makePiece(WHITE, PieceType(pt)))) +
                                     std::popcount(board.pieceBB(makePiece(BLACK, PieceType(pt)))));
    }
    return std::min(phase, kMaxPhase);  // promotions can push it past the starting total
}

int evaluate(const BitBoard &board) {
    int mg = 0, eg = 0;  // from White's point of view
    for (int pt = PAWN; pt <= KING; pt++) {
        // PeSTO's tables run from a8 (see pst_tables.h): a white piece on s
        // reads [s ^ 56], a black piece on s reads [s].
        for (uint64_t bb = board.pieceBB(makePiece(WHITE, PieceType(pt))); bb; bb &= bb - 1) {
            int s = std::countr_zero(bb);
            mg += kMaterial[pt] + PST::kMG[pt][s ^ 56];
            eg += kMaterial[pt] + PST::kEG[pt][s ^ 56];
        }
        for (uint64_t bb = board.pieceBB(makePiece(BLACK, PieceType(pt))); bb; bb &= bb - 1) {
            int s = std::countr_zero(bb);
            mg -= kMaterial[pt] + PST::kMG[pt][s];
            eg -= kMaterial[pt] + PST::kEG[pt][s];
        }
    }
    // Tapered: all pieces on (phase 24) is pure middlegame, bare kings and
    // pawns (0) pure endgame, linear in between. Computed from White's side
    // and negated for Black, and C++ division truncates toward zero, so
    // the colour-mirror symmetry stays exact.
    int phase = gamePhase(board);
    int score = (mg * phase + eg * (kMaxPhase - phase)) / kMaxPhase;
    return (board.sideToMove() == WHITE) ? score : -score;
}

}  // namespace Eval
