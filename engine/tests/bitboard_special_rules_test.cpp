// BitBoard versions of special_rules_test.cpp's scenarios, plus the
// promotion-capture case -- all three are exactly the "common bugs" Week 8
// flags, and BitBoard just got an entirely new pin/check-mask legality
// algorithm (replacing make/unmake+inCheck), so these need their own
// verification against it, not just against Board's.
#include <gtest/gtest.h>
#include <algorithm>
#include "../src/bitboard.h"

namespace {
Move findMove(BitBoard &board, Square from, Square to, MoveFlag flag) {
    for (const Move &m : board.generateLegalMoves()) {
        if (m.from() == from && m.to() == to && m.flag() == flag) return m;
    }
    ADD_FAILURE() << "expected move " << squareToStr(from) << squareToStr(to)
                  << " (flag " << flag << ") not found among legal moves";
    return Move{};
}
}  // namespace

TEST(BitBoardSpecialRules, CastlingRightLostWhenRookIsCaptured) {
    BitBoard board;
    ASSERT_TRUE(board.setFromFEN("4k3/8/8/8/8/6n1/8/4K2R b K - 0 1"));
    ASSERT_TRUE(board.castlingRights() & WK_CASTLE);

    Square g3 = strToSquare("g3");
    Square h1 = strToSquare("h1");
    Move capture = findMove(board, g3, h1, CAPTURE);
    board.makeMove(capture);

    EXPECT_FALSE(board.castlingRights() & WK_CASTLE);
}

TEST(BitBoardSpecialRules, EnPassantCannotExposeKingOnRank) {
    BitBoard board;
    ASSERT_TRUE(board.setFromFEN("4k3/8/8/K2pP2r/8/8/8/8 w - d6 0 1"));
    ASSERT_FALSE(board.inCheck(WHITE));

    Square e5 = strToSquare("e5");
    Square d6 = strToSquare("d6");
    std::vector<Move> legal = board.generateLegalMoves();
    bool epMovePresent = std::any_of(legal.begin(), legal.end(), [&](const Move &m) {
        return m.from() == e5 && m.to() == d6 && m.flag() == EN_PASSANT;
    });

    EXPECT_FALSE(epMovePresent);
}

// A rook pinned against its own king along a file may still slide along
// that file (including capturing the pinner), but not step off it.
TEST(BitBoardSpecialRules, PinnedRookRestrictedToPinRay) {
    BitBoard board;
    // White king e1, white rook e4, black rook e8: rook is pinned along the
    // e-file. It may move to e2/e3/e5/e6/e7 or capture on e8, but a2 (off
    // the file) must not appear.
    ASSERT_TRUE(board.setFromFEN("4r1k1/8/8/8/4R3/8/8/4K3 w - - 0 1"));
    std::vector<Move> legal = board.generateLegalMoves();

    Square e4 = strToSquare("e4"), a4 = strToSquare("a4"), e8 = strToSquare("e8");
    bool canMoveOffFile = std::any_of(legal.begin(), legal.end(),
                                       [&](const Move &m) { return m.from() == e4 && m.to() == a4; });
    bool canCapturePinner = std::any_of(legal.begin(), legal.end(), [&](const Move &m) {
        return m.from() == e4 && m.to() == e8 && m.flag() == CAPTURE;
    });

    EXPECT_FALSE(canMoveOffFile);
    EXPECT_TRUE(canCapturePinner);
}

// Double check: only the king may move. A piece that could otherwise
// capture one checker, or block the other, still can't -- one move can't
// address two checkers at once.
TEST(BitBoardSpecialRules, DoubleCheckOnlyKingMoves) {
    BitBoard board;
    // White king e1 double-checked by rook e8 (file) and knight d3 (which
    // white's own knight on b2 could otherwise capture).
    ASSERT_TRUE(board.setFromFEN("4r1k1/8/8/8/8/3n4/1N6/4K3 w - - 0 1"));
    std::vector<Move> legal = board.generateLegalMoves();

    Square e1 = strToSquare("e1");
    bool allKingMoves =
        std::all_of(legal.begin(), legal.end(), [&](const Move &m) { return m.from() == e1; });

    EXPECT_TRUE(allKingMoves);
    EXPECT_FALSE(legal.empty());
}

