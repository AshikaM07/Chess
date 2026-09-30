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

// History heuristic table: history[color][from][to] scores quiet moves by
// how often (and how deep) they caused beta cutoffs. Unlike killers, which
// are tied to one position and live inside a single search, history
// describes patterns that persist from move to move in a game, so it's
// owned by the caller and passed into think(): the UCI loop keeps one per
// game and clears it on "ucinewgame". Owning it outside the search keeps
// that cross-move memory explicit -- a search never carries hidden state,
// only what its caller deliberately hands it.
class History {
public:
    // Kept below the killer ordering tier (see orderingScore), and small
    // enough that depth*depth increments can't overflow an int.
    static constexpr int kMax = 1'000'000;

    void clear();
    // Halves every entry. Called at the start of each search, so evidence
    // from recent moves outweighs evidence from many moves ago.
    void age();
    // A quiet move by `side` caused a beta cutoff with `depth` plies left.
    // Deep cutoffs prune bigger subtrees, hence depth*depth.
    void reward(Color side, const Move &m, int depth);
    int score(Color side, const Move &m) const { return table_[side][m.from()][m.to()]; }

private:
    int table_[2][64][64] = {};
};

// Runs iterative deepening alpha-beta on `board` (taken by value -- the
// caller's board stays untouched and safe to mutate from another thread)
// until `stop` is set or a depth/time limit is reached. Prints one UCI
// "info depth ... score ... nodes ... time ... pv ..." line per completed
// depth and a final "bestmove ..." line. Meant to run on its own thread so
// the UCI command loop stays free to react to "stop" instantly. `history`
// is read and updated in place (and aged once at the start).
void think(BitBoard board, const Limits &limits, std::atomic<bool> &stop, History &history);

// How well move ordering is working. A beta cutoff on the first move
// searched means ordering put the refutation first; a late cutoff means
// it didn't, split by what the refuting move was (a capture/promotion, or
// a quiet move). Well-ordered alpha-beta cuts on the first move in roughly
// 85-90%+ of cutoff nodes.
//
// Reported twice: over all nodes, and over interior nodes only (2+ plies
// left). With a material-only eval, nodes one ply above the leaves cut on
// almost any first move that doesn't hang material, and they dominate the
// count, so the all-nodes rate flatters the ordering. The interior rate is
// the one that shows whether ordering is actually finding the refutation.
struct CutoffCounts {
    uint64_t cutoffs = 0;
    uint64_t firstMove = 0;
    uint64_t lateCapture = 0;
    uint64_t lateQuiet = 0;
    uint64_t byKiller = 0;  // cutoffs where the refuting move was a killer (any position)
    // Late quiet cutoffs where another non-killer quiet move was searched
    // first: ordering among plain quiet moves got it wrong. The only part
    // of lateQuiet the history heuristic can fix -- the rest came after a
    // capture or a killer, which are ordered ahead of history by design.
    uint64_t lateQuietAfterQuiet = 0;

    CutoffCounts &operator+=(const CutoffCounts &o) {
        cutoffs += o.cutoffs;
        firstMove += o.firstMove;
        lateCapture += o.lateCapture;
        lateQuiet += o.lateQuiet;
        byKiller += o.byKiller;
        lateQuietAfterQuiet += o.lateQuietAfterQuiet;
        return *this;
    }
};

struct CutoffStats {
    CutoffCounts all;
    CutoffCounts interior;  // nodes with depth >= 2 remaining

    CutoffStats &operator+=(const CutoffStats &o) {
        all += o.all;
        interior += o.interior;
        return *this;
    }
};

struct SearchResult {
    int score = 0;
    Move bestMove;      // default (a1a1, quiet) if hasMove is false
    bool hasMove = false;
    uint64_t nodes = 0;
    CutoffStats stats;  // filled in by alpha-beta searches only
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
