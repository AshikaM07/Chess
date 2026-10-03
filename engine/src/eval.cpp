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
// Passed: no enemy pawn ahead on its own or an adjacent file. Bonus by rank
// counted from its own side (index 1 = 2nd rank ... 6 = 7th), steep, and
// mostly endgame. Rank only: no king distance, blockers or support -- a
// deliberate scope limit (DESIGN.md).
constexpr int kPassedMg[8] = {0, 5, 10, 15, 25, 40, 60, 0};
constexpr int kPassedEg[8] = {0, 10, 20, 35, 60, 100, 150, 0};

}  // namespace

// Squares strictly ahead of `sq` (from `side`'s point of view) on its own
// file and both adjacent files.
uint64_t frontSpan(Color side, Square sq) {
    int file = fileOf(sq), rank = rankOf(sq);
    uint64_t files = kFileA << file;
    if (file > 0) files |= kFileA << (file - 1);
    if (file < 7) files |= kFileA << (file + 1);
    uint64_t ahead = 0;
    if (side == WHITE) {
        for (int r = rank + 1; r < 8; r++) ahead |= uint64_t{0xFF} << (8 * r);
    } else {
        for (int r = rank - 1; r >= 0; r--) ahead |= uint64_t{0xFF} << (8 * r);
    }
    return files & ahead;
}

uint64_t isolatedPawns(uint64_t own) {
    uint64_t isolated = 0;
    for (int file = 0; file < 8; file++) {
        uint64_t onFile = own & (kFileA << file);
        uint64_t neighbours = 0;
        if (file > 0) neighbours |= kFileA << (file - 1);
        if (file < 7) neighbours |= kFileA << (file + 1);
        if (onFile && !(own & neighbours)) isolated |= onFile;
    }
    return isolated;
}

uint64_t passedPawns(Color side, uint64_t own, uint64_t enemy) {
    uint64_t passed = 0;
    for (uint64_t bb = own; bb; bb &= bb - 1) {
        Square sq = std::countr_zero(bb);
        if (!(enemy & frontSpan(side, sq))) passed |= uint64_t{1} << sq;
    }
    return passed;
}

namespace {

// One side's pawn-structure score (positive = good for that side).
PawnScore sideStructure(Color side, uint64_t own, uint64_t enemy) {
    PawnScore s;
    int isolated = std::popcount(isolatedPawns(own));
    s.mg += isolated * kIsolatedMg;
    s.eg += isolated * kIsolatedEg;
    for (uint64_t bb = passedPawns(side, own, enemy); bb; bb &= bb - 1) {
        Square sq = std::countr_zero(bb);
        int relativeRank = side == WHITE ? rankOf(sq) : 7 - rankOf(sq);
        s.mg += kPassedMg[relativeRank];
        s.eg += kPassedEg[relativeRank];
    }
    return s;
}

PawnTable g_pawnTable;  // the engine's own; the search is single-threaded

}  // namespace

PawnScore pawnStructure(uint64_t whitePawns, uint64_t blackPawns) {
    PawnScore w = sideStructure(WHITE, whitePawns, blackPawns);
    PawnScore b = sideStructure(BLACK, blackPawns, whitePawns);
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

// King safety 1, v2: the pawn shield (DESIGN.md, "King safety 1, v2").
// Middlegame only. Per file (the king's and the adjacent ones): nothing for
// an own pawn one square in front of the king, kShieldPushed for one two
// squares in front, kShieldMissing for neither. Every file counts -- v1
// exempted the d/e files and the king learned to walk there.
constexpr int kShieldPushed = -10, kShieldMissing = -25;

int shieldAt(Color side, Square king, uint64_t ownPawns) {
    int file = fileOf(king), rank = rankOf(king);
    int dir = side == WHITE ? 1 : -1;
    // File masks (bit f = file f): the window, and own pawns on the ranks one
    // and two squares in front of the king. Bitwise rather than per-file
    // probing: the first version cost 4.8% nodes/second.
    // Three files, clamped inside the board: an edge king uses its
    // neighbour's window (h1 -> f/g/h, like g1). A 2-file edge window let
    // the king drop a missing f-pawn from its count just by stepping g1-h1
    // (found by the pre-SPRT destination check).
    unsigned window = 0x7u << std::clamp(file - 1, 0, 5);
    auto row = [&](int r) { return r >= 0 && r < 8 ? unsigned(ownPawns >> (8 * r)) & 0xFFu : 0u; };
    unsigned intact = row(rank + dir) & window;
    unsigned pushed = row(rank + 2 * dir) & window & ~intact;
    unsigned missing = window & ~intact & ~pushed;
    return std::popcount(pushed) * kShieldPushed + std::popcount(missing) * kShieldMissing;
}

// With castling rights still held, the best of the current square and the
// castled squares still reachable, so castling itself never changes the
// score. With none left, the current square.
int kingShield(const BitBoard &board, Color side) {
    uint64_t own = board.pieceBB(makePiece(side, PAWN));
    int best = shieldAt(side, board.kingSquare(side), own);
    int rights = board.castlingRights();
    int kingside = side == WHITE ? WK_CASTLE : BK_CASTLE;
    int queenside = side == WHITE ? WQ_CASTLE : BQ_CASTLE;
    int backRank = side == WHITE ? 0 : 7;
    if (rights & kingside) best = std::max(best, shieldAt(side, makeSquare(6, backRank), own));
    if (rights & queenside) best = std::max(best, shieldAt(side, makeSquare(2, backRank), own));
    return best;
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

    // Outside the pawn hash: depends on the king squares and castling rights.
    // Middlegame only, so at phase 0 (where its blended weight is exactly
    // zero) it's skipped.
    int phase = gamePhase(board);
    if (phase > 0) mg += kingShield(board, WHITE) - kingShield(board, BLACK);

    // Tapered: all pieces on (phase 24) is pure middlegame, bare kings and
    // pawns (0) pure endgame, linear in between. Computed from White's side
    // and negated for Black, and C++ division truncates toward zero, so
    // the colour-mirror symmetry stays exact.
    int score = (mg * phase + eg * (kMaxPhase - phase)) / kMaxPhase;
    return (board.sideToMove() == WHITE) ? score : -score;
}

}  // namespace Eval
