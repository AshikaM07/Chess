#pragma once
#include <cstdint>
#include "types.h"

// Magic bitboard lookups for rook/bishop attacks -- replaces the ray-walk
// BitBoard::genSlidingMoves used before Week 7. See DESIGN.md for why the
// multiply-and-shift trick works; magic_numbers.h holds the actual magic
// numbers (generated offline by tools/magic_finder.cpp).
namespace Magic {

// Returns every square a rook/bishop on `s` attacks given the current full
// board occupancy (`occupied`, both colors combined) -- O(1): one AND, one
// multiply, one shift, one array read. No loop over squares at all.
uint64_t rookAttacks(Square s, uint64_t occupied);
uint64_t bishopAttacks(Square s, uint64_t occupied);

}  // namespace Magic
