// Week 6: the bitboard board must produce identical perft counts to the
// mailbox array version -- same cases, same known-correct values, just
// BitBoard instead of Board. Fast depths (1, 3); acceptance depths are
// BitBoardPerftSlow in bitboard_perft_slow_gtest.cpp.
#include <gtest/gtest.h>
#include "../src/bitboard.h"
#include "../src/perft.h"
#include "perft_cases.h"

namespace {
class BitBoardPerftFast : public ::testing::TestWithParam<PerftCase> {};

TEST_P(BitBoardPerftFast, MatchesKnownNodeCount) {
    const PerftCase &c = GetParam();
    BitBoard board;
    ASSERT_TRUE(board.setFromFEN(c.fen));
    EXPECT_EQ(perft(board, c.depth), c.expected);
}

INSTANTIATE_TEST_SUITE_P(StandardPositions, BitBoardPerftFast, ::testing::ValuesIn(kPerftFastCases),
                          [](const ::testing::TestParamInfo<PerftCase> &info) {
                              return info.param.name;
                          });
}  // namespace
