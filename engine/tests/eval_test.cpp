// Weeks 9-10: the evaluation has no reference to match exactly -- changing
// the score is the point -- so it's tested two other ways (DESIGN.md,
// "Evaluation"): an exact colour-mirror symmetry, and textbook judgments
// that assert a sign and a sensible range, not exact values.
#include <gtest/gtest.h>
#include <cctype>
#include <climits>
#include <cstdio>
#include <sstream>
#include <string>
#include <utility>
#include <vector>
#include "../src/bench_positions.h"
#include "../src/bitboard.h"
#include "../src/eval.h"

namespace {

// The same position with colours swapped: board mirrored top to bottom,
// every piece's colour flipped, the other side to move, castling rights
// and the en-passant square mirrored to match.
std::string mirrorFen(const std::string &fen) {
    std::istringstream in(fen);
    std::string placement, side, castling, ep, halfmove = "0", fullmove = "1";
    in >> placement >> side >> castling >> ep >> halfmove >> fullmove;

    std::vector<std::string> ranks;
    std::stringstream ps(placement);
    for (std::string r; std::getline(ps, r, '/');) ranks.push_back(r);
    std::string mirrored;
    for (auto it = ranks.rbegin(); it != ranks.rend(); ++it) {
        if (!mirrored.empty()) mirrored += '/';
        for (char c : *it)
            mirrored += std::isalpha(static_cast<unsigned char>(c))
                            ? static_cast<char>(std::isupper(static_cast<unsigned char>(c))
                                                    ? std::tolower(c)
                                                    : std::toupper(c))
                            : c;
    }
    std::string newCastling;
    for (char c : std::string("KQkq")) {  // keep FEN's canonical order
        char from = static_cast<char>(std::isupper(static_cast<unsigned char>(c)) ? std::tolower(c)
                                                                                    : std::toupper(c));
        if (castling.find(from) != std::string::npos) newCastling += c;
    }
    if (newCastling.empty()) newCastling = "-";
    std::string newEp = ep;
    if (ep != "-") newEp = std::string(1, ep[0]) + static_cast<char>('1' + ('8' - ep[1]));
    return mirrored + ' ' + (side == "w" ? "b" : "w") + ' ' + newCastling + ' ' + newEp + ' ' +
           halfmove + ' ' + fullmove;
}

// `fen` with the given squares changed: '.' empties a square, any piece
// letter puts that piece there. Lets a test move one piece, or strip pairs
// of pieces, without hand-writing a FEN per variation.
std::string withSquares(const std::string &fen,
                        const std::vector<std::pair<std::string, char>> &changes) {
    std::string placement = fen.substr(0, fen.find(' '));
    std::vector<std::string> ranks;  // ranks[0] = rank 8, expanded to 8 chars
    std::stringstream ps(placement);
    for (std::string r; std::getline(ps, r, '/');) {
        std::string expanded;
        for (char c : r)
            expanded += std::isdigit(static_cast<unsigned char>(c)) ? std::string(c - '0', '.')
                                                                    : std::string(1, c);
        ranks.push_back(expanded);
    }
    for (const auto &[sq, piece] : changes) ranks[7 - (sq[1] - '1')][sq[0] - 'a'] = piece;
    std::string out;
    for (size_t i = 0; i < ranks.size(); i++) {
        if (i) out += '/';
        int empty = 0;
        for (char c : ranks[i]) {
            if (c == '.') {
                empty++;
                continue;
            }
            if (empty) out += static_cast<char>('0' + empty), empty = 0;
            out += c;
        }
        if (empty) out += static_cast<char>('0' + empty);
    }
    return out + fen.substr(fen.find(' '));
}

int evalOf(const std::string &fen) {
    BitBoard board;
    EXPECT_TRUE(board.setFromFEN(fen)) << fen;
    return Eval::evaluate(board);
}

}  // namespace

TEST(Eval, MirrorFenHelperRoundTrips) {
    const std::string fen = "r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1";
    EXPECT_EQ(mirrorFen(mirrorFen(fen)), fen);
    EXPECT_EQ(mirrorFen("4k3/8/8/3pP3/8/8/8/4K3 w - d6 0 1"), "4k3/8/8/8/3Pp3/8/8/4K3 b - d3 0 1");
}

