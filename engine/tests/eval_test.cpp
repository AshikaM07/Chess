// Weeks 9-10: the evaluation has no reference to match exactly -- changing
// the score is the point -- so it's tested two other ways (DESIGN.md,
// "Evaluation"): an exact colour-mirror symmetry, and textbook judgments
// that assert a sign and a sensible range, not exact values.
#include <gtest/gtest.h>
#include <algorithm>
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
// A difference of differences, so every other term cancels exactly: a
// white pawn passed (black pawn on b6) or not (black pawn on f6, ahead on
// an adjacent file), measured with the white pawn on e5 and again on e2,
// in otherwise identical positions as symmetric pairs of pieces come off
// from all pieces (phase 24) to bare kings (phase 0). The black pawns' PST,
// b6's own passer status and both king zones are the same within each
// pair, so what's left is (5th-rank bonus - 2nd-rank bonus) blended by
// phase: 25 - 5 = 20 in the middlegame, 60 - 10 = 50 in the endgame. It
// must rise steadily as material comes off.
//
// History: this first compared one passed/not-passed pair (blockers h7/d7).
// King safety 2 (an experiment, docs/LOG.md) broke that: an empty d7 opens
// the d-file into the black king's zone, so the pair also differed in king
// attack. The difference of
// differences is immune to that kind of leak from any later term.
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
    int previous = INT32_MIN, first = 0, last = 0;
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
        line += " phase " + std::to_string(phase) + ": " + std::to_string(diff) + ";";
        if (stage == 0) {
            first = diff;
            EXPECT_EQ(phase, 24);
        }
        if (stage == removals.size()) {
            last = diff;
            EXPECT_EQ(phase, 0);
        }
        EXPECT_GE(diff, previous) << "fell as material came off, at phase " << phase;
        previous = diff;
    }
    std::printf("  passed-bonus difference, 5th minus 2nd rank:%s\n", line.c_str());
    EXPECT_GT(first, 0);
    EXPECT_GT(last, 2 * first) << "the endgame value should dominate";
}

// King safety 1, v2: the shield at a square, on every file (v1 exempted
// d/e and the king learned to walk there), and the castling-rights gate.
TEST(Eval, ShieldV2Definition) {
    auto sq = [](const char *s) { return strToSquare(s); };
    EXPECT_EQ(Eval::shieldAt(WHITE, sq("g1"), squares({"f2", "g2", "h2"})), 0);
    EXPECT_EQ(Eval::shieldAt(WHITE, sq("g1"), squares({"f2", "g3", "h2"})), -10);
    EXPECT_EQ(Eval::shieldAt(WHITE, sq("g1"), squares({"f2", "h2"})), -25);
    // Edge king: the window is three files clamped inside the board, the
    // same as its neighbour's (h1 -> f/g/h), so stepping g1-h1 can't drop a
    // file from the count.
    EXPECT_EQ(Eval::shieldAt(WHITE, sq("h1"), squares({"g2", "h2"})), -25);  // f missing
    EXPECT_EQ(Eval::shieldAt(WHITE, sq("h1"), squares({"f2", "g2", "h2"})), 0);
    EXPECT_EQ(Eval::shieldAt(WHITE, sq("h1"), 0), -75);
    EXPECT_EQ(Eval::shieldAt(WHITE, sq("a1"), squares({"a2", "b2", "c2"})), 0);
    for (uint64_t pawns : {squares({"g2", "h2"}), squares({"f3", "g2"}), uint64_t{0}}) {
        EXPECT_EQ(Eval::shieldAt(WHITE, sq("h1"), pawns), Eval::shieldAt(WHITE, sq("g1"), pawns));
        EXPECT_EQ(Eval::shieldAt(BLACK, sq("a8"), pawns),
                  Eval::shieldAt(BLACK, sq("b8"), pawns));
    }
    // The centre is scored like any other file now.
    EXPECT_EQ(Eval::shieldAt(WHITE, sq("e1"), squares({"d2", "e2", "f2"})), 0);
    EXPECT_EQ(Eval::shieldAt(WHITE, sq("e1"), 0), -75);
    // c2 is directly in front of the c-file; d4 is too far (missing); e3 pushed.
    EXPECT_EQ(Eval::shieldAt(WHITE, sq("d1"), squares({"c2", "d4", "e3"})), 0 - 25 - 10);
    EXPECT_EQ(Eval::shieldAt(WHITE, sq("g3"), squares({"f4", "g4", "h4"})), 0);  // off its back rank
    EXPECT_EQ(Eval::shieldAt(BLACK, sq("g8"), squares({"f7", "g6", "h7"})), -10);
    EXPECT_EQ(Eval::shieldAt(BLACK, sq("e8"), squares({"d2", "e2", "f2"})), -75);  // wrong way

    auto shieldOf = [](const char *fen, Color side) {
        BitBoard b;
        EXPECT_TRUE(b.setFromFEN(fen)) << fen;
        return Eval::kingShield(b, side);
    };
    // King on e1 with an intact kingside: rights held -> best reachable (g1: 0);
    // rights gone -> the e1 square itself (d, e missing; f2 present: -50).
    EXPECT_EQ(shieldOf("r3k2r/8/8/8/8/8/5PPP/R3K2R w KQ - 0 1", WHITE), 0);
    EXPECT_EQ(shieldOf("r3k2r/8/8/8/8/8/5PPP/R3K2R w - - 0 1", WHITE), -50);
    // Only the queenside right: g1 isn't reachable, c1 is (-75), e1 is -50.
    EXPECT_EQ(shieldOf("r3k2r/8/8/8/8/8/5PPP/R3K2R w Q - 0 1", WHITE), -50);
    // Black, mirrored.
    EXPECT_EQ(shieldOf("r3k2r/5ppp/8/8/8/8/8/R3K2R b kq - 0 1", BLACK), 0);
    EXPECT_EQ(shieldOf("r3k2r/5ppp/8/8/8/8/8/R3K2R b - - 0 1", BLACK), -50);
}

