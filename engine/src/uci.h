#pragma once
#include <string>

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

// Native front end: init(), then handle() on every stdin line until
// "quit" or end of input.
void loop();

}  // namespace UCI
