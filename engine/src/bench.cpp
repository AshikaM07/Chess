#include "bench.h"
#include <chrono>
#include <cstdint>
#include <iostream>
#include "bench_positions.h"
#include "bitboard.h"
#include "search.h"

namespace Bench {

void run(int depth) {
    using Clock = std::chrono::steady_clock;
    uint64_t totalNodes = 0;
    auto start = Clock::now();

    for (size_t i = 0; i < kBenchPositions.size(); i++) {
        BitBoard board;
        if (!board.setFromFEN(kBenchPositions[i])) {
            std::cout << "position " << (i + 1) << ": invalid FEN, skipped\n";
            continue;
        }
        uint64_t nodes = Search::iterativeDeepening(board, depth).nodes;
        totalNodes += nodes;
        std::cout << "position " << (i + 1) << "/" << kBenchPositions.size() << ": " << nodes
                  << " nodes\n"
                  << std::flush;
    }

    auto elapsedMs =
        std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start).count();
    double seconds = elapsedMs / 1000.0;
    double nps = seconds > 0 ? totalNodes / seconds : 0;

    std::cout << "\n===========================\n";
    std::cout << "Depth           : " << depth << "\n";
    std::cout << "Positions       : " << kBenchPositions.size() << "\n";
    std::cout << "Total time (ms) : " << elapsedMs << "\n";
    std::cout << "Nodes searched  : " << totalNodes << "\n";
    std::cout << "Nodes/second    : " << static_cast<uint64_t>(nps) << "\n"
              << std::flush;
}

}  // namespace Bench
