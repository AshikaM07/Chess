#include "packed.h"

#include <algorithm>
#include <sstream>

namespace Packed {

namespace {
const char kPieceChars[] = "PNBRQKpnbrqk";

void put16(Record &r, int at, uint16_t v) {
    r[at] = static_cast<uint8_t>(v & 0xFF);
    r[at + 1] = static_cast<uint8_t>(v >> 8);
}
uint16_t get16(const Record &r, int at) {
    return static_cast<uint16_t>(r[at] | (r[at + 1] << 8));
}
}  // namespace

Record encode(const BitBoard &board, int scoreWhite, Result result) {
    Record r{};
    const uint64_t occ = board.occupied();
    for (int i = 0; i < 8; i++) r[i] = static_cast<uint8_t>(occ >> (8 * i));

    int n = 0;
    for (Square s = 0; s < 64; s++) {
        if (!(occ >> s & 1)) continue;
        const uint8_t code = static_cast<uint8_t>(board.pieceAt(s));
        r[8 + n / 2] |= static_cast<uint8_t>((n % 2) ? (code << 4) : code);
        n++;
    }

    r[24] = static_cast<uint8_t>((board.sideToMove() == BLACK ? 1 : 0) |
                                 ((board.castlingRights() & 0xF) << 1));
    r[25] = board.epSquare() == NO_SQUARE ? 0 : static_cast<uint8_t>(fileOf(board.epSquare()) + 1);
    const int clamped = std::clamp(scoreWhite, -32767, 32767);
    put16(r, 26, static_cast<uint16_t>(static_cast<int16_t>(clamped)));
    r[28] = result;
    r[29] = static_cast<uint8_t>(std::min(board.halfmoveClock(), 255));
    // fullmove isn't exposed by BitBoard; it is the FEN's sixth field.
    std::istringstream fen(board.toFEN());
    std::string field;
    int fullmove = 1;
    for (int i = 0; i < 6 && (fen >> field); i++)
        if (i == 5) fullmove = std::stoi(field);
    put16(r, 30, static_cast<uint16_t>(std::clamp(fullmove, 1, 65535)));
    return r;
}

Decoded decode(const Record &r) {
    uint64_t occ = 0;
    for (int i = 0; i < 8; i++) occ |= static_cast<uint64_t>(r[i]) << (8 * i);

    char board[64];
    std::fill(board, board + 64, '.');
    int n = 0;
    for (Square s = 0; s < 64; s++) {
        if (!(occ >> s & 1)) continue;
        const uint8_t byte = r[8 + n / 2];
        const int code = (n % 2) ? (byte >> 4) : (byte & 0xF);
        board[s] = kPieceChars[code < 12 ? code : 0];
        n++;
    }

    std::ostringstream fen;
    for (int rank = 7; rank >= 0; rank--) {
        int empty = 0;
        for (int file = 0; file < 8; file++) {
            const char c = board[makeSquare(file, rank)];
            if (c == '.') {
                empty++;
                continue;
            }
            if (empty) fen << empty;
            empty = 0;
            fen << c;
        }
        if (empty) fen << empty;
        if (rank) fen << '/';
    }
    const bool black = r[24] & 1;
    const int castling = (r[24] >> 1) & 0xF;
    fen << (black ? " b " : " w ");
    if (!castling) fen << '-';
    if (castling & WK_CASTLE) fen << 'K';
    if (castling & WQ_CASTLE) fen << 'Q';
    if (castling & BK_CASTLE) fen << 'k';
    if (castling & BQ_CASTLE) fen << 'q';
    fen << ' ';
    if (r[25]) fen << squareToStr(makeSquare(r[25] - 1, black ? 2 : 5));
    else fen << '-';
    fen << ' ' << static_cast<int>(r[29]) << ' ' << get16(r, 30);

    Decoded d;
    d.fen = fen.str();
    d.scoreWhite = static_cast<int16_t>(get16(r, 26));
    d.result = static_cast<Result>(r[28]);
    return d;
}

}  // namespace Packed
