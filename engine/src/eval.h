#pragma once
#include <cstdint>
#include <vector>
#include "bitboard.h"

// Material (Phase 2, Weeks 1-2) plus PeSTO's piece-square tables (Weeks
// 9-10; see DESIGN.md's Evaluation entry and pst_tables.h for the source),
// tapered: middlegame and endgame scores blended by game phase (step 2),
// plus pawn structure, cached in a pawn hash table (see DESIGN.md's pawn
// structure entry). Returns the score from the side-to-move's perspective
// (positive = better for whoever's about to move), which is what negamax
// expects.
namespace Eval {

constexpr int PAWN_VALUE = 100;
constexpr int KNIGHT_VALUE = 320;
constexpr int BISHOP_VALUE = 330;
constexpr int ROOK_VALUE = 500;
constexpr int QUEEN_VALUE = 900;

// Game phase from the pieces left: knight/bishop 1, rook 2, queen 4 each,
// so the starting position is kMaxPhase (24) and bare kings and pawns 0.
// Capped at kMaxPhase (extra queens from promotion).
constexpr int kMaxPhase = 24;
int gamePhase(const BitBoard &board);

// Pawn-structure terms, middlegame and endgame, from White's point of view.
struct PawnScore {
    int mg = 0, eg = 0;
};

// Building blocks of the pawn terms, exposed so tests can check each
// definition on its own. Isolated: no friendly pawn on an adjacent file.
// Passed: no enemy pawn ahead on its own or an adjacent file. frontSpan is
// that "ahead" region for a pawn of `side` on `sq`.
uint64_t frontSpan(Color side, Square sq);
uint64_t isolatedPawns(uint64_t own);
uint64_t passedPawns(Color side, uint64_t own, uint64_t enemy);

// Mobility (DESIGN.md): squares attacked by `side`'s pawns; the squares a
// piece of type `pt` on `s` attacks; and `side`'s mobility score (from its
// own point of view), summed over its N/B/R/Q.
uint64_t pawnAttacks(Color side, uint64_t pawns);
uint64_t pieceAttacks(PieceType pt, Square s, uint64_t occupied);
PawnScore mobility(const BitBoard &board, Color side);

// Bishop pair (DESIGN.md): {mg, eg} bonus for `side` when it has a bishop
// on a light square and one on a dark square; zero otherwise.
PawnScore bishopPair(const BitBoard &board, Color side);

// Rooks on open files (DESIGN.md): `side`'s {mg, eg} bonus, per rook on an
// open (20/10) or half-open (10/5) file.
PawnScore rookFiles(const BitBoard &board, Color side);

// The pawn-structure score computed from scratch. A pure function of the
// two pawn bitboards -- the property that makes caching it safe.
PawnScore pawnStructure(uint64_t whitePawns, uint64_t blackPawns);

// Pawn hash table. Each entry keeps both pawn bitboards, and a probe only
// hits on an exact match of both, so it can never return another
// structure's score. A zeroed entry is the correct entry for "no pawns"
// (score 0), so empty slots need no flag. Always-replace; never cleared,
// since entries can't go stale.
class PawnTable {
public:
    explicit PawnTable(int log2Entries = 14);
    PawnScore probe(uint64_t whitePawns, uint64_t blackPawns);

    uint64_t probes = 0, hits = 0, overwrites = 0;

private:
    struct Entry {
        uint64_t white = 0, black = 0;
        int32_t mg = 0, eg = 0;
    };
    std::vector<Entry> table_;
    uint64_t mask_;
};

// The engine's evaluation, through the eval module's own pawn table.
int evaluate(const BitBoard &board);
// Same, with an explicit pawn table -- or nullptr to compute pawn structure
// from scratch, bypassing any cache. For the cached == uncached test.
int evaluate(const BitBoard &board, PawnTable *pawnTable);

}  // namespace Eval
