// The NNUE training-data record (src/packed.h): round trip, point of view,
// and the sign of stored scores (DESIGN.md, Phase 4, "Training data").
#include <gtest/gtest.h>

#include <cstdint>
#include <string>
#include <vector>

#include "../src/bitboard.h"
#include "../src/packed.h"
#include "../src/search.h"
#include "../src/tt.h"

namespace {

void expectRoundTrip(const std::string &fen, int score, Packed::Result result) {
    BitBoard b;
    ASSERT_TRUE(b.setFromFEN(fen)) << fen;
    const Packed::Record r = Packed::encode(b, score, result);
    const Packed::Decoded d = Packed::decode(r);
    EXPECT_EQ(d.fen, b.toFEN());
    EXPECT_EQ(d.scoreWhite, score);
    EXPECT_EQ(d.result, result);
    // Decoding and encoding again gives the same bytes.
    BitBoard again;
    ASSERT_TRUE(again.setFromFEN(d.fen)) << d.fen;
    EXPECT_EQ(Packed::encode(again, d.scoreWhite, d.result), r) << fen;
}

TEST(Packed, SpecialPositionsRoundTrip) {
    expectRoundTrip("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1", 25, Packed::DRAW);
    // En passant, both sides to move.
    expectRoundTrip("rnbqkbnr/ppp1pppp/8/8/3pP3/8/PPPP1PPP/RNBQKBNR b KQkq e3 0 3", -40, Packed::BLACK_WIN);
    expectRoundTrip("rnbqkbnr/pppp1ppp/8/3Pp3/8/8/PPP1PPPP/RNBQKBNR w KQkq e6 0 3", 120, Packed::WHITE_WIN);
    // Partial castling rights, counters, extreme scores.
    expectRoundTrip("r3k2r/8/8/8/8/8/8/R3K2R w Kq - 37 112", 32767, Packed::WHITE_WIN);
    expectRoundTrip("r3k2r/8/8/8/8/8/8/R3K2R b Qk - 0 9999", -32767, Packed::BLACK_WIN);
    expectRoundTrip("8/8/4k3/8/8/4K3/8/8 b - - 99 60", 0, Packed::DRAW);
}

TEST(Packed, CountersAreCapped) {
    BitBoard b;
    ASSERT_TRUE(b.setFromFEN("8/8/4k3/8/8/4K3/8/8 w - - 300 70000"));
    const Packed::Decoded d = Packed::decode(Packed::encode(b, 0, Packed::DRAW));
    EXPECT_NE(d.fen.find(" 255 "), std::string::npos) << d.fen;  // halfmove: one byte
    EXPECT_EQ(d.fen.substr(d.fen.rfind(' ') + 1), "65535");
}

TEST(Packed, ScoreIsClampedToInt16) {
    BitBoard b;
    b.setStartPos();
    EXPECT_EQ(Packed::decode(Packed::encode(b, 100000, Packed::DRAW)).scoreWhite, 32767);
    EXPECT_EQ(Packed::decode(Packed::encode(b, -100000, Packed::DRAW)).scoreWhite, -32767);
}

// 10,000 positions from deterministic random playouts.
TEST(Packed, RandomPlayoutsRoundTrip) {
    uint64_t s = 12345;
    auto next = [&s]() {
        s ^= s << 13;
        s ^= s >> 7;
        s ^= s << 17;
        return s;
    };
    int positions = 0;
    while (positions < 10000) {
        BitBoard b;
        b.setStartPos();
        for (int ply = 0; ply < 200 && positions < 10000; ply++) {
            const std::vector<Move> moves = b.generateLegalMoves();
            if (moves.empty()) break;
            const int score = static_cast<int>(next() % 4001) - 2000;
            const auto result = static_cast<Packed::Result>(next() % 3);
            expectRoundTrip(b.toFEN(), score, result);
            if (HasFailure()) return;
            positions++;
            b.makeMove(moves[next() % moves.size()]);
        }
    }
}

TEST(Packed, WhiteScoreFlipsForBlack) {
    EXPECT_EQ(Packed::whiteScore(150, WHITE), 150);
    EXPECT_EQ(Packed::whiteScore(150, BLACK), -150);
    EXPECT_EQ(Packed::whiteScore(-80, BLACK), 80);
}

// The sign test: a queen up must be a large positive stored score for White
// and a large negative one for Black, whichever side is to move.
struct SignCase {
    const char *fen;
    int sign;  // +1: White is winning, -1: Black is
};

TEST(Packed, StoredScoreSignFollowsWhite) {
    const SignCase cases[] = {
        {"4k3/8/8/8/8/8/3Q4/4K3 w - - 0 1", +1},
        {"4k3/8/8/8/8/8/3Q4/4K3 b - - 0 1", +1},
        {"4k3/3q4/8/8/8/8/8/4K3 w - - 0 1", -1},
        {"4k3/3q4/8/8/8/8/8/4K3 b - - 0 1", -1},
    };
    Search::TranspositionTable tt(4);
    Search::History history;
    for (const SignCase &c : cases) {
        BitBoard b;
        ASSERT_TRUE(b.setFromFEN(c.fen));
        tt.clear();
        history.clear();
        const Search::SearchResult r = Search::searchNodes(b, 5000, 40000, tt, history);
        const Packed::Record rec = Packed::encode(b, Packed::whiteScore(r.score, b.sideToMove()), Packed::DRAW);
        const int stored = Packed::decode(rec).scoreWhite;
        EXPECT_GT(stored * c.sign, 500) << c.fen << " stored " << stored;
    }
}

TEST(Packed, SearchNodesStopsNearTheHardLimit) {
    BitBoard b;
    b.setStartPos();
    Search::TranspositionTable tt(4);
    Search::History history;
    const Search::SearchResult r = Search::searchNodes(b, 1000000, 20000, tt, history);
    EXPECT_TRUE(r.hasMove);
    EXPECT_LT(r.nodes, 20000u + 2048u);  // checked every 1024 nodes
}

}  // namespace
