#include "zobrist.h"
#include <cctype>

namespace Zobrist {

uint64_t pieceKeys[12][64];
uint64_t sideToMoveKey;
uint64_t castleKeys[4];
uint64_t epFileKeys[8];

namespace {
// splitmix64: fast, well-mixed, deterministic from a fixed seed.
// https://prng.di.unimi.it/splitmix64.c (public-domain algorithm; reimplemented here, not copied)
uint64_t splitmix64(uint64_t &state) {
    uint64_t z = (state += 0x9E3779B97F4A7C15ULL);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}
} // namespace

int pieceIndex(char piece) {
    int base;
    switch (std::toupper(static_cast<unsigned char>(piece))) {
        case 'P': base = 0; break;
        case 'N': base = 1; break;
        case 'B': base = 2; break;
        case 'R': base = 3; break;
        case 'Q': base = 4; break;
        case 'K': base = 5; break;
        default: return -1;
    }
    bool isBlack = std::islower(static_cast<unsigned char>(piece));
    return base + (isBlack ? 6 : 0);
}

void init() {
    uint64_t state = 0x2AA1F0C9D5B37E41ULL; // arbitrary fixed seed

    for (auto &row : pieceKeys)
        for (auto &key : row)
            key = splitmix64(state);

    sideToMoveKey = splitmix64(state);

    for (auto &key : castleKeys) key = splitmix64(state);
    for (auto &key : epFileKeys) key = splitmix64(state);
}

} // namespace Zobrist
