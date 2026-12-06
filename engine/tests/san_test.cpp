// The non-UCI "san" command: standard algebraic notation from the engine's
// own move generation (DESIGN.md, Weeks 6-7).
#include <gtest/gtest.h>
#include <chrono>
#include <iostream>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>
#include "bitboard.h"
#include "uci.h"

namespace {

std::string san(const std::string &fen, const std::vector<std::string> &moves) {
    BitBoard b;
    EXPECT_TRUE(b.setFromFEN(fen)) << fen;
    return UCI::sanLine(b, moves);
}

const char *kStart = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1";

}  // namespace

TEST(San, OpeningMoves) {
    EXPECT_EQ(san(kStart, {"e2e4", "e7e5", "g1f3", "b8c6", "f1b5", "a7a6", "b5c6", "d7c6"}),
              "san e4 e5 Nf3 Nc6 Bb5 a6 Bxc6 dxc6");
    EXPECT_EQ(san(kStart, {}), "san");
}

TEST(San, CheckAndMate) {
    EXPECT_EQ(san(kStart, {"f2f3", "e7e5", "g2g4", "d8h4"}), "san f3 e5 g4 Qh4#");
    EXPECT_EQ(san(kStart, {"e2e4", "f7f6", "d1h5"}), "san e4 f6 Qh5+");
}

TEST(San, Castling) {
    EXPECT_EQ(san("r3k2r/8/8/8/8/8/8/R3K2R w KQkq - 0 1", {"e1g1", "e8c8"}), "san O-O O-O-O");
    EXPECT_EQ(san("5k2/8/8/8/8/8/8/4K2R w K - 0 1", {"e1g1"}), "san O-O+");  // the rook on f1 checks
}

TEST(San, Promotion) {
    EXPECT_EQ(san("4k3/P7/8/8/8/8/8/4K3 w - - 0 1", {"a7a8q"}), "san a8=Q+");
    EXPECT_EQ(san("4k3/P7/8/8/8/8/8/4K3 w - - 0 1", {"a7a8n"}), "san a8=N");
    EXPECT_EQ(san("1n2k3/P7/8/8/8/8/8/4K3 w - - 0 1", {"a7b8r"}), "san axb8=R+");
}

TEST(San, EnPassant) {
    EXPECT_EQ(san("rnbqkbnr/ppp1p1pp/8/3pPp2/8/8/PPPP1PPP/RNBQKBNR w KQkq f6 0 3", {"e5f6"}), "san exf6");
}

TEST(San, Disambiguation) {
    // By file: knights on b1 and f1 both reach d2.
    EXPECT_EQ(san("4k3/8/8/8/8/8/8/1N2KN2 w - - 0 1", {"b1d2"}), "san Nbd2");
    // By rank: rooks on a1 and a5 both reach a3.
    EXPECT_EQ(san("4k3/8/8/R7/8/8/8/R3K3 w - - 0 1", {"a1a3"}), "san R1a3");
    EXPECT_EQ(san("4k3/8/8/R7/8/8/8/R3K3 w - - 0 1", {"a5a3"}), "san R5a3");
    // Both: queens on a1, c1 and a3 all reach b2.
    EXPECT_EQ(san("4k3/8/8/8/8/Q7/8/Q1Q1K3 w - - 0 1", {"a1b2"}), "san Qa1b2");
    // Knights on b1 and f3 both reach d2; with the f3 knight pinned (bishop
    // e4, king g2) only b1 can go, so no disambiguation.
    EXPECT_EQ(san("4k3/8/8/8/8/5N2/6K1/1N6 w - - 0 1", {"b1d2"}), "san Nbd2");
    EXPECT_EQ(san("4k3/8/8/8/4b3/5N2/6K1/1N6 w - - 0 1", {"b1d2"}), "san Nd2");
}

TEST(San, StopsAtTheFirstIllegalMove) {
    EXPECT_EQ(san(kStart, {"e2e4", "e2e4", "e7e5"}), "san e4");
    EXPECT_EQ(san(kStart, {"zz"}), "san");
}

namespace {
class LockedBuf : public std::stringbuf {
public:
    std::string text() {
        std::lock_guard<std::recursive_mutex> g(mu_);
        return str();
    }

protected:
    int overflow(int c) override {
        std::lock_guard<std::recursive_mutex> g(mu_);
        return std::stringbuf::overflow(c);
    }
    std::streamsize xsputn(const char *s, std::streamsize n) override {
        std::lock_guard<std::recursive_mutex> g(mu_);
        return std::stringbuf::xsputn(s, n);
    }

private:
    std::recursive_mutex mu_;  // xsputn may call overflow
};
}  // namespace

// Like legalmoves: answered on the UCI thread from the board the search
// started from, while the search runs.
TEST(San, AnswersDuringASearch) {
    LockedBuf buf;
    std::streambuf *old = std::cout.rdbuf(&buf);
    UCI::init();
    UCI::handle("ucinewgame");
    UCI::handle("position startpos moves e2e4 e7e5");
    UCI::handle("go infinite");
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    auto t0 = std::chrono::steady_clock::now();
    UCI::handle("san g1f3 b8c6 f1b5 a7a6");
    const long long us = std::chrono::duration_cast<std::chrono::microseconds>(
                             std::chrono::steady_clock::now() - t0).count();
    const std::string during = buf.text();
    UCI::handle("stop");
    std::cout.rdbuf(old);
    EXPECT_NE(during.find("san Nf3 Nc6 Bb5 a6\n"), std::string::npos) << during.substr(0, 300);
    EXPECT_EQ(during.find("bestmove"), std::string::npos) << "the search had already finished";
    EXPECT_LT(us, 50000);
    std::printf("  san during a search: %lld us\n", us);
}
