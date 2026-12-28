#include "human_prep.h"

#include <algorithm>

#include "bitboard.h"
#include "packed.h"

namespace Human {

namespace {
int get16(const Record &r, int at) { return r[at] | r[at + 1] << 8; }
void put16(PrepRecord &r, int at, int v) {
    r[at] = static_cast<uint8_t>(v & 0xFF);
    r[at + 1] = static_cast<uint8_t>((v >> 8) & 0xFF);
}
}  // namespace

int policyIndex(int from, int to, int promo, bool blackToMove) {
    if (blackToMove) {
        from ^= 56;
        to ^= 56;
    }
    if (promo >= KNIGHT && promo <= ROOK) {
        const int ff = from % 8, tf = to % 8;
        return 4096 + (ff * 3 + (tf - ff + 1)) * 3 + (promo - 1);
    }
    return from * 64 + to;
}

bool prepare(const Record &r, std::vector<std::string> &seen, PrepRecord &out, std::vector<uint16_t> &legal) {
    Packed::Record pr;
    std::copy(r.begin(), r.begin() + Packed::kRecordBytes, pr.begin());
    BitBoard b;
    if (!b.setFromFEN(Packed::decode(pr).fen)) return false;
    const bool black = b.sideToMove() == BLACK;
    out.fill(0);
    for (int s = 0; s < 64; s++) {
        const Piece p = b.pieceAt(s);
        if (p == NO_PIECE) continue;
        const bool own = colorOfPiece(p) == b.sideToMove();
        out[black ? s ^ 56 : s] = static_cast<uint8_t>(1 + typeOfPiece(p) + (own ? 0 : 6));
    }
    const int c = b.castlingRights();
    const int ownK = black ? BK_CASTLE : WK_CASTLE, ownQ = black ? BQ_CASTLE : WQ_CASTLE;
    const int oppK = black ? WK_CASTLE : BK_CASTLE, oppQ = black ? WQ_CASTLE : BQ_CASTLE;
    out[64] = static_cast<uint8_t>((c & ownK ? 1 : 0) | (c & ownQ ? 2 : 0) | (c & oppK ? 4 : 0) | (c & oppQ ? 8 : 0));
    out[65] = static_cast<uint8_t>(b.epSquare() == NO_SQUARE ? 0 : fileOf(b.epSquare()) + 1);
    // The position without the counters: Packed bytes 0-25.
    const std::string key(reinterpret_cast<const char *>(r.data()), 26);
    out[66] = std::find(seen.begin(), seen.end(), key) != seen.end() ? 1 : 0;
    seen.push_back(key);
    out[67] = r[48];

    const int mv = get16(r, 32);
    const int from = mv & 63, to = (mv >> 6) & 63, promo = (mv >> 12) & 15;
    const std::vector<Move> moves = b.generateLegalMoves();
    bool found = false;
    const size_t first = legal.size();
    for (const Move &m : moves) {
        const int mp = m.isPromotion() ? static_cast<int>(m.promoType()) : 0;
        legal.push_back(static_cast<uint16_t>(policyIndex(m.from(), m.to(), mp, black)));
        if (m.from() == from && m.to() == to && mp == promo) found = true;
    }
    if (!found || moves.size() > 255) {
        legal.resize(first);
        return false;
    }
    put16(out, 68, policyIndex(from, to, promo, black));
    for (int i = 0; i < 14; i++) out[70 + i] = r[34 + i];  // ratings, clocks, base, inc, spent
    out[84] = static_cast<uint8_t>(r[49] | (black ? 4 : 0));
    out[85] = static_cast<uint8_t>(moves.size());
    out[86] = r[50];
    out[87] = r[51];
    for (int i = 0; i < 8; i++) out[88 + i] = r[52 + i];
    return true;
}

}  // namespace Human
