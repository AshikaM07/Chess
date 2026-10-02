#include "see.h"
#include <algorithm>
#include <bit>
#include "eval.h"
#include "magic.h"

namespace Search {
namespace {

// The king's value only matters as "the piece now standing on the square":
// capturing it is never actually allowed (see the king rule in see()), so
// anything larger than the queen works.
constexpr int kValue[] = {Eval::PAWN_VALUE, Eval::KNIGHT_VALUE, Eval::BISHOP_VALUE,
                          Eval::ROOK_VALUE, Eval::QUEEN_VALUE, 20000};

int victimValue(const BitBoard &board, const Move &m) {
    if (m.flag() == EN_PASSANT) return Eval::PAWN_VALUE;
    return kValue[typeOfPiece(board.pieceAt(m.to()))];
}

}  // namespace

int see(const BitBoard &board, const Move &m) {
    const Square to = m.to();
    // gain[d]: what the side making capture d nets if the exchange stopped
    // right after it. Every capture removes a piece, so 32 is plenty.
    int gain[32];
    int d = 0;
    gain[0] = victimValue(board, m);

    uint64_t occupied = board.occupied() ^ (uint64_t{1} << m.from());
    if (m.flag() == EN_PASSANT) {
        // The captured pawn isn't on `to`; it's beside the capturing pawn.
        occupied ^= uint64_t{1} << makeSquare(fileOf(to), rankOf(m.from()));
    }
    int onSquare = kValue[typeOfPiece(board.pieceAt(m.from()))];  // the piece now on `to`
    Color side = colorOfPiece(board.pieceAt(m.from())) == WHITE ? BLACK : WHITE;

    const uint64_t diagonal = board.pieceBB(WHITE_BISHOP) | board.pieceBB(BLACK_BISHOP) |
                              board.pieceBB(WHITE_QUEEN) | board.pieceBB(BLACK_QUEEN);
    const uint64_t straight = board.pieceBB(WHITE_ROOK) | board.pieceBB(BLACK_ROOK) |
                              board.pieceBB(WHITE_QUEEN) | board.pieceBB(BLACK_QUEEN);
    uint64_t attackers = board.attackersTo(to, occupied);

    while (true) {
        uint64_t mine = 0;
        for (int pt = PAWN; pt <= KING; pt++) mine |= board.pieceBB(makePiece(side, PieceType(pt)));
        mine &= attackers;
        if (!mine) break;

        // Least valuable attacker.
        PieceType pt = PAWN;
        uint64_t from = 0;
        for (int t = PAWN; t <= KING; t++) {
            from = mine & board.pieceBB(makePiece(side, PieceType(t)));
            if (from) {
                pt = PieceType(t);
                from &= -from;  // lowest set bit: any one of them
                break;
            }
        }
        // The king may only recapture if nothing of the other side would
        // still attack the square afterwards.
        if (pt == KING) {
            uint64_t theirs = 0;
            Color other = side == WHITE ? BLACK : WHITE;
            for (int t = PAWN; t <= KING; t++) theirs |= board.pieceBB(makePiece(other, PieceType(t)));
            if (attackers & theirs & ~from) break;
        }

        d++;
        gain[d] = onSquare - gain[d - 1];
        onSquare = kValue[pt];
        occupied ^= from;
        // Sliders behind the piece that just captured now see the square.
        attackers |= (Magic::bishopAttacks(to, occupied) & diagonal) |
                     (Magic::rookAttacks(to, occupied) & straight);
        attackers &= occupied;
        side = side == WHITE ? BLACK : WHITE;
    }

    // Back up: at each step the side to capture may decline instead.
    for (; d > 0; d--) gain[d - 1] = -std::max(-gain[d - 1], gain[d]);
    return gain[0];
}

namespace {

// Best the side to move can net from captures on `to` alone, given it may
// also stop (0). Legal moves only; a queen promotion counts its gain.
int exchangeOnSquare(BitBoard &board, Square to) {
    int best = 0;
    for (const Move &m : board.generateLegalMoves()) {
        if (m.to() != to || !m.isCapture() || m.flag() == EN_PASSANT) continue;
        if (m.isPromotion() && m.promoType() != QUEEN) continue;
        int gain = kValue[typeOfPiece(board.pieceAt(to))];
        if (m.isPromotion()) gain += Eval::QUEEN_VALUE - Eval::PAWN_VALUE;
        board.makeMove(m);
        best = std::max(best, gain - exchangeOnSquare(board, to));
        board.unmakeMove();
    }
    return best;
}

}  // namespace

int seeReference(BitBoard board, const Move &m) {
    int gain = victimValue(board, m);
    if (m.isPromotion()) gain += kValue[m.promoType()] - Eval::PAWN_VALUE;
    board.makeMove(m);
    return gain - exchangeOnSquare(board, m.to());
}

}  // namespace Search
