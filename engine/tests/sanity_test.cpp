#include <gtest/gtest.h>
#include "../src/board.h"

TEST(Board, StartPositionSideToMoveIsWhite) {
    Board board;
    EXPECT_EQ(board.sideToMove(), WHITE);
}

TEST(Board, StartPositionRoundTripsThroughFEN) {
    Board board;
    EXPECT_EQ(board.toFEN(), "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1");
}
