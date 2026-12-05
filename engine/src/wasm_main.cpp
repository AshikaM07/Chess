// The WebAssembly front end (Phase 3): the same UCI handler as the native
// binary, fed one line at a time by the page's Web Worker instead of stdin.
// Responses go to std::cout, which Emscripten hands to Module.print line by
// line; the worker posts each line to the page. See DESIGN.md, "The engine
// in WebAssembly, in a Web Worker".
#include <emscripten/emscripten.h>
#include "uci.h"

// One UCI command line. Returns 0 after "quit", 1 otherwise. "go" returns
// at once: the search runs on its own thread, as natively.
extern "C" EMSCRIPTEN_KEEPALIVE int ply_command(const char *line) {
    return UCI::handle(line) ? 1 : 0;
}

// Runs once when the module loads; the runtime stays alive afterwards
// (Emscripten's default, EXIT_RUNTIME=0), waiting for ply_command() calls.
int main() {
    UCI::init();
    return 0;
}
