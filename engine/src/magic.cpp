#include "magic.h"
#include <array>
#include <bit>
#include <vector>
#include "magic_numbers.h"
#include "sliding_attacks.h"

namespace {
using namespace SlidingAttacks;

struct MagicEntry {
    uint64_t mask = 0;
    uint64_t magic = 0;
    int shift = 0;
    std::vector<uint64_t> table;
};

// Builds every square's lookup table once, at first use: for each subset
// of the square's mask (the "carry-rippler" enumeration -- see
// tools/magic_finder.cpp, which validated `magics[s]` against exactly this
// same subset walk), compute the real attack set by ray-walking, and store
// it at the index the magic multiply produces. After this runs once, every
// later call is the O(1) lookup in Magic::rookAttacks/bishopAttacks.
std::array<MagicEntry, 64> buildTables(const uint64_t magics[64], bool isRook) {
    std::array<MagicEntry, 64> entries;
    for (Square s = 0; s < 64; s++) {
        MagicEntry &e = entries[s];
        e.mask = isRook ? rookMask(s) : bishopMask(s);
        e.magic = magics[s];
        int bits = std::popcount(e.mask);
        e.shift = 64 - bits;
        e.table.resize(size_t{1} << bits);

        uint64_t subset = 0;
        do {
            uint64_t index = (subset * e.magic) >> e.shift;
            e.table[index] = isRook ? rookAttacksSlow(s, subset) : bishopAttacksSlow(s, subset);
            subset = (subset - e.mask) & e.mask;
        } while (subset != 0);
    }
    return entries;
}

const std::array<MagicEntry, 64> &rookTables() {
    static const std::array<MagicEntry, 64> tables = buildTables(Magic::kRookMagics, true);
    return tables;
}

const std::array<MagicEntry, 64> &bishopTables() {
    static const std::array<MagicEntry, 64> tables = buildTables(Magic::kBishopMagics, false);
    return tables;
}
}  // namespace

namespace Magic {

uint64_t rookAttacks(Square s, uint64_t occupied) {
    const MagicEntry &e = rookTables()[s];
    uint64_t index = ((occupied & e.mask) * e.magic) >> e.shift;
    return e.table[index];
}

uint64_t bishopAttacks(Square s, uint64_t occupied) {
    const MagicEntry &e = bishopTables()[s];
    uint64_t index = ((occupied & e.mask) * e.magic) >> e.shift;
    return e.table[index];
}

}  // namespace Magic
