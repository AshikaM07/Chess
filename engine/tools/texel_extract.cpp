// Texel tuning (Week 15, DESIGN.md): reduce positions to their eval terms.
//
// Reads one FEN per line on stdin. For each, writes one line:
//   <in_check> <static> <qsearch> <phase> <idx>:<coef> <idx>:<coef> ...
// static and qsearch are from the side to move (the engine's convention);
// the features are from White's point of view. Every eval term is a weight
// times a count, blended by phase:
//   white_eval = (sum_i coef_i * mg_i * phase + sum_i coef_i * eg_i * (24 - phase)) / 24
// so each position is reduced to these counts once and the tuner never
// calls the engine again.
//
// Features 0-384 are the engine's current eval. 385-389 are the rejected
// terms re-checked on top of the tuned base (DESIGN.md): doubled pawns,
// rooks on open / half-open files, king shield v2 (pushed / missing), at
// their definitions on the experiment/ branches.
//
// Self-check: the eval rebuilt from the features with the current weights
// must equal Eval::evaluate exactly, for every position. Any mismatch stops
// the tool. `--weights` prints the current weights instead (one
// "<idx> <mg> <eg>" line each), for the tuner's starting point.
#include <algorithm>
#include <bit>
#include <cstdio>
#include <iostream>
#include <map>
#include <string>
#include <vector>
#include "bitboard.h"
#include "eval.h"
#include "pst_tables.h"
#include "search.h"

namespace {

constexpr uint64_t kFileA = 0x0101010101010101ULL;

// Layout of the feature vector.
constexpr int kMaterial = 0;     // 5: P N B R Q
constexpr int kPstPawn = 5;      // 48: PeSTO squares 8..55
constexpr int kPstPiece = 53;    // 5 x 64: N B R Q K
constexpr int kIsolated = 373;   // 1
constexpr int kPassed = 374;     // 6: relative rank 1..6
constexpr int kMobility = 380;   // 4: N B R Q, sum of (count - centre)
constexpr int kBishopPair = 384; // 1
constexpr int kDoubled = 385;
constexpr int kRookOpen = 386;
constexpr int kRookHalfOpen = 387;
constexpr int kShieldPushed = 388;
constexpr int kShieldMissing = 389;
constexpr int kFeatures = 390;
constexpr int kBaseFeatures = 385;

// Current weights (eval.cpp), duplicated here; the self-check proves the copy.
constexpr int kMat[5] = {Eval::PAWN_VALUE, Eval::KNIGHT_VALUE, Eval::BISHOP_VALUE, Eval::ROOK_VALUE,
                         Eval::QUEEN_VALUE};
constexpr int kIsoMg = -10, kIsoEg = -20;
constexpr int kPassedMg[8] = {0, 5, 10, 15, 25, 40, 60, 0};
constexpr int kPassedEg[8] = {0, 10, 20, 35, 60, 100, 150, 0};
constexpr int kMobCentre[6] = {0, 4, 6, 7, 13, 0};
constexpr int kMobMg[6] = {0, 4, 5, 2, 1, 0};
constexpr int kMobEg[6] = {0, 4, 5, 4, 2, 0};
constexpr int kPairMg = 25, kPairEg = 50;

void currentWeights(std::vector<int> &mg, std::vector<int> &eg) {
    mg.assign(kFeatures, 0);
    eg.assign(kFeatures, 0);
    for (int p = 0; p < 5; p++) mg[kMaterial + p] = eg[kMaterial + p] = kMat[p];
    for (int s = 8; s < 56; s++) {
        mg[kPstPawn + s - 8] = PST::kMG[PAWN][s];
        eg[kPstPawn + s - 8] = PST::kEG[PAWN][s];
    }
    for (int pt = KNIGHT; pt <= KING; pt++)
        for (int s = 0; s < 64; s++) {
            mg[kPstPiece + (pt - KNIGHT) * 64 + s] = PST::kMG[pt][s];
            eg[kPstPiece + (pt - KNIGHT) * 64 + s] = PST::kEG[pt][s];
        }
    mg[kIsolated] = kIsoMg;
    eg[kIsolated] = kIsoEg;
    for (int r = 1; r <= 6; r++) {
        mg[kPassed + r - 1] = kPassedMg[r];
        eg[kPassed + r - 1] = kPassedEg[r];
    }
    for (int pt = KNIGHT; pt <= QUEEN; pt++) {
        mg[kMobility + pt - KNIGHT] = kMobMg[pt];
        eg[kMobility + pt - KNIGHT] = kMobEg[pt];
    }
    mg[kBishopPair] = kPairMg;
    eg[kBishopPair] = kPairEg;
    // 385-389: not in the current eval, so weight 0 (the self-check holds).
}

// King shield v2's counts at the square the engine would use (with castling
// rights, the best of the current and castled squares under its weights
// -10 / -25). Returns {pushed, missing}.
std::pair<int, int> shieldCounts(const BitBoard &board, Color side) {
    uint64_t own = board.pieceBB(makePiece(side, PAWN));
    auto at = [&](Square king) {
        int file = fileOf(king), rank = rankOf(king);
        int dir = side == WHITE ? 1 : -1;
        unsigned window = 0x7u << std::clamp(file - 1, 0, 5);
        auto row = [&](int r) { return r >= 0 && r < 8 ? unsigned(own >> (8 * r)) & 0xFFu : 0u; };
        unsigned intact = row(rank + dir) & window;
        unsigned pushed = row(rank + 2 * dir) & window & ~intact;
        unsigned missing = window & ~intact & ~pushed;
        return std::pair<int, int>{std::popcount(pushed), std::popcount(missing)};
    };
    auto score = [](std::pair<int, int> c) { return -10 * c.first - 25 * c.second; };
    auto best = at(board.kingSquare(side));
    int rights = board.castlingRights();
    int kingside = side == WHITE ? WK_CASTLE : BK_CASTLE;
    int queenside = side == WHITE ? WQ_CASTLE : BQ_CASTLE;
    int backRank = side == WHITE ? 0 : 7;
    if (rights & kingside) {
        auto c = at(makeSquare(6, backRank));
        if (score(c) > score(best)) best = c;
    }
    if (rights & queenside) {
        auto c = at(makeSquare(2, backRank));
        if (score(c) > score(best)) best = c;
    }
    return best;
}

std::map<int, int> features(const BitBoard &board) {
    std::map<int, int> f;
    for (int side = 0; side < 2; side++) {
        Color c = side == 0 ? WHITE : BLACK;
        Color enemy = side == 0 ? BLACK : WHITE;
        int sign = side == 0 ? 1 : -1;
        for (int pt = PAWN; pt <= KING; pt++) {
            for (uint64_t bb = board.pieceBB(makePiece(c, PieceType(pt))); bb; bb &= bb - 1) {
                int s = std::countr_zero(bb);
                int ps = side == 0 ? (s ^ 56) : s;  // PeSTO square
                if (pt != KING) f[kMaterial + pt] += sign;
                if (pt == PAWN) f[kPstPawn + ps - 8] += sign;
                else f[kPstPiece + (pt - KNIGHT) * 64 + ps] += sign;
            }
        }
        uint64_t own = board.pieceBB(makePiece(c, PAWN));
        uint64_t opp = board.pieceBB(makePiece(enemy, PAWN));
        f[kIsolated] += sign * std::popcount(Eval::isolatedPawns(own));
        for (uint64_t bb = Eval::passedPawns(c, own, opp); bb; bb &= bb - 1) {
            Square sq = std::countr_zero(bb);
            int rel = c == WHITE ? rankOf(sq) : 7 - rankOf(sq);
            f[kPassed + rel - 1] += sign;
        }
        // Mobility, as Eval::mobility counts it.
        uint64_t ownAll = 0;
        for (int pt = PAWN; pt <= KING; pt++) ownAll |= board.pieceBB(makePiece(c, PieceType(pt)));
        uint64_t usable = ~ownAll & ~Eval::pawnAttacks(enemy, opp);
        for (int pt = KNIGHT; pt <= QUEEN; pt++) {
            for (uint64_t bb = board.pieceBB(makePiece(c, PieceType(pt))); bb; bb &= bb - 1) {
                Square sq = std::countr_zero(bb);
                int n = std::popcount(Eval::pieceAttacks(PieceType(pt), sq, board.occupied()) & usable);
                f[kMobility + pt - KNIGHT] += sign * (n - kMobCentre[pt]);
            }
        }
        if (Eval::bishopPair(board, c).mg != 0) f[kBishopPair] += sign;
        // Re-check terms.
        for (int file = 0; file < 8; file++) {
            int onFile = std::popcount(own & (kFileA << file));
            if (onFile > 1) f[kDoubled] += sign * (onFile - 1);
        }
        for (uint64_t bb = board.pieceBB(makePiece(c, ROOK)); bb; bb &= bb - 1) {
            uint64_t file = kFileA << fileOf(std::countr_zero(bb));
            if (own & file) continue;
            f[(opp & file) ? kRookHalfOpen : kRookOpen] += sign;
        }
        auto [pushed, missing] = shieldCounts(board, c);
        f[kShieldPushed] += sign * pushed;
        f[kShieldMissing] += sign * missing;
    }
    std::map<int, int> nonzero;
    for (auto [i, v] : f)
        if (v != 0) nonzero[i] = v;
    return nonzero;
}

}  // namespace

