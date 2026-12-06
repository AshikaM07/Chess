// The non-UCI "fromsan" command: SAN as written in a PGN, to UCI, from the
// engine's own move generation (DESIGN.md, Weeks 8-9).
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
std::string fromSan(const std::string &fen, const std::vector<std::string> &san) {
    BitBoard b;
    EXPECT_TRUE(b.setFromFEN(fen)) << fen;
    return UCI::fromSanLine(b, san);
}
const char *kStart = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1";
}  // namespace

TEST(FromSan, AGame) {
    EXPECT_EQ(fromSan(kStart, {"e4", "e5", "Nf3", "Nc6", "Bb5", "a6", "Bxc6", "dxc6", "O-O"}),
              "fromsan e2e4 e7e5 g1f3 b8c6 f1b5 a7a6 b5c6 d7c6 e1g1");
    EXPECT_EQ(fromSan(kStart, {}), "fromsan");
}

TEST(FromSan, AnnotationsAndCheckMarksAreIgnored) {
    EXPECT_EQ(fromSan(kStart, {"e4!", "f6?!", "Qh5+", "g6??"}), "fromsan e2e4 f7f6 d1h5 g7g6");
    EXPECT_EQ(fromSan(kStart, {"f3", "e5", "g4", "Qh4#"}), "fromsan f2f3 e7e5 g2g4 d8h4");
}

TEST(FromSan, LenientForms) {
    // 0-0 for O-O, promotion without "=", lower-case promotion piece.
    EXPECT_EQ(fromSan("r3k2r/8/8/8/8/8/8/R3K2R w KQkq - 0 1", {"0-0", "0-0-0"}), "fromsan e1g1 e8c8");
    EXPECT_EQ(fromSan("4k3/P7/8/8/8/8/8/4K3 w - - 0 1", {"a8Q"}), "fromsan a7a8q");
    EXPECT_EQ(fromSan("4k3/P7/8/8/8/8/8/4K3 w - - 0 1", {"a8=n"}), "fromsan a7a8n");
    // Over-specified, and a capture written without "x".
    EXPECT_EQ(fromSan(kStart, {"Ngf3"}), "fromsan g1f3");
    EXPECT_EQ(fromSan(kStart, {"Ng1f3"}), "fromsan g1f3");
    EXPECT_EQ(fromSan("rnbqkbnr/ppp1pppp/8/3p4/4P3/8/PPPP1PPP/RNBQKBNR w KQkq d6 0 2", {"ed5"}), "fromsan e4d5");
    // En passant, also written with "e.p.".
    EXPECT_EQ(fromSan("rnbqkbnr/ppp1p1pp/8/3pPp2/8/8/PPPP1PPP/RNBQKBNR w KQkq f6 0 3", {"exf6e.p."}), "fromsan e5f6");
}

TEST(FromSan, ErrorsSayWhichMoveAndWhy) {
    EXPECT_EQ(fromSan(kStart, {"e4", "e5", "Nf9"}), "fromsan e2e4 e7e5 error 3 illegal Nf9");
    EXPECT_EQ(fromSan(kStart, {"e5"}), "fromsan error 1 illegal e5");
    // Knights on b1 and f1 both reach d2: "Nd2" is ambiguous, "Nbd2" is not.
    EXPECT_EQ(fromSan("4k3/8/8/8/8/8/8/1N2KN2 w - - 0 1", {"Nd2"}), "fromsan error 1 ambiguous Nd2");
    EXPECT_EQ(fromSan("4k3/8/8/8/8/8/8/1N2KN2 w - - 0 1", {"Nbd2"}), "fromsan b1d2");
    // With the f-knight pinned, plain "Nd2" is the only reading.
    EXPECT_EQ(fromSan("4k3/8/8/8/4b3/5N2/6K1/1N6 w - - 0 1", {"Nd2"}), "fromsan b1d2");
}

TEST(FromSan, RoundTripsTheEnginesOwnSan) {
    BitBoard b;
    ASSERT_TRUE(b.setFromFEN(kStart));
    const std::vector<std::string> uci = {"e2e4", "c7c5", "g1f3", "d7d6", "d2d4", "c5d4", "f3d4", "g8f6", "b1c3", "a7a6"};
    std::istringstream san(UCI::sanLine(b, uci).substr(4));
    std::vector<std::string> moves;
    for (std::string m; san >> m;) moves.push_back(m);
    std::string want = "fromsan";
    for (const auto &u : uci) want += " " + u;
    EXPECT_EQ(UCI::fromSanLine(b, moves), want);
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

TEST(FromSan, AnswersDuringASearch) {
    LockedBuf buf;
    std::streambuf *old = std::cout.rdbuf(&buf);
    UCI::init();
    UCI::handle("ucinewgame");
    UCI::handle("position startpos moves e2e4 e7e5");
    UCI::handle("go infinite");
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    UCI::handle("fromsan Nf3 Nc6 Bb5");
    const std::string during = buf.text();
    UCI::handle("stop");
    std::cout.rdbuf(old);
    EXPECT_NE(during.find("fromsan g1f3 b8c6 f1b5\n"), std::string::npos) << during.substr(0, 300);
    EXPECT_EQ(during.find("bestmove"), std::string::npos);
}
