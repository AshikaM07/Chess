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

// Isolated pawns. Pawn-only judgments use pawnStructure() directly; the
// full-eval one compares c2+e2 (both isolated) with c2+d2 (connected) in a
// pawn ending -- PeSTO's endgame table actually rates c2+e2 slightly
// higher (21 vs 18), so the eval only prefers the connected pair if the
// term is doing its job.
TEST(Eval, IsolatedPawnJudgments) {
    auto bb = [](std::initializer_list<const char *> squares) {
        uint64_t b = 0;
        for (const char *s : squares) b |= uint64_t{1} << strToSquare(s);
        return b;
    };
    Eval::PawnScore twoIsolated = Eval::pawnStructure(bb({"c2", "e2"}), 0);
    Eval::PawnScore connected = Eval::pawnStructure(bb({"c2", "d2"}), 0);
    Eval::PawnScore oneIsolated = Eval::pawnStructure(bb({"a2", "c2", "d2"}), 0);
    EXPECT_LT(twoIsolated.eg, oneIsolated.eg);
    EXPECT_LT(oneIsolated.eg, connected.eg);
    EXPECT_LT(twoIsolated.mg, connected.mg);
    EXPECT_EQ(connected.mg, 0);  // no isolated pawn, no penalty
    // An isolated queen pawn counts once per pawn on its file.
    EXPECT_LT(Eval::pawnStructure(bb({"d4", "d3"}), 0).eg, Eval::pawnStructure(bb({"d4"}), 0).eg);
    // Black's isolated pawns help White.
    EXPECT_GT(Eval::pawnStructure(0, bb({"a7", "c7"})).eg, 0);

    EXPECT_GT(evalOf("4k3/8/8/8/8/8/2PP4/4K3 w - - 0 1") - evalOf("4k3/8/8/8/8/8/2P1P3/4K3 w - - 0 1"),
              10);
}