// Exact: the side to move's eval of a position equals the side to move's
// eval of its colour-mirror. Catches a table read from the wrong side and
// any term that treats the colours differently.
TEST(Eval, ColourMirrorSymmetryAcrossBenchPositions) {
    for (const std::string &fen : kBenchPositions) {
        SCOPED_TRACE(fen);
        EXPECT_EQ(evalOf(fen), evalOf(mirrorFen(fen)));
    }
}

// Piece-square judgments (middlegame tables). Each compares two positions
// that differ only in where one piece stands, from White's point of view,
// so material cancels out.
TEST(Eval, PieceSquareJudgments) {
    // A knight in the centre beats a knight in the corner.
    EXPECT_GT(evalOf("4k3/8/8/8/3N4/8/8/4K3 w - - 0 1") - evalOf("4k3/8/8/8/8/8/8/N3K3 w - - 0 1"),
              50);
    // A pawn on the 7th is worth more than one on its starting square.
    EXPECT_GT(evalOf("4k3/4P3/8/8/8/8/8/4K3 w - - 0 1") - evalOf("4k3/8/8/8/8/8/4P3/4K3 w - - 0 1"),
              30);
    // In the opening, a centre pawn advanced two squares beats one left at
    // home. (A middlegame judgment: tested in the start position, phase
    // 24. In a bare kings-and-pawns ending, PeSTO's endgame table doesn't
    // rank d4 above d2 -- endgame pawn value is about being passed, which
    // is a later term.)
    EXPECT_GT(evalOf("rnbqkbnr/pppppppp/8/8/3P4/8/PPP1PPPP/RNBQKBNR w KQkq - 0 1") -
                  evalOf("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1"),
              0);
    // (King placement depends on the game phase since step 2: see
    // TaperedKingJudgmentFlipsSmoothlyWithPhase.)
    // Material still dominates: a knight up, however badly placed, is
    // clearly better, and no square is worth anything like a piece.
    EXPECT_GT(evalOf("4k3/8/8/8/8/8/8/N3K3 w - - 0 1"), 150);
}

TEST(Eval, GamePhase) {
    auto phaseOf = [](const char *fen) {
        BitBoard board;
        EXPECT_TRUE(board.setFromFEN(fen));
        return Eval::gamePhase(board);
    };
    EXPECT_EQ(phaseOf("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1"), 24);
    EXPECT_EQ(phaseOf("4k3/pppp4/8/8/8/8/PPPP4/4K3 w - - 0 1"), 0);  // kings and pawns
    EXPECT_EQ(phaseOf("4k3/8/8/8/8/8/8/Q3K3 w - - 0 1"), 4);
    EXPECT_EQ(phaseOf("4k3/8/8/8/8/8/8/RN2K3 w - - 0 1"), 3);
    // Three extra white queens from promotions: capped, not 36.
    EXPECT_EQ(phaseOf("rnbqkbnr/pppppppp/8/8/8/QQQ5/8/RNBQKBNR w KQkq - 0 1"), 24);
}

