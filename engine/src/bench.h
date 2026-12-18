#pragma once

// The fixed-position speed benchmark: what every later commit's search
// performance gets compared against. See docs/LOG.md for the baseline
// number and docs/DESIGN.md for why the position set is fixed rather than
// regenerated each run.
#include "nnue.h"
#include "search.h"

namespace Bench {
// Bench's own table size (MiB), fixed in every build.
constexpr int kHashMb = 64;

// `features` lets one binary compare a search feature on and off
// ("bench 5 -pvs"); the bench number in commit messages is always with
// everything on.
// The Eval option's net (nullptr = classic). The name printed is the
// embedded net's: the only one the engine can attach.
void run(int depth, const Search::Features &features = {}, const NNUE::Network *net = nullptr);
}
