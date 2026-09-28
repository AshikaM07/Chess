#pragma once

// The UCI (Universal Chess Interface) protocol loop: what a GUI like Cute
// Chess actually talks to. Reads commands from stdin, writes responses to
// stdout, until "quit" or end of input.
namespace UCI {
void loop();
}
