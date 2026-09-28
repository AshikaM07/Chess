// Week 2: FEN in/out. Round-trip stability across varied positions (incl.
// en passant and partial castling rights), plus malformed input handling.
#include <gtest/gtest.h>
#include "../src/board.h"

namespace {
// 20 syntactically varied FENs: the 6 standard perft positions, an empty
// board, every subset of castling rights, en passant on both files it can
// occur on and both sides to move, and varied halfmove/fullmove counters.
// Legality of the position isn't the point here -- only that parsing and
// printing round-trip -- so several are placements a real game can't reach.
const char *kFens[] = {
    "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1",
    "r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1",
    "8/2p5/3p4/KP5r/1R3p1k/8/4P1P1/8 w - - 0 1",
    "r3k2r/Pppp1ppp/1b3nbN/nP6/BBP1P3/q4N2/Pp1P2PP/R2Q1RK1 w kq - 0 1",
    "rnbq1k1r/pp1Pbppp/2p5/8/2B5/8/PPP1NnPP/RNBQK2R w KQ - 1 8",
    "r4rk1/1pp1qppp/p1np1n2/2b1p1B1/2B1P1b1/P1NP1N2/1PP1QPPP/R4RK1 w - - 0 10",
    "8/8/8/8/8/8/8/8 w - - 0 1",
    "4k3/8/8/K2pP2r/8/8/8/8 w - d6 0 1",
    "4k3/8/8/8/8/6n1/8/4K2R b K - 0 1",
    "r3k2r/8/8/8/8/8/8/R3K2R w K - 0 1",
    "r3k2r/8/8/8/8/8/8/R3K2R w Q - 0 1",
    "r3k2r/8/8/8/8/8/8/R3K2R b k - 0 1",
    "r3k2r/8/8/8/8/8/8/R3K2R b q - 0 1",
    "r3k2r/8/8/8/8/8/8/R3K2R w - - 0 1",
    "8/8/8/8/pP6/8/8/4K2k b - a3 0 1",
    "4K2k/8/8/Pp6/8/8/8/8 b - a6 0 1",
    "7k/8/8/8/6Pp/8/8/K7 b - g3 0 1",
    "7k/8/8/6pP/8/8/8/K7 w - g6 0 1",
    "4k3/8/8/8/8/8/8/4K3 w - - 55 30",
    "4k3/8/8/8/8/8/8/4K3 b - - 0 200",
};
}  // namespace

TEST(FenRoundTrip, ParsePrintParseIsStable) {
    for (const char *fen : kFens) {
        SCOPED_TRACE(fen);
        Board board;
        ASSERT_TRUE(board.setFromFEN(fen));
        std::string printed1 = board.toFEN();

        Board board2;
        ASSERT_TRUE(board2.setFromFEN(printed1));
        std::string printed2 = board2.toFEN();

        EXPECT_EQ(printed1, printed2);
        // These inputs are already in canonical form, so the first print
        // should match the input exactly, not just be stable on a 2nd parse.
        EXPECT_EQ(std::string(fen), printed1);
    }
}

TEST(FenMalformed, RejectedWithoutCorruptingExistingPosition) {
    const char *badFens[] = {
        "",
        "not a fen at all",
        "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq",  // missing ep field
        "8/8/8/8/8/8/8 w - - 0 1",                             // only 7 ranks
        "8/8/8/8/8/8/8/8/8 w - - 0 1",                         // 9 ranks
        "xxxxxxxx/8/8/8/8/8/8/8 w - - 0 1",                    // invalid piece letters
        "45/8/8/8/8/8/8/8 w - - 0 1",                          // rank overflows past 8 files
        "8/8/8/8/8/8/8/8 x - - 0 1",                           // invalid side to move
        "8/8/8/8/8/8/8/8 w KQkqx - 0 1",                       // invalid castling char
        "8/8/8/8/8/8/8/8 w - z9 0 1",                          // invalid en passant square
        "8/8/8/8/8/8/8/8 w - a4 0 1",                          // ep square on wrong rank
    };

    for (const char *fen : badFens) {
        SCOPED_TRACE(fen);
        Board board;  // fresh board, known-good start position
        std::string before = board.toFEN();

        EXPECT_FALSE(board.setFromFEN(fen));
        EXPECT_EQ(board.toFEN(), before) << "a rejected FEN must leave the board untouched";
    }
}
