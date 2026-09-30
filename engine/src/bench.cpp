#include "bench.h"
#include <chrono>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include "bench_positions.h"
#include "bitboard.h"
#include "search.h"

namespace Bench {

void run(int depth) {
    using Clock = std::chrono::steady_clock;
    uint64_t totalNodes = 0;
    Search::CutoffStats stats;
    auto start = Clock::now();

    for (size_t i = 0; i < kBenchPositions.size(); i++) {
        BitBoard board;
        if (!board.setFromFEN(kBenchPositions[i])) {
            std::cout << "position " << (i + 1) << ": invalid FEN, skipped\n";
            continue;
        }
        Search::SearchResult result = Search::iterativeDeepening(board, depth);
        uint64_t nodes = result.nodes;
        totalNodes += nodes;
        stats += result.stats;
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
    std::cout << "Nodes/second    : " << static_cast<uint64_t>(nps) << "\n";

    std::cout << std::fixed << std::setprecision(1);
    auto report = [](const char *label, const Search::CutoffCounts &c) {
        auto pct = [&](uint64_t n) { return c.cutoffs ? 100.0 * n / c.cutoffs : 0.0; };
        std::cout << label << c.cutoffs << " cutoffs: " << pct(c.firstMove) << "% on 1st move, "
                  << pct(c.lateCapture) << "% later by a capture, " << pct(c.lateQuiet)
                  << "% later by a quiet move (" << pct(c.lateQuietAfterQuiet)
                  << "% after another plain quiet); " << pct(c.byKiller) << "% by a killer\n"
                  << "                  counts: late capture " << c.lateCapture
                  << ", late quiet " << c.lateQuiet << " (after plain quiet "
                  << c.lateQuietAfterQuiet << ")\n";
    };
    report("Cutoffs (all)   : ", stats.all);
    report("Cutoffs (depth 2+): ", stats.interior);
    std::cout << std::flush;
}

}  // namespace Bench