// The tapered-eval sanity check: one position, the white king on g1
// (castled) vs. e3 (central), with symmetric pairs of pieces removed step
// by step so the phase falls from 24 to 0 while the material stays level.
// Only the king's square differs within each pair, so the difference must
// favour g1 clearly in the middlegame, e3 clearly in the endgame, and move
// steadily (never back) in between -- a blend, not a switch.
TEST(Eval, TaperedKingJudgmentFlipsSmoothlyWithPhase) {
    const std::string castled =
        "r1bq1rk1/pppp1ppp/2n2n2/2b1p3/2B1P3/2N2N2/PPPP1PPP/R1BQ1RK1 w - - 0 1";
    // Removed in this order, one white and one black piece at a time.
    const std::vector<std::pair<std::string, std::string>> removals = {
        {"d1", "d8"},  // queens
        {"a1", "a8"},  // rooks
        {"f1", "f8"},  // rooks
        {"c1", "c8"},  // bishops
        {"c4", "c5"},  // bishops
        {"c3", "c6"},  // knights
        {"f3", "f6"},  // knights
    };
    std::vector<std::pair<std::string, char>> removed;
    std::string line;
    int previous = INT32_MIN, first = 0, last = 0;
    for (size_t stage = 0; stage <= removals.size(); stage++) {
        if (stage > 0) {
            removed.push_back({removals[stage - 1].first, '.'});
            removed.push_back({removals[stage - 1].second, '.'});
        }
        std::string atG1 = withSquares(castled, removed);
        auto centralChanges = removed;
        centralChanges.push_back({"g1", '.'});
        centralChanges.push_back({"e3", 'K'});
        std::string atE3 = withSquares(castled, centralChanges);

        BitBoard board;
        ASSERT_TRUE(board.setFromFEN(atG1));
        int phase = Eval::gamePhase(board);
        int centralMinusCastled = evalOf(atE3) - evalOf(atG1);
        line += " phase " + std::to_string(phase) + ": " + std::to_string(centralMinusCastled) + ";";
        if (stage == 0) {
            EXPECT_EQ(phase, 24);
            first = centralMinusCastled;
        }
        if (stage == removals.size()) {
            EXPECT_EQ(phase, 0);
            last = centralMinusCastled;
        }
        EXPECT_GE(centralMinusCastled, previous) << "moved backwards at phase " << phase;
        previous = centralMinusCastled;
    }
    std::printf("  king e3 minus king g1:%s\n", line.c_str());
    EXPECT_LT(first, -30) << "middlegame: the castled king should be clearly better";
    EXPECT_GT(last, 30) << "endgame: the central king should be clearly better";
}

// Pawn hash: cached must equal from-scratch -- the same check as
// incremental Zobrist vs. a full recompute, for a different cache. Every
// position in a depth-2 tree under each bench position, through a normal
// table and through a 4-entry table that's overwritten constantly, against
// the eval with the cache bypassed. The test also requires that both
// tables were actually hit and the tiny one actually overwritten, so it
// can't pass by never exercising the cache.
TEST(Eval, PawnHashCachedEqualsFromScratch) {
    Eval::PawnTable normal, tiny(2);
    int positions = 0;
    auto check = [&](const BitBoard &b) {
        int scratch = Eval::evaluate(b, nullptr);
        ASSERT_EQ(Eval::evaluate(b, &normal), scratch) << b.toFEN();
        ASSERT_EQ(Eval::evaluate(b, &tiny), scratch) << b.toFEN();
        positions++;
    };
    for (const std::string &fen : kBenchPositions) {
        BitBoard b;
        ASSERT_TRUE(b.setFromFEN(fen));
        check(b);
        for (const Move &m1 : b.generateLegalMoves()) {
            b.makeMove(m1);
            check(b);
            for (const Move &m2 : b.generateLegalMoves()) {
                b.makeMove(m2);
                check(b);
                b.unmakeMove();
            }
            b.unmakeMove();
        }
    }
    std::printf("  %d positions: normal table %llu/%llu hits; 4-entry table %llu/%llu hits, "
                "%llu overwrites\n",
                positions, static_cast<unsigned long long>(normal.hits),
                static_cast<unsigned long long>(normal.probes),
                static_cast<unsigned long long>(tiny.hits),
                static_cast<unsigned long long>(tiny.probes),
                static_cast<unsigned long long>(tiny.overwrites));
    EXPECT_GT(normal.hits, normal.probes / 2) << "pawn structure barely repeats? cache unused";
    EXPECT_GT(tiny.hits, 0u);
    EXPECT_GT(tiny.overwrites, 0u);
}

// A zeroed slot doubles as the entry for "no pawns" (score 0), so probing a
// pawnless position on a fresh table is a hit, and a correct one.
TEST(Eval, PawnHashEmptySlotIsThePawnlessEntry) {
    Eval::PawnTable t;
    Eval::PawnScore s = t.probe(0, 0);
    EXPECT_EQ(s.mg, 0);
    EXPECT_EQ(s.eg, 0);
    EXPECT_EQ(t.hits, 1u);
}

namespace {
uint64_t squares(std::initializer_list<const char *> list) {
    uint64_t b = 0;
    for (const char *s : list) b |= uint64_t{1} << strToSquare(s);
    return b;
}
}  // namespace

