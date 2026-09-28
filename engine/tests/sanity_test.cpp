#include <gtest/gtest.h>
#include <iostream>
#include <sstream>
#include "../src/board.h"

TEST(Board, StartPositionSideToMoveIsWhite) {
    Board board;
    EXPECT_EQ(board.sideToMove(), WHITE);
}

TEST(Board, StartPositionRoundTripsThroughFEN) {
    Board board;
    EXPECT_EQ(board.toFEN(), "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1");
}

namespace {
// print() writes straight to std::cout; redirect it to capture the text.
std::string capturePrint(const Board &board) {
    std::ostringstream captured;
    std::streambuf *old = std::cout.rdbuf(captured.rdbuf());
    board.print();
    std::cout.rdbuf(old);
    return captured.str();
}
}  // namespace

TEST(BoardPrint, EmptyBoardPrintsAllDots) {
    Board board;
    ASSERT_TRUE(board.setFromFEN("8/8/8/8/8/8/8/8 w - - 0 1"));
    std::string out = capturePrint(board);
    EXPECT_NE(out.find("8 . . . . . . . . \n"), std::string::npos);
    EXPECT_NE(out.find("1 . . . . . . . . \n"), std::string::npos);
    EXPECT_NE(out.find("  a b c d e f g h\n"), std::string::npos);
    EXPECT_NE(out.find("FEN: 8/8/8/8/8/8/8/8 w - - 0 1"), std::string::npos);
}

TEST(BoardPrint, StartPositionPrintsInitialSetup) {
    Board board;
    std::string out = capturePrint(board);
    EXPECT_NE(out.find("8 r n b q k b n r \n"), std::string::npos);
    EXPECT_NE(out.find("1 R N B Q K B N R \n"), std::string::npos);
    EXPECT_NE(out.find("FEN: rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1"),
              std::string::npos);
}
