#include "tt.h"
#include <algorithm>
#include "search.h"

namespace Search {

void TranspositionTable::resize(int sizeMb) {
    size_t bytes = static_cast<size_t>(std::max(sizeMb, 1)) * 1024 * 1024;
    size_t entries = 1;
    while (entries * 2 * sizeof(TTEntry) <= bytes) entries *= 2;
    // assign() reuses the existing storage when `entries` fits its
    // capacity, and a vector never shrinks its capacity. The WASM build
    // (fixed 128 MiB heap) starts at its maximum, 32 MiB, so "setoption
    // Hash" never reallocates the table there: no fragmentation like the
    // bench table's (LOG.md, 2026-12-06). Keep it that way: don't use
    // shrink_to_fit or swap in a fresh vector here.
    table_.assign(entries, TTEntry{});
    mask_ = entries - 1;
    stats = TTStats{};
}

void TranspositionTable::clear() {
    std::fill(table_.begin(), table_.end(), TTEntry{});
    stats = TTStats{};
}

bool TranspositionTable::probe(uint64_t key, int ply, TTEntry &out) {
    stats.probes++;
    const TTEntry &e = table_[key & mask_];
    if (e.bound == Bound::NONE) return false;
    if (e.key != key) {
        stats.collisions++;
        return false;
    }
    stats.hits++;
    out = e;
    out.score = static_cast<int16_t>(scoreFromTT(e.score, ply));
    return true;
}

// Always replace (DESIGN.md), except that a store with no move (a fail-low
// node) keeps the move already stored for the same position.
void TranspositionTable::store(uint64_t key, int depth, int score, Bound bound, const Move &move,
                               int ply) {
    stats.stores++;
    TTEntry &e = table_[key & mask_];
    if (e.bound != Bound::NONE && e.key != key) stats.evictions++;

    Move keep = (move == Move{} && e.key == key) ? e.move : move;
    e.key = key;
    e.move = keep;
    e.score = static_cast<int16_t>(scoreToTT(score, ply));
    e.depth = static_cast<int8_t>(depth);
    e.bound = bound;
}

int TranspositionTable::hashfull() const {
    size_t n = std::min<size_t>(1000, table_.size());
    int used = 0;
    for (size_t i = 0; i < n; i++) used += table_[i].bound != Bound::NONE;
    return static_cast<int>(used * 1000 / n);
}

// A search scores "mated at ply p" as -(MATE_SCORE - p), p counted from
// the root. Seen from a node at `ply`, that mate is p - ply plies away:
// adding `ply` on store gives MATE_SCORE - (p - ply), independent of where
// the node sits; subtracting the prober's ply on load puts it back on the
// prober's root-relative scale.
int scoreToTT(int score, int ply) {
    if (score > MATE_SCORE - MATE_PLY_THRESHOLD) return score + ply;
    if (score < -(MATE_SCORE - MATE_PLY_THRESHOLD)) return score - ply;
    return score;
}

int scoreFromTT(int score, int ply) {
    if (score > MATE_SCORE - MATE_PLY_THRESHOLD) return score - ply;
    if (score < -(MATE_SCORE - MATE_PLY_THRESHOLD)) return score + ply;
    return score;
}

}  // namespace Search
