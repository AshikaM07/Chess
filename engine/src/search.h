#pragma once
#include <atomic>
#include <cstdint>
#include "bitboard.h"

// Phase 2. Weeks 1-2: plain negamax, material-only eval, iterative
// deepening for time management. Week 3: alpha-beta pruning alongside it
// (not replacing negamaxReference -- see DESIGN.md's "negamaxReference
// stays" entry).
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

// Runs iterative deepening alpha-beta on `board` (taken by value -- the
// caller's board stays untouched and safe to mutate from another thread)
// until `stop` is set or a depth/time limit is reached. Prints one UCI
// "info depth ... score ... nodes ... time ... pv ..." line per completed
// depth and a final "bestmove ..." line. Meant to run on its own thread so
// the UCI command loop stays free to react to "stop" instantly.
void think(BitBoard board, const Limits &limits, std::atomic<bool> &stop);

struct SearchResult {
    int score = 0;
    Move bestMove;      // default (a1a1, quiet) if hasMove is false
    bool hasMove = false;
    uint64_t nodes = 0;
};

// Full-width negamax, no pruning, no move ordering -- the trusted
// reference implementation alphaBeta() is checked against at every depth.
// Deliberately left exactly as Weeks 1-2 wrote it (see DESIGN.md).
SearchResult negamaxReference(BitBoard board, int depth);

// Negamax with alpha-beta pruning at a fixed (-INFINITY_SCORE,
// INFINITY_SCORE) window from the root. Returns the exact same score and
// best move as negamaxReference() for the same position/depth -- pruning
// changes how much of the tree gets visited, never the answer -- verified
// in search_differential_test.cpp. `rootOrdering`, if given, is tried
// first among the root's legal moves (the previous iteration's best move,
// during iterative deepening): the cheapest move-ordering gain, and the
// only ordering this phase does.
SearchResult alphaBeta(BitBoard board, int depth, const Move *rootOrdering = nullptr);

// Iterative deepening from depth 1 to `depth` with no clock -- the same
// search think() plays with (including move ordering carried from one
// iteration to the next), minus time management. What `bench` measures,
// so an ordering change that only pays off across iterations still shows
// up in the bench node count.
SearchResult iterativeDeepening(BitBoard board, int depth);

}  // namespace Search