// A pawn one step from promoting, with an enemy piece on both diagonals,
// must generate all 4 promotion-capture flags on each capture -- easy to
// miss if promotion and capture are handled as separate code paths that
// don't compose.
TEST(BitBoardSpecialRules, PromotionCapturesAreGenerated) {
    BitBoard board;
    ASSERT_TRUE(board.setFromFEN("2n1n3/3P4/8/8/8/8/8/4K2k w - - 0 1"));

    Square d7 = strToSquare("d7");
    Square c8 = strToSquare("c8");
    Square e8 = strToSquare("e8");
    std::vector<Move> legal = board.generateLegalMoves();

    for (Square to : {c8, e8}) {
        for (MoveFlag flag : {PROMO_Q_CAPTURE, PROMO_R_CAPTURE, PROMO_B_CAPTURE, PROMO_N_CAPTURE}) {
            bool present = std::any_of(legal.begin(), legal.end(), [&](const Move &m) {
                return m.from() == d7 && m.to() == to && m.flag() == flag;
            });
            EXPECT_TRUE(present) << "missing promotion-capture to " << squareToStr(to) << " flag "
                                  << flag;
        }
    }
}

// Null move (Weeks 11-13, for null-move pruning): only the side to move and
// the en passant square change, the hash follows incrementally, and unmake
// restores everything -- including through a real move made after the pass.
TEST(BitBoardSpecialRules, NullMoveFlipsSideClearsEnPassantAndUnmakes) {
    const std::string fen = "rnbqkbnr/ppp1pppp/8/3pP3/8/8/PPPP1PPP/RNBQKBNR w KQkq d6 0 3";
    BitBoard board;
    ASSERT_TRUE(board.setFromFEN(fen));
    const uint64_t before = board.hash();

    board.makeNullMove();
    BitBoard expected;
    ASSERT_TRUE(expected.setFromFEN("rnbqkbnr/ppp1pppp/8/3pP3/8/8/PPPP1PPP/RNBQKBNR b KQkq - 0 3"));
    EXPECT_EQ(board.sideToMove(), BLACK);
    EXPECT_EQ(board.epSquare(), NO_SQUARE);
    EXPECT_EQ(board.hash(), board.computeZobristHash());
    EXPECT_EQ(board.hash(), expected.hash());
    EXPECT_EQ(board.generateLegalMoves().size(), expected.generateLegalMoves().size());

    // A real move after the pass, then both undone in order.
    std::vector<Move> moves = board.generateLegalMoves();
    ASSERT_FALSE(moves.empty());
    board.makeMove(moves.front());
    EXPECT_EQ(board.hash(), board.computeZobristHash());
    board.unmakeMove();
    board.unmakeNullMove();

    EXPECT_EQ(board.toFEN(), fen);
    EXPECT_EQ(board.hash(), before);
    EXPECT_EQ(board.hash(), board.computeZobristHash());
    // The en passant capture exd6 is legal again after the unmake.
    findMove(board, makeSquare(4, 4), makeSquare(3, 5), EN_PASSANT);
}

// Repetition detection (DESIGN.md, repetition): the same position with the
// same side to move, since the last irreversible move.
namespace {
Move uciToMove(BitBoard &board, const std::string &uci) {
    for (const Move &m : board.generateLegalMoves())
        if (moveToUCI(m) == uci) return m;
    ADD_FAILURE() << "no legal move " << uci;
    return Move{};
}
void play(BitBoard &board, std::initializer_list<const char *> moves) {
    for (const char *m : moves) board.makeMove(uciToMove(board, m));
}
}  // namespace

TEST(BitBoardSpecialRules, KnightsOutAndBackRepeatTheStartPosition) {
    BitBoard board;
    board.setStartPos();
    EXPECT_FALSE(board.isRepetition());
    play(board, {"g1f3", "g8f6", "f3g1"});
    EXPECT_FALSE(board.isRepetition()) << "one ply short: Black's knight is still out";
    play(board, {"f6g8"});
    EXPECT_TRUE(board.isRepetition()) << "the start position, White to move, again";
    board.unmakeMove();
    EXPECT_FALSE(board.isRepetition());
}

