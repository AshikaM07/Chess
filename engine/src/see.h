#pragma once
#include "bitboard.h"

// Static exchange evaluation (Weeks 7-8, step 3). See DESIGN.md ("SEE:
// what it prunes, and why pruned quiescence can't match the unpruned
// oracle") for what it models and what it deliberately doesn't.
namespace Search {

// The material the side to move nets from capture `m` (which must be a
// capture) if both sides then keep recapturing on m.to() with their least
// valuable attacker, each free to stop when continuing would lose more.
// Negative means the capture loses material on that square. Pseudo-legal:
// pins are ignored, and promotions during the exchange aren't modeled.
int see(const BitBoard &board, const Move &m);

// The exact answer SEE approximates, by brute force: after `m`, a full
// minimax over *legal* captures on m.to() only (queen promotions included),
// either side free to stop. Slow; for tests.
int seeReference(BitBoard board, const Move &m);

}  // namespace Search
