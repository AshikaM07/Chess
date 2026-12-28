// The human-move extractor's reader, filters and records (tools/human_pgn.h;
// DESIGN.md, Phase 5). The resume-after-kill check runs the tool itself:
// tools/human/test_extract.py.
#include <gtest/gtest.h>

#include <sstream>
#include <string>
#include <vector>

#include "../src/packed.h"
#include "human_pgn.h"
#include "human_prep.h"

#include <algorithm>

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

// ---- human_prep: the model's input, from the side to move's view ----

TEST(HumanPrep, PolicyIndexMirrorsForBlackAndCodesUnderpromotions) {
    EXPECT_EQ(Human::policyIndex(12, 28, 0, false), 12 * 64 + 28);  // e2e4
    EXPECT_EQ(Human::policyIndex(52, 36, 0, true), 12 * 64 + 28);   // e7e5 is e2e4 mirrored
    EXPECT_EQ(Human::policyIndex(54, 63, 4, false), 54 * 64 + 63);  // g7h8=Q: a plain from-to
    EXPECT_EQ(Human::policyIndex(54, 63, 1, false), 4096 + (6 * 3 + 2) * 3 + 0);  // g7h8=N
    EXPECT_EQ(Human::policyIndex(9, 0, 3, true), 4096 + (1 * 3 + 0) * 3 + 2);    // b2a1=R by Black
    EXPECT_LT(Human::policyIndex(7 * 8 + 7 - 8, 63, 3, false), Human::kPolicySize);
}

TEST(HumanPrep, BoardsMovesAndLegalListsFromTheMoversView) {
    Human::Filter all;
    all.skipPlies = 0;
    const Human::Game g = read1(game());
    Human::HeaderInfo info;
    ASSERT_EQ(Human::checkHeaders(g.headers, all, info), Human::Reason::OK);
    std::vector<Human::Record> recs;
    ASSERT_EQ(Human::extractGame(g, info, all, recs), Human::Reason::OK);
    std::vector<std::string> seen;
    std::vector<Human::PrepRecord> prep(recs.size());
    std::vector<std::vector<uint16_t>> legal(recs.size());
    for (size_t i = 0; i < recs.size(); i++) ASSERT_TRUE(Human::prepare(recs[i], seen, prep[i], legal[i])) << i;
    auto g16 = [](const Human::PrepRecord &r, int at) { return r[at] | r[at + 1] << 8; };

    // The start: White's view is the board itself.
    const Human::PrepRecord &s = prep[0];
    EXPECT_EQ(s[0], 4);    // own rook a1
    EXPECT_EQ(s[4], 6);    // own king e1
    EXPECT_EQ(s[12], 1);   // own pawn e2
    EXPECT_EQ(s[60], 12);  // the opponent's king e8
    EXPECT_EQ(s[64], 15);
    EXPECT_EQ(s[85], 20);
    EXPECT_EQ(legal[0].size(), 20u);
    EXPECT_EQ(g16(s, 68), 12 * 64 + 28);  // 1. e4
    EXPECT_EQ(s[84] & 4, 0);
    EXPECT_EQ(g16(s, 70), 1290);
    EXPECT_EQ(g16(s, 74), 180);
    EXPECT_EQ(std::string(s.begin() + 88, s.end()), "abcdefgh");

    // After 1. e4, Black to move: mirrored, colours swapped.
    const Human::PrepRecord &b = prep[1];
    EXPECT_EQ(b[84] & 4, 4);
    EXPECT_EQ(b[4], 6);    // Black's king (e8) is the mover's king on "e1"
    EXPECT_EQ(b[36], 7);   // White's e4 pawn, mirrored to e5, is the opponent's
    EXPECT_EQ(b[12], 1);   // Black's e7 pawn is the mover's "e2" pawn
    EXPECT_EQ(g16(b, 68), 11 * 64 + 27);  // 1... d5 = d7d5 mirrored to d2d4
    EXPECT_EQ(g16(b, 70), 1340);

    // Every played move is in its own legal list; no list repeats a move.
    for (size_t i = 0; i < recs.size(); i++) {
        std::vector<uint16_t> l = legal[i];
        EXPECT_NE(std::find(l.begin(), l.end(), g16(prep[i], 68)), l.end()) << i;
        std::sort(l.begin(), l.end());
        EXPECT_EQ(std::adjacent_find(l.begin(), l.end()), l.end()) << i;
        EXPECT_EQ(prep[i][85], legal[i].size());
    }
    // 3. exf6 en passant (ply 5, White): f-file target.
    EXPECT_EQ(prep[4][65], 6);
    // 5. gxh8=Q (ply 9): g7h8 as a plain from-to.
    EXPECT_EQ(g16(prep[8], 68), 54 * 64 + 63);
    // 7... O-O-O (ply 14, Black): e8c8 mirrored to e1c1.
    EXPECT_EQ(g16(prep[13], 68), 4 * 64 + 2);
    for (const auto &p : prep) EXPECT_EQ(p[66], 0);  // nothing repeats in this game
}

TEST(HumanPrep, RepetitionFlag) {
    Human::Filter all;
    all.skipPlies = 0;
    const std::string moves =
        "1. Nf3 { [%clk 0:03:00] } 1... Nf6 { [%clk 0:03:00] } 2. Ng1 { [%clk 0:02:58] } 2... Ng8 { [%clk 0:02:59] } "
        "3. Nf3 { [%clk 0:02:55] } 3... e5 { [%clk 0:02:57] } 1-0";
    const Human::Game g = read1(game(headers(), moves));
    Human::HeaderInfo info;
    ASSERT_EQ(Human::checkHeaders(g.headers, all, info), Human::Reason::OK);
    std::vector<Human::Record> recs;
    ASSERT_EQ(Human::extractGame(g, info, all, recs), Human::Reason::OK);
    ASSERT_EQ(recs.size(), 6u);
    std::vector<std::string> seen;
    std::vector<int> rep;
    for (const auto &r : recs) {
        Human::PrepRecord p;
        std::vector<uint16_t> l;
        ASSERT_TRUE(Human::prepare(r, seen, p, l));
        rep.push_back(p[66]);
    }
    // Before 3. Nf3 the start position is back; before 3... e5, the one after 1. Nf3.
    EXPECT_EQ(rep, (std::vector<int>{0, 0, 0, 0, 1, 1}));
}