// Isolated pawns. The definition is checked on the set it produces; the
// full-eval judgment compares c2+e2 (both isolated) with c2+d2 (connected)
// in a pawn ending -- PeSTO's endgame table actually rates c2+e2 slightly
// higher (21 vs 18), and both pairs are passed on the same rank, so the
// eval only prefers the connected pair if the isolated term does its job.
TEST(Eval, IsolatedPawnJudgments) {
    EXPECT_EQ(Eval::isolatedPawns(squares({"c2", "e2"})), squares({"c2", "e2"}));
    EXPECT_EQ(Eval::isolatedPawns(squares({"c2", "d2"})), 0u);
    EXPECT_EQ(Eval::isolatedPawns(squares({"a2", "c2", "d2"})), squares({"a2"}));
    EXPECT_EQ(Eval::isolatedPawns(squares({"d4", "d3"})), squares({"d4", "d3"}));  // both count
    EXPECT_EQ(Eval::isolatedPawns(squares({"a2", "b5"})), 0u);  // any rank on the next file
    EXPECT_EQ(Eval::isolatedPawns(squares({"h2"})), squares({"h2"}));  // edge file

    EXPECT_GT(evalOf("4k3/8/8/8/8/8/2PP4/4K3 w - - 0 1") - evalOf("4k3/8/8/8/8/8/2P1P3/4K3 w - - 0 1"),
              10);
}

// Passed pawns, definition: no enemy pawn ahead on its own or an adjacent
// file. Enemy pawns beside or behind don't count; neither do any pawns of
// its own side.
TEST(Eval, PassedPawnDefinition) {
    uint64_t e5 = squares({"e5"});
    EXPECT_EQ(Eval::passedPawns(WHITE, e5, 0), e5);
    EXPECT_EQ(Eval::passedPawns(WHITE, e5, squares({"e7"})), 0u);  // blocked on its file
    EXPECT_EQ(Eval::passedPawns(WHITE, e5, squares({"d6"})), 0u);  // guarded from d6
    EXPECT_EQ(Eval::passedPawns(WHITE, e5, squares({"f7"})), 0u);  // f-file ahead
    EXPECT_EQ(Eval::passedPawns(WHITE, e5, squares({"d5"})), e5);  // beside: doesn't stop it
    EXPECT_EQ(Eval::passedPawns(WHITE, e5, squares({"f4"})), e5);  // behind
    EXPECT_EQ(Eval::passedPawns(WHITE, e5, squares({"c7", "g7"})), e5);  // two files away
    // Black moves down the board.
    uint64_t d4 = squares({"d4"});
    EXPECT_EQ(Eval::passedPawns(BLACK, d4, squares({"c3"})), 0u);
    EXPECT_EQ(Eval::passedPawns(BLACK, d4, squares({"c5"})), d4);
    // Edge file: only one neighbour file.
    EXPECT_EQ(Eval::passedPawns(WHITE, squares({"a5"}), squares({"c6"})), squares({"a5"}));
    EXPECT_EQ(Eval::passedPawns(WHITE, squares({"a5"}), squares({"b6"})), 0u);
}

// Passed pawns, judgments (sign and ordering only). Kings stand where they
// decide nothing: this term has no king-distance logic, by design, so no
// judgment may depend on whether a king can catch the pawn.
TEST(Eval, PassedPawnJudgments) {
    // The further advanced, the more it's worth, steeply: a passer on the
    // 6th is worth more than on the 3rd by more than the PST difference.
    EXPECT_GT(evalOf("4k3/p7/4P3/8/8/8/8/4K3 w - - 0 1") - evalOf("4k3/p7/8/8/8/4P3/8/4K3 w - - 0 1"),
              50);
    // Passed beats the same pawn on the same square, not passed: a black
    // pawn on h7 (not in the way) vs. d7 (ahead on an adjacent file).
    EXPECT_GT(evalOf("4k3/7p/8/4P3/8/8/8/4K3 w - - 0 1") - evalOf("4k3/3p4/8/4P3/8/8/8/4K3 w - - 0 1"),
              20);
    // The review's example: connected passers on the 6th beat a lone
    // isolated pawn on the 4th (and its extra pawn).
    EXPECT_GT(evalOf("4k3/8/3PP3/8/8/8/8/4K3 w - - 0 1"),
              evalOf("4k3/8/8/8/3P4/8/8/4K3 w - - 0 1") + 100);
    // Black's passed pawns count for Black: colour-mirror of the first case.
    EXPECT_GT(evalOf("4k3/8/8/8/8/4p3/P7/4K3 b - - 0 1") - evalOf("4k3/8/8/4p3/8/8/P7/4K3 b - - 0 1"),
              50);
}

