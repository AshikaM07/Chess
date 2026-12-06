#pragma once
#include <string>
#include <vector>

class BitBoard;

// The UCI (Universal Chess Interface) protocol: what a GUI like Cute Chess,
// or Ply's web app through its Web Worker, actually talks to.
namespace UCI {

// Sets up the engine's state (start position). Call once before handle().
void init();

// Handles one UCI command line; responses go to std::cout. Returns false
// on "quit" (after stopping any running search), true otherwise. The
// native binary calls this from loop(); the WebAssembly build calls it
// from ply_command() (wasm_main.cpp), once per line the page sends.
bool handle(const std::string &line);

// The answer to the non-UCI "legalmoves" command for `board`, one line:
//   legalmoves status <s> check <yes|no> fen <FEN> moves <uci> ...
// <s> is ongoing, checkmate, stalemate, insufficient, repetition (third
// occurrence) or fifty (halfmove clock >= 100); "moves" is empty unless
// the game is ongoing. No legal moves decides first (mate on the 100th
// half-move still wins), then insufficient material, repetition, fifty.
// The web app has no chess rules of its own: it asks this after every
// move (DESIGN.md, "The board and the play page").
std::string legalMovesLine(const BitBoard &board);

// The answer to the non-UCI "san" command: the moves `uci` (played in
// order from `board`) in standard algebraic notation, one line:
//   san Nf3 Nc6 Bb5 ...
// Disambiguation (file, then rank, then both), "x", "=Q", O-O / O-O-O,
// and "+" / "#" come from the engine's own move generation. Conversion
// stops at the first move that isn't legal, so the reply may be shorter
// than the request. Used for the web app's thinking panel (the PV) and
// move list (DESIGN.md, Weeks 6-7).
std::string sanLine(const BitBoard &board, const std::vector<std::string> &uci);

// The answer to the non-UCI "fromsan" command: SAN moves as written in a
// PGN, played in order from `board`, as UCI, one line:
//   fromsan e2e4 e7e5 ...
// or, at the first move that can't be read:
//   fromsan e2e4 ... error <n> illegal|ambiguous <SAN>
// (n counts from 1). Each SAN is matched against the engine's own SAN for
// every legal move, after removing + # ! ? and "e.p.", reading 0-0 as
// O-O and "e8Q" as "e8=Q"; an over-specified SAN ("Ngf3") or one without
// "x" is also accepted, an under-specified one that fits two moves is
// ambiguous. The web app's PGN reader (DESIGN.md, Weeks 8-9).
std::string fromSanLine(const BitBoard &board, const std::vector<std::string> &san);

// Native front end: init(), then handle() on every stdin line until
// "quit" or end of input.
void loop();

}  // namespace UCI
