#pragma once

// The fixed-position speed benchmark: what every later commit's search
// performance gets compared against. See docs/LOG.md for the baseline
// number and docs/DESIGN.md for why the position set is fixed rather than
// regenerated each run.
namespace Bench {
void run(int depth);
}
