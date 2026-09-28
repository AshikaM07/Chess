#pragma once
#include <cstdint>
#include "types.h"

// Shared between magic.cpp (the runtime lookup tables) and
// tools/magic_finder.cpp (the offline magic-number search), so the two can
// never quietly disagree about what "the mask" or "the real attack set"
// for a square means -- that would be a correctness bug no perft run
// would explain, since the finder validates each magic against exactly
// this computation.
namespace SlidingAttacks {

inline uint64_t squareBB(Square s) { return 1ULL << s; }

// The "relevant occupancy" mask for a rook/bishop on square s: every square
// its ray could be blocked by, excluding the board edge in that direction
// -- a blocker there can't change the attack set, since the ray ends at
// the edge either way, so it's one fewer bit to index over per square.
inline uint64_t rookMask(Square s) {
    int file = fileOf(s), rank = rankOf(s);
    uint64_t mask = 0;
    for (int f = file + 1; f <= 6; f++) mask |= squareBB(makeSquare(f, rank));
    for (int f = file - 1; f >= 1; f--) mask |= squareBB(makeSquare(f, rank));
    for (int r = rank + 1; r <= 6; r++) mask |= squareBB(makeSquare(file, r));
    for (int r = rank - 1; r >= 1; r--) mask |= squareBB(makeSquare(file, r));
    return mask;
}

inline uint64_t bishopMask(Square s) {
    int file = fileOf(s), rank = rankOf(s);
    uint64_t mask = 0;
    for (int f = file + 1, r = rank + 1; f <= 6 && r <= 6; f++, r++) {
        mask |= squareBB(makeSquare(f, r));
    }
    for (int f = file + 1, r = rank - 1; f <= 6 && r >= 1; f++, r--) {
        mask |= squareBB(makeSquare(f, r));
    }
    for (int f = file - 1, r = rank + 1; f >= 1 && r <= 6; f--, r++) {
        mask |= squareBB(makeSquare(f, r));
    }
    for (int f = file - 1, r = rank - 1; f >= 1 && r >= 1; f--, r--) {
        mask |= squareBB(makeSquare(f, r));
    }
    return mask;
}

// The real (ray-walked) attack set for one specific occupancy. Used to
// build each magic's lookup table once at startup, and by the offline
// finder to check a candidate magic against -- never called per move.
inline uint64_t slidingAttacksSlow(Square s, uint64_t occ, const int dirs[4][2]) {
    int file = fileOf(s), rank = rankOf(s);
    uint64_t attacks = 0;
    for (int i = 0; i < 4; i++) {
        int f = file + dirs[i][0], r = rank + dirs[i][1];
        while (onBoard(f, r)) {
            Square sq = makeSquare(f, r);
            attacks |= squareBB(sq);
            if (occ & squareBB(sq)) break;
            f += dirs[i][0];
            r += dirs[i][1];
        }
    }
    return attacks;
}

inline uint64_t rookAttacksSlow(Square s, uint64_t occ) {
    static const int dirs[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
    return slidingAttacksSlow(s, occ, dirs);
}

inline uint64_t bishopAttacksSlow(Square s, uint64_t occ) {
    static const int dirs[4][2] = {{1, 1}, {1, -1}, {-1, 1}, {-1, -1}};
    return slidingAttacksSlow(s, occ, dirs);
}

}  // namespace SlidingAttacks