int main(int argc, char **argv) {
    std::vector<int> mg, eg;
    currentWeights(mg, eg);
    if (argc > 1 && std::string(argv[1]) == "--weights") {
        for (int i = 0; i < kFeatures; i++) std::printf("%d %d %d\n", i, mg[i], eg[i]);
        return 0;
    }
    std::ios::sync_with_stdio(false);
    std::string line;
    long n = 0;
    Eval::PawnTable pawns;
    while (std::getline(std::cin, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        BitBoard board;
        if (!board.setFromFEN(line)) {
            std::fprintf(stderr, "bad FEN at line %ld: %s\n", n + 1, line.c_str());
            return 1;
        }
        auto f = features(board);
        int phase = Eval::gamePhase(board);
        long smg = 0, seg = 0;
        for (auto [i, v] : f) {
            if (i >= kBaseFeatures) continue;
            smg += long(v) * mg[i];
            seg += long(v) * eg[i];
        }
        int white = int((smg * phase + seg * (Eval::kMaxPhase - phase)) / Eval::kMaxPhase);
        int stat = Eval::evaluate(board, &pawns);
        int expect = board.sideToMove() == WHITE ? white : -white;
        if (stat != expect) {
            std::fprintf(stderr, "SELF-CHECK FAILED at line %ld: evaluate %d, rebuilt %d: %s\n", n + 1,
                         stat, expect, line.c_str());
            return 2;
        }
        bool check = board.inCheck(board.sideToMove());
        int q = check ? stat : Search::alphaBeta(board, 0).score;
        std::string out = std::to_string(int(check)) + " " + std::to_string(stat) + " " +
                          std::to_string(q) + " " + std::to_string(phase);
        for (auto [i, v] : f) out += " " + std::to_string(i) + ":" + std::to_string(v);
        out += "\n";
        std::fputs(out.c_str(), stdout);
        n++;
    }
    std::fprintf(stderr, "%ld positions, self-check passed on all\n", n);
    return 0;
}
