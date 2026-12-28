#pragma once
// Training input for the human-move model (DESIGN.md, Phase 5, "Weeks 5-9"):
// one 64-byte human record (human_pgn.h) -> one 96-byte prepared record plus
// its legal moves, everything from the SIDE TO MOVE's view (the board
// mirrored top to bottom when Black is to move, colours swapped). Built with
// the engine's own move generator, so the legal mask is the engine's rules.
//
// Policy index (4,168 classes): from * 64 + to for every move except
// underpromotions (queen promotions included), squares in the side to
// move's view; an underpromotion (to N, B or R) is
// 4096 + (fromFile * 3 + (toFile - fromFile + 1)) * 3 + (piece - 1),
// piece 1 knight, 2 bishop, 3 rook.
//
// Prepared record, little-endian:
//   bytes  0-63  squares a1..h8 in the mover's view: 0 empty, 1-6 the
//                mover's pawn, knight, bishop, rook, queen, king, 7-12 the
//                opponent's
//   byte  64     castling, mover's view: 1 own king side, 2 own queen side,
//                4 opponent's king side, 8 opponent's queen side
//   byte  65     en passant file + 1, or 0 (the target is on the 6th rank)
//   byte  66     1 if this position (pieces, side, castling, en passant)
//                came earlier among the game's kept records, else 0
//   byte  67     band index
//   bytes 68-69  the played move's policy index
//   bytes 70-71  mover's rating       72-73  opponent's rating
//   bytes 74-75  mover's time left before the move (s)  76-77  opponent's
//   bytes 78-79  base (s)             80-81  increment (s)
//   bytes 82-83  time spent (s; analysis only, never an input)
//   byte  84     flags: bit 0 rapid, bit 1 ended on time, bit 2 Black to move
//   byte  85     number of legal moves (at most 218, so it fits)
//   bytes 86-87  ply                  88-95  the Lichess game id
#include <cstdint>
#include <string>
#include <vector>
#include "human_pgn.h"

namespace Human {

constexpr int kPolicySize = 4168;
constexpr int kPrepBytes = 96;
using PrepRecord = std::array<uint8_t, kPrepBytes>;

// The policy index of a move given as from, to (real squares) and the
// promotion piece type (0 none, 1 N .. 4 Q), with Black to move or not.
int policyIndex(int from, int to, int promo, bool blackToMove);

// Fills `out` and appends the legal moves' policy indices to `legal`.
// `seen` holds the game's earlier positions (cleared by the caller at each
// new game). False if the record's board or move can't be read, or the
// move isn't legal there.
bool prepare(const Record &r, std::vector<std::string> &seen, PrepRecord &out, std::vector<uint16_t> &legal);

}  // namespace Human
