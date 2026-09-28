// Generates tools/openings.epd: a small book of standard, well-known
// opening lines (not a full UHO-scale book -- see docs/LOG.md for why),
// played out through the engine's own verified move generator so every
// resulting FEN is guaranteed legal, rather than hand-typed and possibly
// wrong. Not part of the engine; run once, its stdout is tools/openings.epd
// verbatim.
#include <iostream>
#include <sstream>
#include <string>
#include <vector>
#include "../src/bitboard.h"

namespace {
struct Line {
    const char *name;
    const char *uciMoves;  // space-separated, e.g. "e2e4 e7e5 g1f3 b8c6"
};

// Standard opening theory, both sides represented, a mix of open/closed/
// flank openings for variety. Each is a well-known, roughly balanced
// position from established theory, not a novelty -- what "opening book
// of balanced positions" means at this scale.
const Line kLines[] = {
    {"Ruy Lopez", "e2e4 e7e5 g1f3 b8c6 f1b5"},
    {"Italian Game", "e2e4 e7e5 g1f3 b8c6 f1c4"},
    {"Scotch Game", "e2e4 e7e5 g1f3 b8c6 d2d4"},
    {"Petrov Defense", "e2e4 e7e5 g1f3 g8f6"},
    {"Vienna Game", "e2e4 e7e5 b1c3"},
    {"Sicilian Najdorf", "e2e4 c7c5 g1f3 d7d6 d2d4 c5d4 f3d4 g8f6 b1c3 a7a6"},
    {"Sicilian Dragon", "e2e4 c7c5 g1f3 d7d6 d2d4 c5d4 f3d4 g8f6 b1c3 g7g6"},
    {"Sicilian Taimanov", "e2e4 c7c5 g1f3 b8c6 d2d4 c5d4 f3d4 e7e6"},
    {"French Defense", "e2e4 e7e6 d2d4 d7d5"},
    {"Caro-Kann Defense", "e2e4 c7c6 d2d4 d7d5"},
    {"Scandinavian Defense", "e2e4 d7d5"},
    {"Pirc Defense", "e2e4 d7d6 d2d4 g8f6 b1c3 g7g6"},
    {"Alekhine Defense", "e2e4 g8f6"},
    {"Queen's Gambit Declined", "d2d4 d7d5 c2c4 e7e6"},
    {"Queen's Gambit Accepted", "d2d4 d7d5 c2c4 d5c4"},
    {"Slav Defense", "d2d4 d7d5 c2c4 c7c6"},
    {"King's Indian Defense", "d2d4 g8f6 c2c4 g7g6 b1c3 f8g7"},
    {"Nimzo-Indian Defense", "d2d4 g8f6 c2c4 e7e6 b1c3 f8b4"},
    {"Grunfeld Defense", "d2d4 g8f6 c2c4 g7g6 b1c3 d7d5"},
    {"Queen's Indian Defense", "d2d4 g8f6 c2c4 e7e6 g1f3 b7b6"},
    {"Catalan Opening", "d2d4 g8f6 c2c4 e7e6 g2g3"},
    {"Benoni Defense", "d2d4 g8f6 c2c4 c7c5 d4d5"},
    {"English Opening (reversed Sicilian)", "c2c4 e7e5"},
    {"English Opening (symmetric)", "c2c4 c7c5"},
    {"Reti Opening", "g1f3 d7d5 c2c4"},
    {"Bird's Opening", "f2f4 d7d5"},
    {"Four Knights Game", "e2e4 e7e5 g1f3 b8c6 b1c3 g8f6"},
    {"Giuoco Piano", "e2e4 e7e5 g1f3 b8c6 f1c4 f8c5"},
    {"Two Knights Defense", "e2e4 e7e5 g1f3 b8c6 f1c4 g8f6"},
    {"Philidor Defense", "e2e4 e7e5 g1f3 d7d6"},
};
}  // namespace

int main() {
    // No header/comment line in the output: fastchess's EPD reader doesn't
    // skip '#'-prefixed lines, so a comment here would occasionally get
    // selected as a real "opening" once -order random cycles onto it --
    // confirmed the hard way (see docs/LOG.md's Weeks 3-4 entry).
    for (const Line &line : kLines) {
        BitBoard board;
        board.setStartPos();

        std::istringstream iss(line.uciMoves);
        std::string uci;
        bool ok = true;
        while (iss >> uci) {
            bool applied = false;
            for (const Move &m : board.generateLegalMoves()) {
                if (moveToUCI(m) == uci) {
                    board.makeMove(m);
                    applied = true;
                    break;
                }
            }
            if (!applied) {
                std::cerr << "FAILED to apply move " << uci << " in line \"" << line.name
                          << "\"\n";
                ok = false;
                break;
            }
        }
        if (ok) std::cout << board.toFEN() << " ; id \"" << line.name << "\";\n";
    }
    return 0;
}
