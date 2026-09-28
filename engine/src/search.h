#pragma once
#include <atomic>
#include "bitboard.h"

// Phase 2, Weeks 1-2: plain negamax (no pruning yet -- that's a later
// week), material-only eval, iterative deepening for time management.
// Alpha-beta and anything positional come once this is measured and
// working, per the roadmap's own sequencing.
namespace Search {

// Large enough that no real evaluation ever collides with it, small
// enough that MATE_SCORE - ply stays comfortably positive at any ply a
// search will reach.
constexpr int MATE_SCORE = 32000;
constexpr int INFINITY_SCORE = 32001;

struct Limits {
    int depth = 0;        // go depth N; 0 = not set
    int movetimeMs = 0;    // go movetime N; 0 = not set
    int wtimeMs = 0, btimeMs = 0, wincMs = 0, bincMs = 0;
    bool infinite = false;
};

// Runs iterative deepening negamax on `board` (taken by value -- the
// caller's board stays untouched and safe to mutate from another thread)
// until `stop` is set or a depth/time limit is reached. Prints one UCI
// "info depth ... score cp ... nodes ... time ... pv ..." line per
// completed depth and a final "bestmove ..." line. Meant to run on its own
// thread so the UCI command loop stays free to react to "stop" instantly.
void think(BitBoard board, const Limits &limits, std::atomic<bool> &stop);

// A single fixed-depth negamax search with no iterative deepening and no
// time limit -- what `bench` uses to count nodes on a fixed position/depth
// set. Runs the exact same negamax as think(), so bench is measuring the
// real search, not a separate benchmark-only implementation.
uint64_t benchSearchNodes(BitBoard board, int depth);

}  // namespace Search
