// Bitboard version of PerftSlow (perft_slow_gtest.cpp): the acceptance
// depths, same cases, same expected counts. Own binary, same "slow" label
// reasoning as perft_slow_gtest.cpp.
#include <gtest/gtest.h>
#include "../src/bitboard.h"
#include "../src/perft.h"
#include "perft_cases.h"

namespace {
class BitBoardPerftSlow : public ::testing::TestWithParam<PerftCase> {};

TEST_P(BitBoardPerftSlow, MatchesKnownNodeCount) {
    const PerftCase &c = GetParam();
    BitBoard board;
    ASSERT_TRUE(board.setFromFEN(c.fen));
    EXPECT_EQ(perft(board, c.depth), c.expected);
}

INSTANTIATE_TEST_SUITE_P(StandardPositions, BitBoardPerftSlow, ::testing::ValuesIn(kPerftSlowCases),
                          [](const ::testing::TestParamInfo<PerftCase> &info) {
                              return info.param.name;
                          });
}  // namespace
