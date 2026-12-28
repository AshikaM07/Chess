// The human-move extractor's reader, filters and records (tools/human_pgn.h;
// DESIGN.md, Phase 5). The resume-after-kill check runs the tool itself:
// tools/human/test_extract.py.
#include <gtest/gtest.h>

#include <sstream>
#include <string>
#include <vector>

#include "../src/packed.h"
#include "human_pgn.h"

namespace {

// A blitz game in Lichess's export format. Covers en passant (3. exf6),
// a promotion with capture (5. gxh8=Q), castling both ways (7... O-O-O,
// 8. O-O). 16 plies: with the first 10 skipped, 6 records.
std::string headers(const std::string &extra = "", const std::string &event = "Rated Blitz game",
                    const std::string &white = "1290", const std::string &black = "1340",
                    const std::string &tc = "180+2", const std::string &term = "Normal",
                    const std::string &id = "abcdefgh") {
    return "[Event \"" + event + "\"]\n[Site \"https://lichess.org/" + id +
           "\"]\n[Date \"2026.10.01\"]\n[White \"a\"]\n[Black \"b\"]\n[Result \"1-0\"]\n[WhiteElo \"" + white +
           "\"]\n[BlackElo \"" + black + "\"]\n[TimeControl \"" + tc + "\"]\n[Termination \"" + term + "\"]\n" + extra;
}

const char *kMoves =
    "1. e4 { [%clk 0:03:00] } 1... d5 { [%clk 0:03:00] } 2. e5 { [%clk 0:02:58] } 2... f5 { [%clk 0:02:59] } "
    "3. exf6 { [%clk 0:02:55] } 3... Nc6 { [%clk 0:02:57] } 4. fxg7 { [%clk 0:02:50] } 4... Nf6 { [%clk 0:02:50] } "
    "5. gxh8=Q { [%clk 0:02:45] } 5... Bg4 { [%clk 0:02:40] } 6. Nf3 { [%clk 0:02:30] } 6... Qd7 { [%clk 0:02:35] } "
    "7. Be2 { [%clk 0:02:31] } 7... O-O-O { [%clk 0:02:20] } 8. O-O { [%clk 0:00:09.6] } 8... e5 { [%clk 0:02:21] } "
    "1-0";

std::string game(const std::string &h = headers(), const std::string &moves = kMoves) {
    return h + "\n" + moves + "\n\n";
}

Human::Game read1(const std::string &pgn) {
    std::istringstream in(pgn);
    Human::Reader r(in);
    Human::Game g;
    EXPECT_TRUE(r.next(g));
    return g;
}

Human::Reason headerReason(const std::string &h) {
    Human::HeaderInfo info;
    return Human::checkHeaders(read1(game(h)).headers, Human::Filter{}, info);
}

int get16(const Human::Record &r, int at) { return r[at] | r[at + 1] << 8; }

TEST(HumanPgn, ParsesClocks) {
    EXPECT_EQ(Human::parseClock("0:02:59"), 179);
    EXPECT_EQ(Human::parseClock("1:00:00"), 3600);
    EXPECT_EQ(Human::parseClock("0:00:09.4"), 9);
    EXPECT_EQ(Human::parseClock("0:61:00"), -1);
    EXPECT_EQ(Human::parseClock("bad"), -1);
}

TEST(HumanPgn, HeaderFilters) {
    using R = Human::Reason;
    EXPECT_EQ(headerReason(headers()), R::OK);
    EXPECT_EQ(headerReason(headers("", "Rated Rapid game")), R::OK);
    EXPECT_EQ(headerReason(headers("", "Rated Blitz tournament https://lichess.org/tournament/x")), R::OK);
    EXPECT_EQ(headerReason(headers("", "Rated Bullet game")), R::NOT_BLITZ_OR_RAPID);
    EXPECT_EQ(headerReason(headers("", "Casual Blitz game")), R::NOT_BLITZ_OR_RAPID);
    EXPECT_EQ(headerReason(headers("", "Rated Classical game")), R::NOT_BLITZ_OR_RAPID);
    EXPECT_EQ(headerReason(headers("[BlackTitle \"BOT\"]\n")), R::BOT);
    EXPECT_EQ(headerReason(headers("", "Rated Blitz game", "1290", "1340", "180+2", "Abandoned")), R::TERMINATION);
    EXPECT_EQ(headerReason(headers("", "Rated Blitz game", "1290", "1340", "180+2", "Rules infraction")),
              R::TERMINATION);
    EXPECT_EQ(headerReason(headers("", "Rated Blitz game", "1290", "1340", "180+2", "Time forfeit")), R::OK);
    EXPECT_EQ(headerReason(headers("", "Rated Blitz game", "1290", "1340", "-")), R::TIME_CONTROL);
    EXPECT_EQ(headerReason(headers("", "Rated Blitz game", "1290", "1340", "0+5")), R::TIME_CONTROL);
    EXPECT_EQ(headerReason(headers("[Variant \"Chess960\"]\n")), R::NOT_STANDARD);
    EXPECT_EQ(headerReason(headers("[SetUp \"1\"]\n")), R::NOT_STANDARD);
    // Bands: both within +-50 of one centre.
    EXPECT_EQ(headerReason(headers("", "Rated Blitz game", "1250", "1350")), R::OK);
    EXPECT_EQ(headerReason(headers("", "Rated Blitz game", "1249", "1300")), R::BAND);
    EXPECT_EQ(headerReason(headers("", "Rated Blitz game", "1290", "1360")), R::BAND);
    EXPECT_EQ(headerReason(headers("", "Rated Blitz game", "1100", "1300")), R::BAND);
    EXPECT_EQ(headerReason(headers("", "Rated Blitz game", "2000", "2000")), R::BAND);
    EXPECT_EQ(headerReason(headers("", "Rated Blitz game", "?", "1300")), R::BAND);
    EXPECT_EQ(headerReason(headers("", "Rated Blitz game", "1290", "1340", "180+2", "Normal", "short")), R::NO_ID);

    Human::HeaderInfo info;
    ASSERT_EQ(Human::checkHeaders(read1(game(headers("", "Rated Rapid game", "1890", "1910", "600+5",
                                                     "Time forfeit"))).headers,
                                  Human::Filter{}, info),
              R::OK);
    EXPECT_EQ(info.band, 4);
    EXPECT_EQ(info.base, 600);
    EXPECT_EQ(info.inc, 5);
    EXPECT_TRUE(info.rapid);
    EXPECT_TRUE(info.timeForfeit);
}

TEST(HumanPgn, RecordsAfterTheSkippedPlies) {
    const Human::Game g = read1(game());
    Human::HeaderInfo info;
    ASSERT_EQ(Human::checkHeaders(g.headers, Human::Filter{}, info), Human::Reason::OK);
    std::vector<Human::Record> recs;
    ASSERT_EQ(Human::extractGame(g, info, Human::Filter{}, recs), Human::Reason::OK);
    ASSERT_EQ(recs.size(), 6u);  // plies 11-16

    // Ply 11: 6. Nf3, White to move, after 5... Bg4.
    const Human::Record &r = recs[0];
    Packed::Record board;
    std::copy(r.begin(), r.begin() + 32, board.begin());
    const Packed::Decoded d = Packed::decode(board);
    EXPECT_EQ(d.fen, "r2qkb1Q/ppp1p2p/2n2n2/3p4/6b1/8/PPPP1PPP/RNBQKBNR w KQq - 1 6");
    EXPECT_EQ(d.result, Packed::WHITE_WIN);
    EXPECT_EQ(get16(r, 32), 6 | 21 << 6);  // g1f3, no promotion
    EXPECT_EQ(get16(r, 34), 1290);         // the mover (White)
    EXPECT_EQ(get16(r, 36), 1340);
    EXPECT_EQ(get16(r, 38), 165);  // White's clock after 5. gxh8=Q
    EXPECT_EQ(get16(r, 40), 160);  // Black's after 5... Bg4
    EXPECT_EQ(get16(r, 42), 165 - 150 + 2);
    EXPECT_EQ(get16(r, 44), 180);
    EXPECT_EQ(get16(r, 46), 2);
    EXPECT_EQ(r[48], 1);  // band 1300
    EXPECT_EQ(r[49], 0);  // blitz, not on time
    EXPECT_EQ(get16(r, 50), 11);
    EXPECT_EQ(std::string(r.begin() + 52, r.begin() + 60), "abcdefgh");
    for (int i = 60; i < 64; i++) EXPECT_EQ(r[i], 0);

    // Ply 12: Black moves; the mover's rating and clocks swap.
    EXPECT_EQ(get16(recs[1], 34), 1340);
    EXPECT_EQ(get16(recs[1], 38), 160);
    EXPECT_EQ(get16(recs[1], 40), 150);
    // Ply 14: 7... O-O-O (e8c8); ply 15: 8. O-O (e1g1), clock 0:00:09.6 -> 9.
    EXPECT_EQ(get16(recs[3], 32), 60 | 58 << 6);
    EXPECT_EQ(get16(recs[4], 32), 4 | 6 << 6);
    EXPECT_EQ(get16(recs[4], 42), 151 - 9 + 2);
    EXPECT_EQ(get16(recs[5], 38), 140);  // Black before 8... e5
    EXPECT_EQ(get16(recs[5], 40), 9);
}

TEST(HumanPgn, PromotionEnPassantAndFirstMoves) {
    Human::Filter all;
    all.skipPlies = 0;
    const Human::Game g = read1(game());
    Human::HeaderInfo info;
    ASSERT_EQ(Human::checkHeaders(g.headers, all, info), Human::Reason::OK);
    std::vector<Human::Record> recs;
    ASSERT_EQ(Human::extractGame(g, info, all, recs), Human::Reason::OK);
    ASSERT_EQ(recs.size(), 16u);
    EXPECT_EQ(get16(recs[0], 38), 180);  // first move: the base time
    EXPECT_EQ(get16(recs[0], 40), 180);
    EXPECT_EQ(get16(recs[0], 42), 2);    // 180 - 180 + 2
    EXPECT_EQ(get16(recs[4], 32), 36 | 45 << 6);            // 3. exf6 en passant: e5f6
    EXPECT_EQ(get16(recs[8], 32), 54 | 63 << 6 | 4 << 12);  // 5. gxh8=Q: g7h8, queen
}

TEST(HumanPgn, RejectsMissingClocksAndBadMoves) {
    Human::HeaderInfo info;
    std::vector<Human::Record> recs;
    std::string noClock = kMoves;
    noClock.replace(noClock.find(" { [%clk 0:02:30] }"), 19, "");
    Human::Game g = read1(game(headers(), noClock));
    ASSERT_EQ(Human::checkHeaders(g.headers, Human::Filter{}, info), Human::Reason::OK);
    EXPECT_EQ(Human::extractGame(g, info, Human::Filter{}, recs), Human::Reason::NO_CLOCK);

    std::string illegal = kMoves;
    illegal.replace(illegal.find("6. Nf3"), 6, "6. Nf5");
    g = read1(game(headers(), illegal));
    EXPECT_EQ(Human::extractGame(g, info, Human::Filter{}, recs), Human::Reason::BAD_MOVE);
    EXPECT_TRUE(recs.empty());
}

TEST(HumanPgn, ReaderSplitsGamesAndDropsATruncatedLastOne) {
    const std::string g1 = game(headers("", "Rated Blitz game", "1290", "1340", "180+2", "Normal", "aaaaaaaa"));
    const std::string g2 = game(headers("", "Rated Blitz game", "1290", "1340", "180+2", "Normal", "bbbbbbbb"));
    const std::string g3 = game(headers("", "Rated Blitz game", "1290", "1340", "180+2", "Normal", "cccccccc"));
    const std::string cut = g3.substr(0, g3.size() - 20);  // mid move text, no result
    std::istringstream in(g1 + g2 + cut);
    Human::Reader r(in);
    Human::Game a, b, c;
    ASSERT_TRUE(r.next(a));
    ASSERT_TRUE(r.next(b));
    EXPECT_FALSE(r.next(c));
    EXPECT_EQ(a.headers.at("Site"), "https://lichess.org/aaaaaaaa");
    EXPECT_EQ(b.headers.at("Site"), "https://lichess.org/bbbbbbbb");
    EXPECT_EQ(a.startOffset, 0u);
    EXPECT_EQ(a.endOffset, g1.size());
    EXPECT_EQ(b.startOffset, g1.size());
    EXPECT_EQ(r.offset(), g1.size() + g2.size());  // the cut game isn't counted

    // Starting at a saved offset reads the same next game.
    std::istringstream rest((g1 + g2 + g3).substr(g1.size()));
    Human::Reader r2(rest, g1.size());
    Human::Game b2;
    ASSERT_TRUE(r2.next(b2));
    EXPECT_EQ(b2.headers, b.headers);
    EXPECT_EQ(b2.movetext, b.movetext);
    EXPECT_EQ(b2.startOffset, b.startOffset);

    // Windows line endings read the same.
    std::string crlf;
    for (char ch : g1) {
        if (ch == '\n') crlf += '\r';
        crlf += ch;
    }
    std::istringstream in3(crlf);
    Human::Reader r3(in3);
    Human::Game a3;
    ASSERT_TRUE(r3.next(a3));
    EXPECT_EQ(a3.headers, a.headers);
    EXPECT_EQ(r3.offset(), crlf.size());
}

}  // namespace