// The phase-scaling check, required before the passed-pawn SPRT is trusted.
// A difference of differences, so every *separable* term cancels: a
// white pawn passed (black pawn on b6) or not (black pawn on f6, ahead on
// an adjacent file), measured with the white pawn on e5 and again on e2,
// in otherwise identical positions as symmetric pairs of pieces come off
// from all pieces (phase 24) to bare kings (phase 0). The black pawns' PST,
// b6's own passer status and both king zones are the same within each
// pair, so what's left is (5th-rank bonus - 2nd-rank bonus) blended by
// phase: 25 - 5 = 20 in the middlegame, 60 - 10 = 50 in the endgame. The
// test asserts that blend at every stage, within 8 cp.
//
// Why a tolerance: mobility isn't separable. With the white pawn on e2,
// e5 is empty, so whether the black pawn stands on f6 or b6 changes which
// squares Black's pieces can use (e.g. g8's knight and f6), and the four
// positions no longer cancel exactly -- a few cp. A flat or inverted bonus,
// the bugs this test exists for, misses the blend by 30 at one end.
//
// History: this first compared one passed/not-passed pair (blockers h7/d7).
// King safety 2 (an experiment, docs/LOG.md) broke that: an empty d7 opens
// the d-file into the black king's zone, so the pair also differed in king
// attack. The difference of differences fixed that, and was wrongly
// described here as immune to leaks from any later term: it only cancels
// separable ones, as mobility showed.
TEST(Eval, PassedPawnBonusRisesAsMaterialComesOff) {
    const std::string passed = "rnbqkbnr/8/1p6/4P3/8/8/8/RNBQKBNR w - - 0 1";
    const std::string notPassed = "rnbqkbnr/8/5p2/4P3/8/8/8/RNBQKBNR w - - 0 1";
    const std::string passedLow = "rnbqkbnr/8/1p6/8/8/8/4P3/RNBQKBNR w - - 0 1";
    const std::string notPassedLow = "rnbqkbnr/8/5p2/8/8/8/4P3/RNBQKBNR w - - 0 1";
    const std::vector<std::pair<std::string, std::string>> removals = {
        {"d1", "d8"}, {"a1", "a8"}, {"h1", "h8"}, {"c1", "c8"},
        {"f1", "f8"}, {"b1", "b8"}, {"g1", "g8"},
    };
    std::vector<std::pair<std::string, char>> removed;
    std::string line;
    for (size_t stage = 0; stage <= removals.size(); stage++) {
        if (stage > 0) {
            removed.push_back({removals[stage - 1].first, '.'});
            removed.push_back({removals[stage - 1].second, '.'});
        }
        BitBoard board;
        ASSERT_TRUE(board.setFromFEN(withSquares(passed, removed)));
        int phase = Eval::gamePhase(board);
        int diff = (evalOf(withSquares(passed, removed)) - evalOf(withSquares(notPassed, removed))) -
                   (evalOf(withSquares(passedLow, removed)) - evalOf(withSquares(notPassedLow, removed)));
        int expected = (20 * phase + 50 * (24 - phase)) / 24;
        line += " phase " + std::to_string(phase) + ": " + std::to_string(diff) + " (blend " +
                std::to_string(expected) + ");";
        if (stage == 0) {
            EXPECT_EQ(phase, 24);
        }
        if (stage == removals.size()) {
            EXPECT_EQ(phase, 0);
        }
        EXPECT_NEAR(diff, expected, 8) << "at phase " << phase;
    }
    std::printf("  passed-bonus difference, 5th minus 2nd rank:%s\n", line.c_str());
}

