#pragma once
// Standard algebraic notation, from the engine's own move generation: the
// UCI "san" and "fromsan" commands (uci.cpp) and the PGN extractor for the
// human-move data (tools/human_extract.cpp, DESIGN.md Phase 5) share it.
#include <string>
#include <vector>

#include "bitboard.h"

namespace San {

// One move in SAN without the check suffix; `b` is the position before it,
// `legal` its legal moves. Doesn't change `b`.
std::string sanBase(const BitBoard &b, const Move &m, const std::vector<Move> &legal);

// One move in SAN, with "+" or "#". Makes the move on `b` (the caller
// passes a copy).
std::string toSan(BitBoard &b, const Move &m, const std::vector<Move> &legal);

// A SAN as written in a PGN, tidied for matching: check and annotation
// marks (+ # ! ?) and "e.p." removed, "0-0" read as "O-O", "e8Q" as "e8=Q".
std::string tidySan(std::string s);

// Reads one SAN as written in a PGN against the position `b` and its legal
// moves: the engine's own SAN first, then the lenient forms (over-specified,
// or without "x"). An under-specified SAN that fits two moves is ambiguous.
enum class Read { OK, ILLEGAL, AMBIGUOUS };
Read fromSan(const BitBoard &b, const std::vector<Move> &legal, const std::string &san, Move &out);

}  // namespace San
