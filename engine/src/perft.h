#pragma once
#include <cstdint>
#include "board.h"

// Counts leaf nodes at exactly `depth` plies from the current position.
uint64_t perft(Board &board, int depth);

// Like perft, but prints the node count contributed by each legal root move
// (useful for diffing against a known-good engine to localize a movegen bug).
uint64_t perftDivide(Board &board, int depth);

// Walks the same tree as perft, but at every node checks that the
// incrementally maintained Zobrist hash matches one recomputed from scratch.
// Returns false (and prints the offending position's FEN) on the first
// mismatch, which pinpoints exactly which move's make/unmake hash update is
// wrong -- a bug perft's node counts alone can't reveal.
bool perftVerifyZobrist(Board &board, int depth);