// Mobility: pawn-attack masks, including the board-edge wrap.
TEST(Eval, PawnAttackMasks) {
    EXPECT_EQ(Eval::pawnAttacks(WHITE, squares({"e4"})), squares({"d5", "f5"}));
    EXPECT_EQ(Eval::pawnAttacks(WHITE, squares({"a2"})), squares({"b3"}));  // no wrap to h
    EXPECT_EQ(Eval::pawnAttacks(WHITE, squares({"h2"})), squares({"g3"}));  // no wrap to a
    EXPECT_EQ(Eval::pawnAttacks(BLACK, squares({"e5"})), squares({"d4", "f4"}));
    EXPECT_EQ(Eval::pawnAttacks(BLACK, squares({"a7", "h7"})), squares({"b6", "g6"}));
}

// Mobility, definition on hand-made boards: usable squares = attacked, not
// own-occupied, not attacked by an enemy pawn; score = (count - centre) *
// weight (knight 4/4, bishop 5/5, rook 2/4 per square, centred 4/6/7).
TEST(Eval, MobilityDefinition) {
    auto mob = [](const char *fen, Color side) {
        BitBoard b;
        EXPECT_TRUE(b.setFromFEN(fen)) << fen;
        return Eval::mobility(b, side);
    };
    // Knight d4 on an open board: 8 squares -> (8 - 4) * 4 = 16.
    EXPECT_EQ(mob("7k/8/8/8/3N4/8/8/K7 w - - 0 1", WHITE).mg, 16);
    // A black pawn on d7 covers c6 and e6: 6 squares -> 8.
    EXPECT_EQ(mob("7k/3p4/8/8/3N4/8/8/K7 w - - 0 1", WHITE).mg, 8);
    // An own pawn on e2 occupies one target: 7 squares -> 12.
    EXPECT_EQ(mob("7k/8/8/8/3N4/8/4P3/K7 w - - 0 1", WHITE).mg, 12);
    // Rook d4, open board: 14 squares -> mg (14 - 7) * 2 = 14, eg * 4 = 28.
    EXPECT_EQ(mob("7k/8/8/8/3R4/8/8/K7 w - - 0 1", WHITE).mg, 14);
    EXPECT_EQ(mob("7k/8/8/8/3R4/8/8/K7 w - - 0 1", WHITE).eg, 28);
    // Bishop c1 boxed in by its own pawns: 0 squares -> (0 - 6) * 5 = -30.
    EXPECT_EQ(mob("7k/8/8/8/8/8/1P1P4/K1B5 w - - 0 1", WHITE).mg, -30);
    // Black, mirrored: knight d5 on an open board.
    EXPECT_EQ(mob("k7/8/8/3n4/8/8/8/7K b - - 0 1", BLACK).mg, 16);
}

// Linearity, checked against an independent count: a lone knight on every
// square of an otherwise empty board (kings in the corners it can't
// reach from most squares), its targets counted from the move offsets
// here rather than from the engine's tables. The score must be exactly
// (count - 4) * 4 everywhere: no threshold, no cap, one count per square.
TEST(Eval, MobilityIsLinearInSquares) {
    const int offsets[8][2] = {{1, 2}, {2, 1}, {2, -1}, {1, -2}, {-1, -2}, {-2, -1}, {-2, 1}, {-1, 2}};
    for (int sq = 0; sq < 64; sq++) {
        if (sq == strToSquare("a1") || sq == strToSquare("h8")) continue;
        std::vector<std::pair<std::string, char>> place = {{"a1", 'K'}, {"h8", 'k'}};
        std::string name = std::string(1, char('a' + fileOf(sq))) + char('1' + rankOf(sq));
        place.push_back({name, 'N'});
        std::string fen = withSquares("8/8/8/8/8/8/8/8 w - - 0 1", place);
        BitBoard b;
        ASSERT_TRUE(b.setFromFEN(fen)) << fen;
        int count = 0;
        for (const auto &[df, dr] : offsets) {
            int f = fileOf(sq) + df, r = rankOf(sq) + dr;
            if (f < 0 || f > 7 || r < 0 || r > 7) continue;
            if (makeSquare(f, r) == strToSquare("a1")) continue;  // own king there
            count++;
        }
        EXPECT_EQ(Eval::mobility(b, WHITE).mg, (count - 4) * 4) << name;
        EXPECT_EQ(Eval::mobility(b, WHITE).eg, (count - 4) * 4) << name;
    }
}

