// The non-UCI "legalmoves" command: the web app's only source of chess
// rules (DESIGN.md, "The board and the play page", Phase 3 Weeks 3-5).
#include <gtest/gtest.h>
#include <algorithm>
#include <chrono>
#include <iostream>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>
#include "bitboard.h"
#include "types.h"
#include "uci.h"

namespace {

BitBoard fromFen(const std::string &fen) {
    BitBoard b;
    EXPECT_TRUE(b.setFromFEN(fen)) << fen;
    return b;
}

// Applies UCI moves the way "position ... moves" does.
BitBoard play(BitBoard b, const std::vector<std::string> &moves) {
    for (const std::string &uci : moves) {
        bool found = false;
        for (const Move &m : b.generateLegalMoves()) {
            if (moveToUCI(m) == uci) {
                b.makeMove(m);
                found = true;
                break;
            }
        }
        EXPECT_TRUE(found) << "illegal move " << uci;
    }
    return b;
}

std::string field(const std::string &line, const std::string &key) {
    std::istringstream iss(line);
    for (std::string tok; iss >> tok;) {
        if (tok == key) {
            std::string v;
            iss >> v;
            return v;
        }
    }
    return "";
}

std::vector<std::string> movesOf(const std::string &line) {
    std::vector<std::string> out;
    std::istringstream iss(line.substr(line.find(" moves") + 6));
    for (std::string m; iss >> m;) out.push_back(m);
    return out;
}

const char *kStart = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1";

}  // namespace

TEST(LegalMoves, StartPosition) {
    const std::string line = UCI::legalMovesLine(fromFen(kStart));
    EXPECT_EQ(line.rfind("legalmoves status ongoing check no fen " + std::string(kStart) + " moves ", 0), 0u)
        << line;
    EXPECT_EQ(movesOf(line).size(), 20u);
}

TEST(LegalMoves, Checkmate) {
    BitBoard b = play(fromFen(kStart), {"f2f3", "e7e5", "g2g4", "d8h4"});
    const std::string line = UCI::legalMovesLine(b);
    EXPECT_EQ(field(line, "status"), "checkmate");
    EXPECT_EQ(field(line, "check"), "yes");
    EXPECT_TRUE(movesOf(line).empty());
}

TEST(LegalMoves, Stalemate) {
    const std::string line = UCI::legalMovesLine(fromFen("7k/5Q2/6K1/8/8/8/8/8 b - - 0 1"));
    EXPECT_EQ(field(line, "status"), "stalemate");
    EXPECT_EQ(field(line, "check"), "no");
    EXPECT_TRUE(movesOf(line).empty());
}

TEST(LegalMoves, CheckButNotMate) {
    const std::string line = UCI::legalMovesLine(play(fromFen(kStart), {"e2e4", "f7f6", "d1h5"}));
    EXPECT_EQ(field(line, "status"), "ongoing");
    EXPECT_EQ(field(line, "check"), "yes");
    EXPECT_EQ(movesOf(line), std::vector<std::string>{"g7g6"});
}

TEST(LegalMoves, InsufficientMaterial) {
    EXPECT_EQ(field(UCI::legalMovesLine(fromFen("8/8/4k3/8/8/4K3/8/8 w - - 0 1")), "status"), "insufficient");
    EXPECT_EQ(field(UCI::legalMovesLine(fromFen("8/8/4k3/8/8/4K3/8/5N2 w - - 0 1")), "status"), "insufficient");
    // Bishops on same-coloured squares (c1 and f8 are both dark).
    EXPECT_EQ(field(UCI::legalMovesLine(fromFen("5b2/8/4k3/8/8/4K3/8/2B5 w - - 0 1")), "status"), "insufficient");
    // Opposite colours, or two knights: not insufficient (mate is possible).
    EXPECT_EQ(field(UCI::legalMovesLine(fromFen("2b5/8/4k3/8/8/4K3/8/2B5 w - - 0 1")), "status"), "ongoing");
    EXPECT_EQ(field(UCI::legalMovesLine(fromFen("8/8/4k3/8/8/4K3/8/1N3N2 w - - 0 1")), "status"), "ongoing");
}

TEST(LegalMoves, FiftyMoveRule) {
    EXPECT_EQ(field(UCI::legalMovesLine(fromFen("8/8/4k3/8/8/4K3/8/R7 w - - 99 80")), "status"), "ongoing");
    EXPECT_EQ(field(UCI::legalMovesLine(fromFen("8/8/4k3/8/8/4K3/8/R7 w - - 100 80")), "status"), "fifty");
    // Mate on the 100th half-move still wins.
    const std::string mate = UCI::legalMovesLine(fromFen("R5k1/5ppp/8/8/8/8/8/6K1 b - - 100 80"));
    EXPECT_EQ(field(mate, "status"), "checkmate");
}

