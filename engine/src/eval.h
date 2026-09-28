#pragma once
#include "bitboard.h"

// Material-only evaluation (Phase 2, Weeks 1-2): no piece-square tables,
// no king safety, nothing positional yet -- just piece counts times fixed
// values. Returns the score from the side-to-move's perspective (positive
// = better for whoever's about to move), which is what negamax expects.
namespace Eval {

constexpr int PAWN_VALUE = 100;
constexpr int KNIGHT_VALUE = 320;
constexpr int BISHOP_VALUE = 330;
constexpr int ROOK_VALUE = 500;
constexpr int QUEEN_VALUE = 900;

int evaluate(const BitBoard &board);

}  // namespace Eval