TEST(BitBoardSpecialRules, RepetitionNeedsTheSameSideToMove) {
    // The same piece placement with the other side to move isn't a
    // repetition. Knights only return in an even number of moves, so the
    // queen walks a triangle (d1-d3-b1-d1) while the black king shuffles
    // h8-g8: after 1.Qd3 Kg8 2.Qb1 Kh8 3.Qd1 the start's placement is back
    // with Black to move. Another full cycle brings White to move: then it
    // repeats.
    BitBoard board;
    ASSERT_TRUE(board.setFromFEN("7k/8/8/8/8/8/8/3Q3K w - - 0 1"));
    play(board, {"d1d3", "h8g8", "d3b1", "g8h8", "b1d1"});
    EXPECT_FALSE(board.isRepetition()) << "placement repeats, but Black is to move now";
    play(board, {"h8g8", "d1d3", "g8h8"});
    EXPECT_FALSE(board.isRepetition());
    play(board, {"d3b1", "h8g8", "b1d1", "g8h8"});
    EXPECT_TRUE(board.isRepetition()) << "placement and side to move both repeat";
}

TEST(BitBoardSpecialRules, NullMoveIsARepetitionBoundary) {
    // Before the pass: White Kh1 Qd1, Black Kh8, White to move. After the
    // pass Black is to move; 7 more moves (the queen's triangle d1-d3-b1-d1
    // and the black king shuffling) bring back that exact position, White
    // to move -- but only by counting the pass as a move. It must not be
    // detected: a null move isn't a move of the game.
    // Clock 20, not 0: the pass must reset it, or the scan would reach back
    // past the pass (a clock of 0 would hide a missing reset).
    BitBoard board;
    ASSERT_TRUE(board.setFromFEN("7k/8/8/8/8/8/8/3Q3K w - - 20 1"));
    const uint64_t before = board.hash();
    board.makeNullMove();
    EXPECT_EQ(board.halfmoveClock(), 0);
    play(board, {"h8g8", "d1d3", "g8h8", "d3b1", "h8g8", "b1d1", "g8h8"});
    ASSERT_EQ(board.hash(), before) << "the test needs the pre-pass position back";
    EXPECT_FALSE(board.isRepetition()) << "repetition found across a null move";
    for (int i = 0; i < 7; i++) board.unmakeMove();
    board.unmakeNullMove();
    EXPECT_EQ(board.toFEN(), "7k/8/8/8/8/8/8/3Q3K w - - 20 1");
    EXPECT_EQ(board.halfmoveClock(), 20);
}

TEST(BitBoardSpecialRules, NullMoveRestoresTheHalfmoveClock) {
    BitBoard board;
    ASSERT_TRUE(board.setFromFEN("7k/8/8/8/8/8/8/3Q3K w - - 37 60"));
    board.makeNullMove();
    EXPECT_EQ(board.halfmoveClock(), 0);
    board.unmakeNullMove();
    EXPECT_EQ(board.halfmoveClock(), 37);
    EXPECT_EQ(board.toFEN(), "7k/8/8/8/8/8/8/3Q3K w - - 37 60");
}

// Week 14c: insufficient material, only where no legal sequence can mate.
TEST(BitBoardSpecialRules, InsufficientMaterialOnlyInTheFourCertainCases) {
    struct Case {
        const char *fen;
        bool insufficient;
        const char *what;
    } cases[] = {
        {"8/8/4k3/8/8/3K4/8/8 w - - 0 1", true, "K vs K"},
        {"8/8/4k3/8/8/3KB3/8/8 w - - 0 1", true, "K+B vs K"},
        {"8/8/4kb2/8/8/3K4/8/8 b - - 0 1", true, "K vs K+B (Black's bishop)"},
        {"8/8/4k3/8/8/3KN3/8/8 w - - 0 1", true, "K+N vs K"},
        {"8/8/4kn2/8/8/3K4/8/8 w - - 0 1", true, "K vs K+N (Black's knight)"},
        // c1 and f4 are both dark squares.
        {"8/8/4k3/8/5b2/3K4/8/2B5 w - - 0 1", true, "K+B vs K+B, same colour"},
        // Near misses: not certain draws, so not drawn here.
        {"8/8/4k3/8/8/3KNN2/8/8 w - - 0 1", false, "K+N+N vs K"},
        // c1 dark, f5 light.
        {"8/8/4k3/5b2/8/3K4/8/2B5 w - - 0 1", false, "K+B vs K+B, opposite colours"},
        {"8/8/4k3/8/8/3KP3/8/8 w - - 0 1", false, "K+P vs K"},
        {"8/8/4k3/8/8/3KR3/8/8 w - - 0 1", false, "K+R vs K"},
        {"8/8/4kn2/8/8/3KB3/8/8 w - - 0 1", false, "K+B vs K+N"},
        {"8/8/4k3/8/5B2/3K4/8/2B5 w - - 0 1", false, "K+B+B vs K (same colour; not in the certain list)"},
    };
    for (const Case &c : cases) {
        SCOPED_TRACE(c.what);
        BitBoard board;
        ASSERT_TRUE(board.setFromFEN(c.fen));
        EXPECT_EQ(board.isInsufficientMaterial(), c.insufficient);
    }
}

