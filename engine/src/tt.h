#pragma once
#include <cstdint>
#include <vector>
#include "types.h"

// Transposition table (Phase 2, Weeks 7-8): remembers what an earlier
// search found about a position, keyed by its Zobrist hash, so reaching
// the same position again -- by a different move order, in a later
// iteration, or in the next move's search -- can reuse it. Layout,
// replacement policy and mate-score handling are explained in DESIGN.md
// ("Transposition table: entry layout and replacement policy").

// Default and maximum table size (MiB) for the UCI Hash option. Native: 64
// and 1024. The WebAssembly build sets 32 and 32 (engine/CMakeLists.txt):
// a phone shouldn't allocate 64 MiB just to start, and its fixed-size heap
// (DESIGN.md, Phase 3) must never be outgrown by a table.
#ifndef PLY_DEFAULT_HASH_MB
#define PLY_DEFAULT_HASH_MB 64
#endif
#ifndef PLY_MAX_HASH_MB
#define PLY_MAX_HASH_MB 1024
#endif

namespace Search {

enum class Bound : uint8_t {
    NONE = 0,   // empty slot
    EXACT,      // score is the node's true value at that depth
    LOWER,      // failed high: true value >= score
    UPPER,      // failed low: true value <= score
};

struct TTEntry {
    uint64_t key = 0;
    Move move;           // default (a1a1) = no move stored
    int16_t score = 0;   // mate scores relative to this node, not the root
    int8_t depth = 0;
    Bound bound = Bound::NONE;
};
static_assert(sizeof(TTEntry) == 16, "TT entry should pack into 16 bytes");

// Counters for `bench` and the "info string" line after each search.
struct TTStats {
    uint64_t probes = 0;
    uint64_t hits = 0;          // slot held this position
    uint64_t collisions = 0;    // slot held a different position (treated as a miss)
    uint64_t cutoffs = 0;       // hits that ended the node without searching it
    uint64_t stores = 0;
    uint64_t evictions = 0;     // stores that overwrote a different position
    uint64_t hashMoveIllegal = 0;  // stored move not legal here: must stay 0 (see search.cpp)

    TTStats &operator+=(const TTStats &o) {
        probes += o.probes;
        hits += o.hits;
        collisions += o.collisions;
        cutoffs += o.cutoffs;
        stores += o.stores;
        evictions += o.evictions;
        hashMoveIllegal += o.hashMoveIllegal;
        return *this;
    }
};

class TranspositionTable {
public:
    static constexpr int kDefaultMb = PLY_DEFAULT_HASH_MB;
    static constexpr int kMaxMb = PLY_MAX_HASH_MB;

    explicit TranspositionTable(int sizeMb = kDefaultMb) { resize(sizeMb); }

    // Rounds down to a power-of-two number of entries and clears.
    void resize(int sizeMb);
    void clear();
    size_t entryCount() const { return table_.size(); }

    // Fills `out` with the entry for `key`, its score converted back to be
    // relative to the root of a search probing at `ply`. False if the slot
    // holds nothing or a different position.
    bool probe(uint64_t key, int ply, TTEntry &out);
    void store(uint64_t key, int depth, int score, Bound bound, const Move &move, int ply);

    // Occupied slots per thousand, from the first 1000 (UCI "hashfull").
    int hashfull() const;

    TTStats stats;

private:
    std::vector<TTEntry> table_;
    uint64_t mask_ = 0;
};

// Mate scores count plies from the root; the table stores them counting
// from the node instead, so they stay right wherever the position recurs.
int scoreToTT(int score, int ply);
int scoreFromTT(int score, int ply);

}  // namespace Search