// Continuity across files, as an exact decomposition: for every king file
// and several pawn layouts, the shield equals the sum of independently
// computed per-file scores over its window (three files clamped inside the
// board -- the king's file and its
// neighbours). Moving the king one file can then only change the score by
// the files entering and leaving the window -- no extra jump anywhere,
// in particular none at the c/d or e/f boundaries where v1 had its cliff.
TEST(Eval, ShieldV2IsContinuousAcrossFiles) {
    auto fileScore = [](int file, uint64_t pawns) {
        if (pawns & (uint64_t{1} << makeSquare(file, 1))) return 0;
        if (pawns & (uint64_t{1} << makeSquare(file, 2))) return -10;
        return -25;
    };
    const uint64_t layouts[] = {
        squares({"a2", "b2", "c2", "d2", "e2", "f2", "g2", "h2"}),
        squares({"a2", "b3", "c2", "d4", "e3", "f2", "g3", "h2"}),
        squares({"d2", "e2"}),
        squares({"f2", "g2", "h2"}),
        0,
    };
    for (uint64_t pawns : layouts) {
        std::string line;
        for (int file = 0; file < 8; file++) {
            int expected = 0;
            int start = std::clamp(file - 1, 0, 5);
            for (int f = start; f <= start + 2; f++)
                expected += fileScore(f, pawns);
            int actual = Eval::shieldAt(WHITE, makeSquare(file, 0), pawns);
            EXPECT_EQ(actual, expected) << "king on file " << file;
            line += " " + std::to_string(actual);
        }
        std::printf("  shield along the back rank a-h:%s\n", line.c_str());
    }
}

// Castling itself is neutral: when the castled square was the best one
// reachable, the shield score is the same just before and just after the
// castling move (rights held -> best reachable; castled -> that square).
TEST(Eval, ShieldV2CastlingIsNeutral) {
    struct Case {
        const char *fen, *castle;
        Color side;
    } cases[] = {
        {"r3k2r/8/8/8/8/8/5PPP/R3K2R w KQ - 0 1", "e1g1", WHITE},
        {"r3k2r/8/8/8/8/8/1PPP4/R3K2R w KQ - 0 1", "e1c1", WHITE},  // c1 covers b/c/d
        {"r3k2r/5ppp/8/8/8/8/8/R3K2R b kq - 0 1", "e8g8", BLACK},
        {"r3k2r/1ppp4/8/8/8/8/8/R3K2R b kq - 0 1", "e8c8", BLACK},
    };
    for (const Case &c : cases) {
        SCOPED_TRACE(std::string(c.fen) + " " + c.castle);
        BitBoard b;
        ASSERT_TRUE(b.setFromFEN(c.fen));
        int before = Eval::kingShield(b, c.side);
        bool found = false;
        for (const Move &m : b.generateLegalMoves()) {
            if (moveToUCI(m) != c.castle) continue;
            b.makeMove(m);
            found = true;
            break;
        }
        ASSERT_TRUE(found);
        EXPECT_EQ(Eval::kingShield(b, c.side), before);
        EXPECT_EQ(before, 0);  // the castled side's pawns are intact in each case
    }
}

// Phase fade at eval level, as for v1: castled king (no rights left)
// behind f2/g2/h2 vs. f2/g3/h2. 13 at phase 20 (shield 10 + PeSTO's 5,
// blended), falling to PeSTO's endgame-only 3 at phase 0.
TEST(Eval, ShieldV2FadesWithPhase) {
    const std::string intact = "rnbq1rk1/5ppp/8/8/8/8/5PPP/RNBQ1RK1 w - - 0 1";
    const std::string pushed = "rnbq1rk1/5ppp/8/8/8/6P1/5P1P/RNBQ1RK1 w - - 0 1";
    const std::vector<std::pair<std::string, std::string>> removals = {
        {"d1", "d8"}, {"a1", "a8"}, {"f1", "f8"}, {"c1", "c8"}, {"b1", "b8"},
    };
    std::vector<std::pair<std::string, char>> removed;
    std::string line;
    int previous = INT32_MAX, first = 0, last = 0;
    for (size_t stage = 0; stage <= removals.size(); stage++) {
        if (stage > 0) {
            removed.push_back({removals[stage - 1].first, '.'});
            removed.push_back({removals[stage - 1].second, '.'});
        }
        int diff = evalOf(withSquares(intact, removed)) - evalOf(withSquares(pushed, removed));
        line += " " + std::to_string(diff);
        if (stage == 0) first = diff;
        if (stage == removals.size()) last = diff;
        EXPECT_LE(diff, previous);
        previous = diff;
    }
    std::printf("  intact minus pushed shield by stage:%s\n", line.c_str());
    EXPECT_EQ(first, 13);
    EXPECT_EQ(last, 3);
}
