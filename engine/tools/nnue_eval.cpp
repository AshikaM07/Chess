// Evaluates training records with a net, for the Python comparisons
// (tools/nnue/test_export.py, tools/nnue/compare.py).
//
//   nnue_eval NET RECORDS [LIMIT]
//
// One line per record: the raw int32 output (scale QA * QB) and the
// centipawns, both from the side to move's point of view, by the build's
// path (SIMD if any); exits 1 if it ever differs from scalar.
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>

#include "../src/bitboard.h"
#include "../src/nnue.h"
#include "../src/packed.h"

int main(int argc, char **argv) {
    if (argc < 3) {
        std::cerr << "usage: nnue_eval NET RECORDS [LIMIT]\n";
        return 2;
    }
    std::string error;
    const auto net = NNUE::loadFile(argv[1], error);
    if (!net) {
        std::cerr << error << "\n";
        return 1;
    }
    const long limit = argc > 3 ? std::atol(argv[3]) : -1;
    std::ifstream in(argv[2], std::ios::binary);
    Packed::Record r;
    long n = 0;
    std::string out;
    while ((limit < 0 || n < limit) && in.read(reinterpret_cast<char *>(r.data()), r.size())) {
        BitBoard b;
        if (!b.setFromFEN(Packed::decode(r).fen)) {
            std::cerr << "bad record " << n << "\n";
            return 1;
        }
        NNUE::Accumulator acc;
        NNUE::refresh(*net, b, acc);
        const int32_t raw = NNUE::forward(*net, acc, b.sideToMove());
        if (raw != NNUE::forwardScalar(*net, acc, b.sideToMove())) {
            std::cerr << NNUE::simdPath() << " != scalar at record " << n << "\n";
            return 1;
        }
        out += std::to_string(raw) + " " + std::to_string(NNUE::toCentipawns(raw)) + "\n";
        n++;
    }
    std::fwrite(out.data(), 1, out.size(), stdout);
    std::cerr << n << " records, path " << NNUE::simdPath() << "\n";
    return 0;
}
