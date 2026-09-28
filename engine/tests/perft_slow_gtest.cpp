// The Phase 1 acceptance depths (depth 6 start position, depth 5 the rest),
// ~1 min total -- deliberately a separate binary from PerftFast (in
// perft_gtest.cpp) so its CTest entries can be labeled "slow" and excluded
// from CI (ctest -LE slow) while still runnable locally (ctest -L slow).
#include <gtest/gtest.h>
#include "../src/board.h"
#include "../src/perft.h"
#include "perft_cases.h"

namespace {
class PerftSlow : public ::testing::TestWithParam<PerftCase> {};

TEST_P(PerftSlow, MatchesKnownNodeCount) {
    const PerftCase &c = GetParam();
    Board board;
    ASSERT_TRUE(board.setFromFEN(c.fen));
    EXPECT_EQ(perft(board, c.depth), c.expected);
}

INSTANTIATE_TEST_SUITE_P(StandardPositions, PerftSlow, ::testing::ValuesIn(kPerftSlowCases),
                          [](const ::testing::TestParamInfo<PerftCase> &info) {
                              return info.param.name;
                          });
}  // namespace