// Phase: rook mobility weighs twice as much in the endgame (4 vs 2 per
// square), so the same extra squares count for more as material comes off.
TEST(Eval, MobilityRookWeighsMoreInTheEndgame) {
    BitBoard open, boxed;
    ASSERT_TRUE(open.setFromFEN("7k/8/8/8/3R4/8/8/K7 w - - 0 1"));
    ASSERT_TRUE(boxed.setFromFEN("7k/8/8/8/8/8/P7/RK6 w - - 0 1"));  // a1: 0 squares
    Eval::PawnScore o = Eval::mobility(open, WHITE), x = Eval::mobility(boxed, WHITE);
    EXPECT_EQ(o.mg - x.mg, 14 * 2);
    EXPECT_EQ(o.eg - x.eg, 14 * 4);
}

// Bishop pair, definition: a bishop on each square colour (a1 is dark).
TEST(Eval, BishopPairDefinition) {
    auto pair = [](const char *fen, Color side) {
        BitBoard b;
        EXPECT_TRUE(b.setFromFEN(fen)) << fen;
        return Eval::bishopPair(b, side);
    };
    // c1 (dark) + f1 (light): the pair.
    EXPECT_EQ(pair("4k3/8/8/8/8/8/8/2B1KB2 w - - 0 1", WHITE).mg, 25);
    EXPECT_EQ(pair("4k3/8/8/8/8/8/8/2B1KB2 w - - 0 1", WHITE).eg, 50);
    // c1 + e3, both dark (as after an underpromotion): no pair.
    EXPECT_EQ(pair("4k3/8/8/8/8/4B3/8/2B1K3 w - - 0 1", WHITE).eg, 0);
    // One bishop: no pair.
    EXPECT_EQ(pair("4k3/8/8/8/8/8/8/2B1K3 w - - 0 1", WHITE).eg, 0);
    // Three bishops, both colours present: one bonus, not more.
    EXPECT_EQ(pair("4k3/8/8/8/8/4B3/8/2B1KB2 w - - 0 1", WHITE).eg, 50);
    // Black: c8 (light) + f8 (dark).
    EXPECT_EQ(pair("2b1kb2/8/8/8/8/8/8/4K3 b - - 0 1", BLACK).eg, 50);
    // A side's pair says nothing about the other side.
    EXPECT_EQ(pair("2b1kb2/8/8/8/8/8/8/4K3 b - - 0 1", WHITE).eg, 0);
}

// Bishop pair, taper: worth twice as much in the endgame, so its blended
// contribution falls from 50 (phase 0) to 25 (phase 24) as material comes on.
TEST(Eval, BishopPairTapers) {
    BitBoard b;
    ASSERT_TRUE(b.setFromFEN("4k3/8/8/8/8/8/8/2B1KB2 w - - 0 1"));
    Eval::PawnScore p = Eval::bishopPair(b, WHITE);
    EXPECT_EQ(p.eg, 2 * p.mg);
    std::string line;
    int previous = INT32_MAX;
    for (int phase = 0; phase <= 24; phase += 4) {
        int blended = (p.mg * phase + p.eg * (24 - phase)) / 24;
        line += " " + std::to_string(blended);
        EXPECT_LT(blended, previous);
        previous = blended;
    }
    std::printf("  bishop pair, blended by phase 0..24:%s\n", line.c_str());
    EXPECT_EQ(previous, 25);
}

// Bishop pair at eval level: White with the pair vs. White with bishop
// and knight, Black identical, in an open ending (phase 2). The
// swap also changes material (330 vs 320), PST and mobility, so this
// asserts the sign and a size well clear of those, not an exact amount:
// the pair side must come out ahead by more than the 10 cp material edge.
TEST(Eval, BishopPairJudgment) {
    int pairSide = evalOf("4k3/p4pp1/8/8/8/8/P4PP1/2B1KB2 w - - 0 1");
    int bishopKnight = evalOf("4k3/p4pp1/8/8/8/8/P4PP1/2B1KN2 w - - 0 1");
    std::printf("  pair %d vs bishop+knight %d (difference %d)\n", pairSide, bishopKnight,
                pairSide - bishopKnight);
    EXPECT_GT(pairSide - bishopKnight, 10 + 20);
}

