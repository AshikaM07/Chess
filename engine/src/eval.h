#pragma once
#include "bitboard.h"

// Material (Phase 2, Weeks 1-2) plus piece-square tables (Weeks 9-10, step
// 1: PeSTO's middlegame tables at every stage of the game; see DESIGN.md's
// Evaluation entry and pst_tables.h for the source). Returns the score from
// the side-to-move's perspective (positive = better for whoever's about to
// move), which is what negamax expects.
namespace Eval {

constexpr int PAWN_VALUE = 100;
constexpr int KNIGHT_VALUE = 320;
constexpr int BISHOP_VALUE = 330;
constexpr int ROOK_VALUE = 500;
constexpr int QUEEN_VALUE = 900;

int evaluate(const BitBoard &board);

}  // namespace Eval
