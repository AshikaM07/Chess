#pragma once
#include <string>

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

// Native front end: init(), then handle() on every stdin line until
// "quit" or end of input.
void loop();

}  // namespace UCI
