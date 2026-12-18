#include "bench.h"
#include <chrono>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <string>
#include "bench_positions.h"
#include "bitboard.h"
#include "search.h"

namespace Bench {

void run(int depth, const Search::Features &features, const NNUE::Network *net) {
    using Clock = std::chrono::steady_clock;
    uint64_t totalNodes = 0, totalQNodes = 0;
    Search::CutoffStats stats;
    Search::TTStats ttStats;
    // One table, cleared before each position: every position is searched
    // as if first seen, so its node count doesn't depend on which positions
    // came before it. Only the searches are timed: clearing 64 MB takes
    // several ms, which would otherwise show up as lower nodes/second.
    // Always 64 MiB, not the UCI default, so the node count is the same in
    // every build (the WebAssembly build's default is 32).
    // Allocated on the first bench and kept: the WASM heap is a fixed
    // 128 MiB, and freeing and re-allocating 64 MiB let search-thread
    // allocations land in the freed space, so a later bench couldn't find
    // 64 MiB in one piece and aborted (OOM).
    static Search::TranspositionTable tt(kHashMb);
    Clock::duration searchTime{};

    for (size_t i = 0; i < kBenchPositions.size(); i++) {
        BitBoard board;
        if (!board.setFromFEN(kBenchPositions[i])) {
            std::cout << "position " << (i + 1) << ": invalid FEN, skipped\n";
            continue;
        }
        board.attachNet(net);
        tt.clear();
        auto start = Clock::now();
        Search::SearchResult result = Search::iterativeDeepening(board, depth, &tt, true, true, features);
        searchTime += Clock::now() - start;
        ttStats += result.ttStats;
        uint64_t nodes = result.nodes;
        totalNodes += nodes;
        totalQNodes += result.qnodes;
        stats += result.stats;
        std::cout << "position " << (i + 1) << "/" << kBenchPositions.size() << ": " << nodes
                  << " nodes\n"
                  << std::flush;
    }

    auto elapsedMs =
        std::chrono::duration_cast<std::chrono::milliseconds>(searchTime).count();
    double seconds = elapsedMs / 1000.0;
    double nps = seconds > 0 ? totalNodes / seconds : 0;

    std::cout << "\n===========================\n";
    std::cout << "Eval            : " << (net ? std::string("nnue ") + NNUE::embeddedName() : std::string("classic"))
              << "\n";
    std::cout << "Depth           : " << depth << "\n";
    std::cout << "Positions       : " << kBenchPositions.size() << "\n";
    std::cout << "Total time (ms) : " << elapsedMs << "\n";
    std::cout << "Nodes searched  : " << totalNodes << "\n";
    std::cout << "Nodes/second    : " << static_cast<uint64_t>(nps) << "\n";

    std::cout << std::fixed << std::setprecision(1);
    std::cout << "Quiescence nodes: " << totalQNodes << " ("
              << (totalNodes ? 100.0 * totalQNodes / totalNodes : 0.0) << "%)\n";
    auto report = [](const char *label, const Search::CutoffCounts &c) {
        auto pct = [&](uint64_t n) { return c.cutoffs ? 100.0 * n / c.cutoffs : 0.0; };
        std::cout << label << c.cutoffs << " cutoffs: " << pct(c.firstMove) << "% on 1st move, "
                  << pct(c.lateCapture) << "% later by a capture, " << pct(c.lateQuiet)
                  << "% later by a quiet move (" << pct(c.lateQuietAfterQuiet)
                  << "% after another plain quiet); " << pct(c.byKiller) << "% by a killer, "
                  << pct(c.byHashMove) << "% by the hash move\n"
                  << "                  hash move went first at " << pct(c.hashMoveFirst)
                  << "% of cut nodes and was the cutting move at "
                  << (c.hashMoveFirst ? 100.0 * c.byHashMove / c.hashMoveFirst : 0.0)
                  << "% of those\n"
                  << "                  counts: late capture " << c.lateCapture
                  << ", late quiet " << c.lateQuiet << " (after plain quiet "
                  << c.lateQuietAfterQuiet << ")\n";
    };
    report("Cutoffs (all)   : ", stats.all);
    report("Cutoffs (depth 2+): ", stats.interior);
    auto pctOf = [](uint64_t n, uint64_t d) { return d ? 100.0 * n / d : 0.0; };
    std::cout << "PVS             : " << stats.nullWindowSearches << " null-window searches, "
              << pctOf(stats.reSearches, stats.nullWindowSearches) << "% re-searched"
              << (features.pvs ? "" : " (PVS off)") << "\n";
    std::cout << "Null move       : " << stats.nullMoveTries << " tried, "
              << pctOf(stats.nullMoveCutoffs, stats.nullMoveTries) << "% cut"
              << (features.nullMove ? "" : " (null move off)") << "\n";
    std::cout << "LMR             : " << stats.lmrReduced << " reduced, "
              << pctOf(stats.lmrReSearches, stats.lmrReduced) << "% re-searched at full depth"
              << (features.lmr ? "" : " (LMR off)") << "\n";
    std::cout << "Reverse futility: " << stats.rfpCutoffs << " cutoffs"
              << (features.reverseFutility ? "" : " (off)") << "\n";
    std::cout << "Futility        : " << stats.futilityPruned << " moves skipped"
              << (features.futility ? "" : " (off)") << "\n";
    std::cout << "Aspiration      : " << stats.aspirationSearches << " windowed root searches, "
              << stats.aspirationFailLow << " failed low, " << stats.aspirationFailHigh
              << " failed high" << (features.aspiration ? "" : " (off)") << "\n";
    std::cout << "Draw rules      : " << stats.repetitionDraws << " repetitions, "
              << stats.fiftyMoveDraws << " fifty-move draws, " << stats.insufficientMaterialDraws
              << " insufficient material"
              << (features.repetition ? "" : " (off)") << "\n";
    std::cout << "TT              : " << ttStats.probes << " probes, "
              << pctOf(ttStats.hits, ttStats.probes) << "% hit, "
              << pctOf(ttStats.cutoffs, ttStats.probes) << "% cut the node off, "
              << pctOf(ttStats.collisions, ttStats.probes) << "% slot held another position; "
              << ttStats.stores << " stores, " << ttStats.evictions
              << " evicted another position; illegal hash moves " << ttStats.hashMoveIllegal
              << "\n";
    std::cout << std::flush;
}

}  // namespace Bench
