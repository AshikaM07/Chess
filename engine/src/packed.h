#pragma once
// The training-data record: one position in 32 bytes (DESIGN.md, Phase 4,
// "Training data"). Read by tools/nnue/format.py too: change both together.
//
//   bytes  0-7   occupancy bitboard (bit s = square s, a1 = 0), little-endian
//   bytes  8-23  4-bit piece codes (Piece: c*6 + type, 0-11), one per occupied
//                square in increasing square order; the first piece in the
//                low nibble of byte 8
//   byte  24     bit 0: side to move (1 = Black); bits 1-4: castling rights
//                (WK, WQ, BK, BQ, as in types.h)
//   byte  25     en passant file + 1, or 0
//   bytes 26-27  score, int16 centipawns, FROM WHITE'S POINT OF VIEW
//                (clamped to +-32767, so negating it never overflows)
//   byte  28     result, FROM WHITE'S POINT OF VIEW: 2 White won, 1 draw, 0 Black won
//   byte  29     halfmove clock (capped at 255)
//   bytes 30-31  fullmove number, little-endian (capped at 65535)
#include <array>
#include <cstdint>
#include <string>
#include "bitboard.h"

namespace Packed {

constexpr int kRecordBytes = 32;
using Record = std::array<uint8_t, kRecordBytes>;

enum Result : uint8_t { BLACK_WIN = 0, DRAW = 1, WHITE_WIN = 2 };

// Converts a side-to-move score (as the search returns it) to White's view.
inline int whiteScore(int stmScore, Color sideToMove) {
    return sideToMove == WHITE ? stmScore : -stmScore;
}

// The record for `board`, with a score already from White's point of view.
Record encode(const BitBoard &board, int scoreWhite, Result result);

// The position as a FEN (all six fields) and the score and result, as stored.
struct Decoded {
    std::string fen;
    int scoreWhite = 0;
    Result result = DRAW;
};
Decoded decode(const Record &r);

}  // namespace Packed
