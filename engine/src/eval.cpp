#include "eval.h"
#include <algorithm>
#include <bit>
#include "pst_tables.h"

namespace Eval {
namespace {

constexpr int kMaterial[6] = {PAWN_VALUE, KNIGHT_VALUE, BISHOP_VALUE, ROOK_VALUE, QUEEN_VALUE, 0};
// PeSTO's phase weights: how much of the "middlegame" each piece is.
constexpr int kPhaseWeight[6] = {0, 1, 1, 2, 4, 0};

constexpr uint64_t kFileA = 0x0101010101010101ULL;

// Pawn-structure terms (Weeks 9-10). Conventional starting values, not
// tuned -- Week 15's Texel tuning retunes them. See DESIGN.md. (A
// doubled-pawn penalty was tried first and rejected: docs/LOG.md.)
// Isolated: per pawn with no friendly pawn on either adjacent file.
constexpr int kIsolatedMg = -10, kIsolatedEg = -20;

// One side's pawn-structure score (positive = good for that side).
PawnScore sideStructure(uint64_t own) {
    PawnScore s;
    for (int file = 0; file < 8; file++) {
        uint64_t onFile = own & (kFileA << file);
        if (!onFile) continue;
        uint64_t neighbours = 0;
        if (file > 0) neighbours |= kFileA << (file - 1);
        if (file < 7) neighbours |= kFileA << (file + 1);
        if (!(own & neighbours)) {
            int isolated = std::popcount(onFile);
            s.mg += isolated * kIsolatedMg;
            s.eg += isolated * kIsolatedEg;
        }
    }
    return s;
}

PawnTable g_pawnTable;  // the engine's own; the search is single-threaded

}  // namespace

PawnScore pawnStructure(uint64_t whitePawns, uint64_t blackPawns) {
    PawnScore w = sideStructure(whitePawns), b = sideStructure(blackPawns);
    return {w.mg - b.mg, w.eg - b.eg};
}

PawnTable::PawnTable(int log2Entries)
    : table_(size_t{1} << log2Entries), mask_((uint64_t{1} << log2Entries) - 1) {}

PawnScore PawnTable::probe(uint64_t whitePawns, uint64_t blackPawns) {
    probes++;
    uint64_t index = (whitePawns * 0x9E3779B97F4A7C15ULL) ^
                     std::rotl(blackPawns * 0xC2B2AE3D27D4EB4FULL, 32);
    Entry &e = table_[(index >> 32) & mask_];
    if (e.white == whitePawns && e.black == blackPawns) {
        hits++;
        return {e.mg, e.eg};
    }
    if (e.white || e.black) overwrites++;
    PawnScore s = pawnStructure(whitePawns, blackPawns);
    e = {whitePawns, blackPawns, s.mg, s.eg};
    return s;
}

int gamePhase(const BitBoard &board) {
    int phase = 0;
    for (int pt = KNIGHT; pt <= QUEEN; pt++) {
        phase += kPhaseWeight[pt] * (std::popcount(board.pieceBB(makePiece(WHITE, PieceType(pt)))) +
                                     std::popcount(board.pieceBB(makePiece(BLACK, PieceType(pt)))));
    }
    return std::min(phase, kMaxPhase);  // promotions can push it past the starting total
}

int evaluate(const BitBoard &board) { return evaluate(board, &g_pawnTable); }

int evaluate(const BitBoard &board, PawnTable *pawnTable) {
    int mg = 0, eg = 0;  // from White's point of view
    for (int pt = PAWN; pt <= KING; pt++) {
        // PeSTO's tables run from a8 (see pst_tables.h): a white piece on s
        // reads [s ^ 56], a black piece on s reads [s].
        for (uint64_t bb = board.pieceBB(makePiece(WHITE, PieceType(pt))); bb; bb &= bb - 1) {
            int s = std::countr_zero(bb);
            mg += kMaterial[pt] + PST::kMG[pt][s ^ 56];
            eg += kMaterial[pt] + PST::kEG[pt][s ^ 56];
        }
        for (uint64_t bb = board.pieceBB(makePiece(BLACK, PieceType(pt))); bb; bb &= bb - 1) {
            int s = std::countr_zero(bb);
            mg -= kMaterial[pt] + PST::kMG[pt][s];
            eg -= kMaterial[pt] + PST::kEG[pt][s];
        }
    }

    uint64_t wp = board.pieceBB(WHITE_PAWN), bp = board.pieceBB(BLACK_PAWN);
    PawnScore pawns = pawnTable ? pawnTable->probe(wp, bp) : pawnStructure(wp, bp);
    mg += pawns.mg;
    eg += pawns.eg;

    // Tapered: all pieces on (phase 24) is pure middlegame, bare kings and
    // pawns (0) pure endgame, linear in between. Computed from White's side
    // and negated for Black, and C++ division truncates toward zero, so
    // the colour-mirror symmetry stays exact.
    int phase = gamePhase(board);
    int score = (mg * phase + eg * (kMaxPhase - phase)) / kMaxPhase;
    return (board.sideToMove() == WHITE) ? score : -score;
}

}  // namespace Eval
