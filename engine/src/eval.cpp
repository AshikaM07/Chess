#include "eval.h"
#include <algorithm>
#include <bit>
#include "magic.h"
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

// Mobility (DESIGN.md, "Mobility"): per N/B/R/Q, the squares it attacks
// that aren't occupied by its own pieces or attacked by an enemy pawn.
// Linear per piece type, centred on a typical count, in both phases.
constexpr int kMobilityCentre[6] = {0, 4, 6, 7, 13, 0};
constexpr int kMobilityMg[6] = {0, 4, 5, 2, 1, 0};
constexpr int kMobilityEg[6] = {0, 4, 5, 4, 2, 0};
constexpr uint64_t kFileH = kFileA << 7;

uint64_t pawnAttacks(Color side, uint64_t pawns) {
    // a1 = 0, so "up the board" is +8: a white pawn on s attacks s+7 and
    // s+9, masked so they don't wrap around the board edge.
    if (side == WHITE) return ((pawns << 7) & ~kFileH) | ((pawns << 9) & ~kFileA);
    return ((pawns >> 9) & ~kFileH) | ((pawns >> 7) & ~kFileA);
}

uint64_t pieceAttacks(PieceType pt, Square s, uint64_t occupied) {
    switch (pt) {
        case KNIGHT: return BitBoard::knightAttacksFrom(s);
        case BISHOP: return Magic::bishopAttacks(s, occupied);
        case ROOK: return Magic::rookAttacks(s, occupied);
        case QUEEN: return Magic::bishopAttacks(s, occupied) | Magic::rookAttacks(s, occupied);
        default: return 0;
    }
}

PawnScore mobility(const BitBoard &board, Color side) {
    Color enemy = side == WHITE ? BLACK : WHITE;
    uint64_t occupied = board.occupied();
    uint64_t own = 0;
    for (int pt = PAWN; pt <= KING; pt++) own |= board.pieceBB(makePiece(side, PieceType(pt)));
    uint64_t usable = ~own & ~pawnAttacks(enemy, board.pieceBB(makePiece(enemy, PAWN)));
    PawnScore s;
    for (int pt = KNIGHT; pt <= QUEEN; pt++) {
        for (uint64_t bb = board.pieceBB(makePiece(side, PieceType(pt))); bb; bb &= bb - 1) {
            Square sq = std::countr_zero(bb);
            int n = std::popcount(pieceAttacks(PieceType(pt), sq, occupied) & usable);
            s.mg += (n - kMobilityCentre[pt]) * kMobilityMg[pt];
            s.eg += (n - kMobilityCentre[pt]) * kMobilityEg[pt];
        }
    }
    return s;
}

// Rooks on open files (DESIGN.md): per rook, by the file it stands on --
// open (no pawns) or half-open (no own pawn, an enemy pawn). About file
// control, not squares: a rook behind its own piece on an open file still
// gets it, which mobility can't see.
constexpr int kRookOpenMg = 20, kRookOpenEg = 10;
constexpr int kRookHalfOpenMg = 10, kRookHalfOpenEg = 5;

PawnScore rookFiles(const BitBoard &board, Color side) {
    Color enemy = side == WHITE ? BLACK : WHITE;
    uint64_t ownPawns = board.pieceBB(makePiece(side, PAWN));
    uint64_t enemyPawns = board.pieceBB(makePiece(enemy, PAWN));
    PawnScore s;
    for (uint64_t bb = board.pieceBB(makePiece(side, ROOK)); bb; bb &= bb - 1) {
        uint64_t file = kFileA << fileOf(std::countr_zero(bb));
        if (ownPawns & file) continue;
        bool open = !(enemyPawns & file);
        s.mg += open ? kRookOpenMg : kRookHalfOpenMg;
        s.eg += open ? kRookOpenEg : kRookHalfOpenEg;
    }
    return s;
}

// Bishop pair (DESIGN.md): a bishop on each square colour. Tapered.
constexpr int kBishopPairMg = 25, kBishopPairEg = 50;
constexpr uint64_t kLightSquares = 0x55AA55AA55AA55AAULL;  // a1 is dark

PawnScore bishopPair(const BitBoard &board, Color side) {
    uint64_t bishops = board.pieceBB(makePiece(side, BISHOP));
    if ((bishops & kLightSquares) && (bishops & ~kLightSquares)) return {kBishopPairMg, kBishopPairEg};
    return {};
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

    PawnScore whiteMob = mobility(board, WHITE), blackMob = mobility(board, BLACK);
    mg += whiteMob.mg - blackMob.mg;
    eg += whiteMob.eg - blackMob.eg;

    PawnScore whitePair = bishopPair(board, WHITE), blackPair = bishopPair(board, BLACK);
    mg += whitePair.mg - blackPair.mg;
    eg += whitePair.eg - blackPair.eg;

    PawnScore whiteRooks = rookFiles(board, WHITE), blackRooks = rookFiles(board, BLACK);
    mg += whiteRooks.mg - blackRooks.mg;
    eg += whiteRooks.eg - blackRooks.eg;

    // Tapered: all pieces on (phase 24) is pure middlegame, bare kings and
    // pawns (0) pure endgame, linear in between. Computed from White's side
    // and negated for Black, and C++ division truncates toward zero, so
    // the colour-mirror symmetry stays exact.
    int phase = gamePhase(board);
    int score = (mg * phase + eg * (kMaxPhase - phase)) / kMaxPhase;
    return (board.sideToMove() == WHITE) ? score : -score;
}

}  // namespace Eval
