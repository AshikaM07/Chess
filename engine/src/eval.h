#pragma once
#include "bitboard.h"

// Material (Phase 2, Weeks 1-2) plus PeSTO's piece-square tables (Weeks
// 9-10; see DESIGN.md's Evaluation entry and pst_tables.h for the source),
// tapered: middlegame and endgame scores blended by game phase (step 2).
// Returns the score from the side-to-move's perspective (positive = better
// for whoever's about to move), which is what negamax expects.
namespace Eval {

constexpr int PAWN_VALUE = 100;
constexpr int KNIGHT_VALUE = 320;
constexpr int BISHOP_VALUE = 330;
constexpr int ROOK_VALUE = 500;
constexpr int QUEEN_VALUE = 900;

// Game phase from the pieces left: knight/bishop 1, rook 2, queen 4 each,
// so the starting position is kMaxPhase (24) and bare kings and pawns 0.
// Capped at kMaxPhase (extra queens from promotion).
constexpr int kMaxPhase = 24;
int gamePhase(const BitBoard &board);

int evaluate(const BitBoard &board);

}  // namespace Eval