// A repetition reached by a different move order (a transposition): after
// 1.Nf3 Nf6 2.Nc3 Nc6 the knights go home in another order and come back out
// in another order again, reaching the position after move 2 a second time.
// Detection compares hashes, so the route doesn't matter.
TEST(BitBoardSpecialRules, RepetitionReachedThroughATransposition) {
    BitBoard board;
    board.setStartPos();
    play(board, {"g1f3", "g8f6", "b1c3", "b8c6"});
    const uint64_t afterMoveTwo = board.hash();
    play(board, {"c3b1", "c6b8", "f3g1", "f6g8"});  // back home: the start position, repeated
    EXPECT_TRUE(board.isRepetition());
    play(board, {"b1c3", "b8c6"});
    EXPECT_FALSE(board.isRepetition()) << "this exact position (only the c-knights out) is new";
    play(board, {"g1f3", "g8f6"});
    ASSERT_EQ(board.hash(), afterMoveTwo);
    EXPECT_TRUE(board.isRepetition()) << "same position as after 2...Nc6, reached in another order";
}

// Week 14c-2: the search's repetition rule, on the board. Positions are
// counted against a root: twofold since the root is a draw, but a position
// from before the root needs its third occurrence. White Kh1 Qd1, Black Kh8;
// each round of the queen's triangle (d1-d3-b1-d1, the king shuffling)
// returns the start position, P, with White to move.
TEST(BitBoardSpecialRules, RepetitionCountsAgainstTheRoot) {
    const char *round[] = {"d1d3", "h8g8", "d3b1", "g8h8", "b1d1", "h8g8", "d1d3", "g8h8",
                           "d3b1", "h8g8", "b1d1", "g8h8"};
    auto playRound = [&](BitBoard &b) {
        for (const char *m : round) b.makeMove(uciToMove(b, m));
    };

    // Inside the tree only: P at the root, P again in the search -> draw.
    BitBoard tree;
    ASSERT_TRUE(tree.setFromFEN("7k/8/8/8/8/8/8/3Q3K w - - 0 1"));
    int root = tree.historySize();
    playRound(tree);
    EXPECT_TRUE(tree.isDrawByRepetition(root)) << "twofold since the root";

    // Twice before the root: P at the start and after one round of game
    // history, then the root (a different position). P again inside the
    // search is its third occurrence: a true threefold, a draw.
    BitBoard twiceBefore;
    ASSERT_TRUE(twiceBefore.setFromFEN("7k/8/8/8/8/8/8/3Q3K w - - 0 1"));
    playRound(twiceBefore);  // game history: P at the start and after this round...
    twiceBefore.makeMove(uciToMove(twiceBefore, "d1d2"));  // ...then the root, a different position
    twiceBefore.makeMove(uciToMove(twiceBefore, "h8g8"));
    root = twiceBefore.historySize();
    twiceBefore.makeMove(uciToMove(twiceBefore, "d2d1"));
    twiceBefore.makeMove(uciToMove(twiceBefore, "g8h8"));  // P: it occurred twice in the game before the root
    EXPECT_TRUE(twiceBefore.isDrawByRepetition(root)) << "P twice before the root: this is the third";

    // The mixed case: P once before the root, then P twice inside the tree.
    // The second tree occurrence repeats a position since the root: draw.
    BitBoard mixed;
    ASSERT_TRUE(mixed.setFromFEN("7k/8/8/8/8/8/8/3Q3K w - - 0 1"));  // P (game history)
    mixed.makeMove(uciToMove(mixed, "d1d2"));
    mixed.makeMove(uciToMove(mixed, "h8g8"));
    root = mixed.historySize();  // the root: Qd2, Kg8, White to move
    mixed.makeMove(uciToMove(mixed, "d2d1"));
    mixed.makeMove(uciToMove(mixed, "g8h8"));  // P, first time since the root
    EXPECT_FALSE(mixed.isDrawByRepetition(root))
        << "P once before the root plus once in the tree: only two occurrences";
    playRound(mixed);  // P again, inside the tree
    EXPECT_TRUE(mixed.isDrawByRepetition(root)) << "one before the root plus a repeat in the tree";
}
