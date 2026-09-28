// The actual engine binary a UCI GUI (Cute Chess, etc.) launches and talks
// to over stdin/stdout.
#include "uci.h"

int main() {
    UCI::loop();
    return 0;
}