TEST(LegalMoves, ThreefoldRepetition) {
    const std::vector<std::string> shuffle = {"g1f3", "g8f6", "f3g1", "f6g8"};
    BitBoard b = play(fromFen(kStart), shuffle);  // start position, 2nd time
    EXPECT_EQ(b.repetitionCount(), 1);
    EXPECT_EQ(field(UCI::legalMovesLine(b), "status"), "ongoing");
    b = play(b, shuffle);  // 3rd time
    EXPECT_EQ(b.repetitionCount(), 2);
    const std::string line = UCI::legalMovesLine(b);
    EXPECT_EQ(field(line, "status"), "repetition");
    EXPECT_TRUE(movesOf(line).empty());
}

// After 1.e4 the hash carries the e3 square, but no black pawn can take on
// e3, so by the rules the position is the same when it recurs without it.
TEST(LegalMoves, RepetitionIgnoresAnEnPassantSquareThatCantBeUsed) {
    BitBoard b = play(fromFen(kStart), {"e2e4", "g8f6", "g1f3", "f6g8", "f3g1"});  // 2nd time
    EXPECT_EQ(b.repetitionCount(), 1);
    EXPECT_FALSE(b.isRepetition());  // the search's twofold check doesn't see it
    b = play(b, {"g8f6", "g1f3", "f6g8", "f3g1"});  // 3rd time
    EXPECT_EQ(field(UCI::legalMovesLine(b), "status"), "repetition");
}

// After ...d7d5 with a white pawn on e5, exd6 e.p. is legal: that position
// is different from the same placement later without the right.
TEST(LegalMoves, RepetitionCountsAUsableEnPassantSquare) {
    BitBoard b = play(fromFen("rnbqkbnr/pppppppp/8/4P3/8/8/PPPP1PPP/RNBQKBNR b KQkq - 0 1"), {"d7d5"});
    EXPECT_NE(std::string(UCI::legalMovesLine(b)).find(" e5d6"), std::string::npos);
    const std::vector<std::string> shuffle = {"g1f3", "g8f6", "f3g1", "f6g8"};
    b = play(b, shuffle);  // same placement, no e.p. right: 1st time
    EXPECT_EQ(b.repetitionCount(), 0);
    b = play(b, shuffle);
    EXPECT_EQ(b.repetitionCount(), 1);
    EXPECT_EQ(field(UCI::legalMovesLine(b), "status"), "ongoing");
    b = play(b, shuffle);
    EXPECT_EQ(field(UCI::legalMovesLine(b), "status"), "repetition");
}

TEST(LegalMoves, PromotionsAreListedWithTheirPiece) {
    const std::vector<std::string> moves = movesOf(UCI::legalMovesLine(fromFen("4k3/P7/8/8/8/8/8/4K3 w - - 0 1")));
    for (const char *m : {"a7a8q", "a7a8r", "a7a8b", "a7a8n"}) {
        EXPECT_NE(std::find(moves.begin(), moves.end(), m), moves.end()) << m;
    }
}

namespace {
// std::cout replacement for the mid-search test: the search thread writes
// "info" lines while the test reads, so every access takes a lock.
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

// The handler answers while a search runs: "legalmoves" is handled on the
// UCI thread, and it reads the board the search was started from, not the
// search's own copy. The answer must be complete when handle() returns,
// with no bestmove yet (the search is still going).
TEST(LegalMoves, AnswersDuringASearch) {
    LockedBuf buf;
    std::streambuf *old = std::cout.rdbuf(&buf);
    UCI::init();
    UCI::handle("ucinewgame");
    UCI::handle("position startpos moves e2e4 e7e5");
    UCI::handle("go infinite");
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    auto t0 = std::chrono::steady_clock::now();
    UCI::handle("legalmoves");
    const long long us = std::chrono::duration_cast<std::chrono::microseconds>(
                             std::chrono::steady_clock::now() - t0).count();
    const std::string during = buf.text();
    UCI::handle("stop");
    std::cout.rdbuf(old);

    const size_t at = during.find("legalmoves status ongoing check no fen "
                                  "rnbqkbnr/pppp1ppp/8/4p3/4P3/8/PPPP1PPP/RNBQKBNR w KQkq e6 0 2 moves ");
    ASSERT_NE(at, std::string::npos) << during.substr(0, 400);
    EXPECT_EQ(during.find("bestmove"), std::string::npos) << "the search had already finished";
    EXPECT_NE(buf.text().find("bestmove"), std::string::npos);
    EXPECT_LT(us, 50000) << "legalmoves took " << us << " us during a search";
    std::printf("  legalmoves during a search: %lld us\n", us);
}
