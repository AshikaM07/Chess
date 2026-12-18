// The scale of the two evals, for the search's eval-based margins
// (DESIGN.md, "NNUE in the search"): on training records, the classic eval
// and the embedded net side by side.
//
//   eval_scale RECORDS [LIMIT]
//
// Prints, for each eval: |static eval| percentiles; the least-squares slope
// of the search score on the eval (1 = the same scale as the scores the
// search returned); and, over every quiet move that doesn't give check,
// how far one move changes the eval (child, negated, minus parent) --
// what reverse futility (80 x depth) and futility (150, 300) margins bet
// against -- as percentiles and as the share of moves beyond each margin.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include "../src/bitboard.h"
#include "../src/eval.h"
#include "../src/nnue.h"
#include "../src/packed.h"

namespace {

double pct(std::vector<double> v, double p) {
    if (v.empty()) return 0;
    std::sort(v.begin(), v.end());
    return v[std::min(v.size() - 1, static_cast<size_t>(p / 100.0 * static_cast<double>(v.size())))];
}

struct Stats {
    std::vector<double> absEval, swing;
    double sxy = 0, sxx = 0;
};

void report(const char *name, const Stats &s) {
    std::printf("%s\n", name);
    std::printf("  |eval| cp: p50 %.0f  p90 %.0f  p99 %.0f  max %.0f\n", pct(s.absEval, 50),
                pct(s.absEval, 90), pct(s.absEval, 99), pct(s.absEval, 100));
    std::printf("  search score ~ k * eval (|score| <= 1000): k = %.3f\n", s.sxy / s.sxx);
    std::vector<double> abs = s.swing;
    for (double &v : abs) v = std::abs(v);
    std::printf("  quiet-move swing |child - parent| cp (%zu moves): p50 %.0f  p90 %.0f  p99 %.0f  p99.9 %.0f\n",
                abs.size(), pct(abs, 50), pct(abs, 90), pct(abs, 99), pct(abs, 99.9));
    std::printf("  moves gaining more than a margin:");
    for (int m : {80, 150, 160, 240, 300, 400}) {
        size_t n = 0;
        for (double d : s.swing) n += d > m;  // signed gain for the mover
        std::printf("  >%d: %.3f%%", m, 100.0 * static_cast<double>(n) / static_cast<double>(s.swing.size()));
    }
    std::printf("\n");
}

}  // namespace

int main(int argc, char **argv) {
    if (argc < 2) {
        std::cerr << "usage: eval_scale RECORDS [LIMIT]\n";
        return 2;
    }
    const NNUE::Network *net = NNUE::embedded();
    if (!net) {
        std::cerr << "no embedded net\n";
        return 1;
    }
    const long limit = argc > 2 ? std::atol(argv[2]) : -1;
    std::ifstream in(argv[1], std::ios::binary);
    Packed::Record r;
    Stats stats[2];  // classic, nnue
    long n = 0;
    while ((limit < 0 || n < limit) && in.read(reinterpret_cast<char *>(r.data()), r.size())) {
        const Packed::Decoded d = Packed::decode(r);
        BitBoard b;
        if (!b.setFromFEN(d.fen)) return 1;
        const int score = b.sideToMove() == WHITE ? d.scoreWhite : -d.scoreWhite;
        for (int e = 0; e < 2; e++) {
            BitBoard x = b;
            x.attachNet(e ? net : nullptr);
            auto eval = [&](const BitBoard &p) { return e ? p.evaluateNnue() : Eval::evaluate(p); };
            const int parent = eval(x);
            stats[e].absEval.push_back(std::abs(parent));
            if (std::abs(score) <= 1000) {
                stats[e].sxy += static_cast<double>(parent) * score;
                stats[e].sxx += static_cast<double>(parent) * parent;
            }
            for (const Move &m : x.generateLegalMoves()) {
                if (m.isCapture() || m.isPromotion()) continue;
                x.makeMove(m);
                if (!x.inCheck(x.sideToMove())) stats[e].swing.push_back(static_cast<double>(-eval(x) - parent));
                x.unmakeMove();
            }
        }
        n++;
    }
    std::printf("%ld positions\n", n);
    // The swing percentiles are of the absolute change; the margin shares
    // are of the mover's signed gain (what a pruning margin bets against).
    report("classic", stats[0]);
    report("nnue", stats[1]);
    return 0;
}
