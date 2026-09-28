#pragma once
#include <cstdint>
#include "types.h"

// Zobrist hashing: a random 64-bit key is assigned to every (piece, square)
// pair, plus one for "black to move", one per castling-right bit, and one
// per en-passant file. A position's hash is the XOR of the keys for
// everything currently true about it. XOR is its own inverse, so toggling a
// fact (a piece leaving a square, a right being lost, side to move flipping)
// just means XOR-ing that same key in again -- which is what makes the hash
// cheap to update incrementally on makeMove/unmakeMove instead of rehashing
// the whole board every time.
namespace Zobrist {

// Keys are generated once from a fixed seed (splitmix64) so hashes are
// reproducible across runs, which matters for debugging.
void init();

// Index into pieceKeys: white P,N,B,R,Q,K = 0..5, black p,n,b,r,q,k = 6..11.
int pieceIndex(char piece);

extern uint64_t pieceKeys[12][64];
extern uint64_t sideToMoveKey;
extern uint64_t castleKeys[4];  // WK_CASTLE, WQ_CASTLE, BK_CASTLE, BQ_CASTLE bit order
extern uint64_t epFileKeys[8];

} // namespace Zobrist
