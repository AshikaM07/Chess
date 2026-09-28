#include "eval.h"
#include <bit>

namespace Eval {

int evaluate(const BitBoard &board) {
    int white = 0, black = 0;
    white += std::popcount(board.pieceBB(WHITE_PAWN)) * PAWN_VALUE;
    white += std::popcount(board.pieceBB(WHITE_KNIGHT)) * KNIGHT_VALUE;
    white += std::popcount(board.pieceBB(WHITE_BISHOP)) * BISHOP_VALUE;
    white += std::popcount(board.pieceBB(WHITE_ROOK)) * ROOK_VALUE;
    white += std::popcount(board.pieceBB(WHITE_QUEEN)) * QUEEN_VALUE;

    black += std::popcount(board.pieceBB(BLACK_PAWN)) * PAWN_VALUE;
    black += std::popcount(board.pieceBB(BLACK_KNIGHT)) * KNIGHT_VALUE;
    black += std::popcount(board.pieceBB(BLACK_BISHOP)) * BISHOP_VALUE;
    black += std::popcount(board.pieceBB(BLACK_ROOK)) * ROOK_VALUE;
    black += std::popcount(board.pieceBB(BLACK_QUEEN)) * QUEEN_VALUE;

    int score = white - black;
    return (board.sideToMove() == WHITE) ? score : -score;
}

}  // namespace Eval
