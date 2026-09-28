#pragma once
#include <cstdint>
#include "board.h"

// Counts leaf nodes at exactly `depth` plies from the current position.
uint64_t perft(Board &board, int depth);

// Like perft, but prints the node count contributed by each legal root move
// (useful for diffing against a known-good engine to localize a movegen bug).
uint64_t perftDivide(Board &board, int depth);