// Rooks on open files, definition: per rook, by its file -- open (no
// pawns) 20/10, half-open (no own pawn, an enemy pawn) 10/5, closed 0.
TEST(Eval, RookFileDefinition) {
    auto rooks = [](const char *fen, Color side) {
        BitBoard b;
        EXPECT_TRUE(b.setFromFEN(fen)) << fen;
        return Eval::rookFiles(b, side);
    };
    EXPECT_EQ(rooks("4k3/8/8/8/8/8/8/3RK3 w - - 0 1", WHITE).mg, 20);       // open
    EXPECT_EQ(rooks("4k3/8/8/8/8/8/8/3RK3 w - - 0 1", WHITE).eg, 10);
    EXPECT_EQ(rooks("4k3/8/3p4/8/8/8/8/3RK3 w - - 0 1", WHITE).mg, 10);     // half-open
    EXPECT_EQ(rooks("4k3/8/3p4/8/8/8/8/3RK3 w - - 0 1", WHITE).eg, 5);
    EXPECT_EQ(rooks("4k3/8/8/8/8/8/3P4/3RK3 w - - 0 1", WHITE).mg, 0);      // closed
    EXPECT_EQ(rooks("4k3/8/3p4/8/8/8/3P4/3RK3 w - - 0 1", WHITE).mg, 0);    // both: closed
    // Two rooks, one open and one closed; two on one open file (no extra
    // doubling bonus in v1).
    EXPECT_EQ(rooks("4k3/8/8/8/8/8/7P/3RK2R w - - 0 1", WHITE).mg, 20);
    EXPECT_EQ(rooks("4k3/8/8/8/8/3R4/8/3RK3 w - - 0 1", WHITE).mg, 40);
    // Black: rook e8, a white pawn on e4 -> half-open for Black.
    EXPECT_EQ(rooks("4r1k1/8/8/8/4P3/8/8/6K1 b - - 0 1", BLACK).mg, 10);
    EXPECT_EQ(rooks("4r1k1/8/8/8/4P3/8/8/6K1 b - - 0 1", WHITE).mg, 0);
}

// The case mobility can't see: a rook behind its own knight on an open
// file has few usable squares (mobility low) but still controls the file,
// so this term gives it the full open-file bonus.
TEST(Eval, RookFileBonusDoesNotDependOnBlockers) {
    BitBoard free, blocked;
    ASSERT_TRUE(free.setFromFEN("4k3/8/8/8/8/8/8/3RK3 w - - 0 1"));
    ASSERT_TRUE(blocked.setFromFEN("4k3/8/8/8/8/8/3N4/3RK3 w - - 0 1"));
    EXPECT_EQ(Eval::rookFiles(blocked, WHITE).mg, Eval::rookFiles(free, WHITE).mg);
    EXPECT_EQ(Eval::rookFiles(blocked, WHITE).mg, 20);
    // ...while the rook's mobility does drop: the free rook's whole d-file
    // and a1-c1 vs. only a1-c1 (the knight's own mobility is separate, so
    // compare against the knight alone).
    BitBoard knightOnly;
    ASSERT_TRUE(knightOnly.setFromFEN("4k3/8/8/8/8/8/3N4/4K3 w - - 0 1"));
    int rookMobilityBlocked = Eval::mobility(blocked, WHITE).mg - Eval::mobility(knightOnly, WHITE).mg;
    EXPECT_LT(rookMobilityBlocked, Eval::mobility(free, WHITE).mg);
}

// Taper: middlegame-weighted, exactly 2:1 for both open and half-open.
TEST(Eval, RookFileTapers) {
    BitBoard open, half;
    ASSERT_TRUE(open.setFromFEN("4k3/8/8/8/8/8/8/3RK3 w - - 0 1"));
    ASSERT_TRUE(half.setFromFEN("4k3/8/3p4/8/8/8/8/3RK3 w - - 0 1"));
    EXPECT_EQ(Eval::rookFiles(open, WHITE).mg, 2 * Eval::rookFiles(open, WHITE).eg);
    EXPECT_EQ(Eval::rookFiles(half, WHITE).mg, 2 * Eval::rookFiles(half, WHITE).eg);
}
