// Perft as real GoogleTest cases (not just the perft_test.exe benchmark
// harness): depth 1 and 3 for all 6 standard positions, fast enough to run
// on every push. The acceptance depths (6/5, ~1 min total) are the
// PerftSlow suite in perft_slow_gtest.cpp instead.
#include <gtest/gtest.h>
#include "../src/board.h"
#include "../src/perft.h"
#include "perft_cases.h"

namespace {
class PerftFast : public ::testing::TestWithParam<PerftCase> {};

TEST_P(PerftFast, MatchesKnownNodeCount) {
    const PerftCase &c = GetParam();
    Board board;
    ASSERT_TRUE(board.setFromFEN(c.fen));
    EXPECT_EQ(perft(board, c.depth), c.expected);
}

INSTANTIATE_TEST_SUITE_P(StandardPositions, PerftFast, ::testing::ValuesIn(kPerftFastCases),
                          [](const ::testing::TestParamInfo<PerftCase> &info) {
                              return info.param.name;
                          });
}  // namespace
