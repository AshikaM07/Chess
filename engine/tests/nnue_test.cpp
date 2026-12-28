// NNUE inference (src/nnue.h): the SIMD path equals scalar exactly,
// incremental updates equal a refresh, colour symmetry, and the file loader.
// Random nets with weights across the whole quantized range, so the clamp
// is exercised on both sides. (C++ = PyTorch is tools/nnue/test_export.py
// and compare.py.)
#include <gtest/gtest.h>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include "../src/bitboard.h"
#include "../src/nnue.h"
#include "../src/nnue_simd.h"

namespace {

struct Rng {
    uint64_t s;
    uint64_t next() {
        s ^= s << 13;
        s ^= s >> 7;
        s ^= s << 17;
        return s;
    }
    int range(int lo, int hi) { return lo + static_cast<int>(next() % static_cast<uint64_t>(hi - lo + 1)); }
};

// w2Max: up to 16,000 keeps 2 x 256 x 255 x |w2| + |b2| inside int32 (the
// export refuses anything that could pass it); kLargeW2 scales that to the
// build's hidden size (8,000 at 512).
constexpr int kLargeW2 = std::min(16000, 16000 * 256 / NNUE::kHidden);
std::unique_ptr<NNUE::Network> randomNet(uint64_t seed, int w2Max = 127) {
    Rng r{seed};
    auto net = std::make_unique<NNUE::Network>();
    for (auto &x : net->w1) x = static_cast<int16_t>(r.range(-127, 127));
    for (auto &x : net->b1) x = static_cast<int16_t>(r.range(-200, 400));
    for (auto &x : net->w2) x = static_cast<int16_t>(r.range(-w2Max, w2Max));
    net->b2 = r.range(-100000, 100000);
    return net;
}

// Positions from deterministic random playouts.
std::vector<std::string> playoutFens(int count, uint64_t seed) {
    Rng r{seed};
    std::vector<std::string> fens;
    while (static_cast<int>(fens.size()) < count) {
        BitBoard b;
        b.setStartPos();
        for (int ply = 0; ply < 160 && static_cast<int>(fens.size()) < count; ply++) {
            const std::vector<Move> moves = b.generateLegalMoves();
            if (moves.empty()) break;
            fens.push_back(b.toFEN());
            b.makeMove(moves[r.next() % moves.size()]);
        }
    }
    return fens;
}

TEST(Nnue, SimdEqualsScalar) {
#ifndef PLY_NNUE_SIMD
    GTEST_SKIP() << "no SIMD path in this build";
#else
    for (uint64_t seed : {1ULL, 2ULL, 3ULL}) {
        const auto net = randomNet(seed, seed == 3 ? kLargeW2 : 127);
        int clampedLow = 0, clampedHigh = 0;
        for (const std::string &fen : playoutFens(seed == 1 ? 10000 : 1000, seed * 77)) {
            BitBoard b;
            ASSERT_TRUE(b.setFromFEN(fen));
            NNUE::Accumulator acc;
            NNUE::refresh(*net, b, acc);
            for (int c = 0; c < 2; c++) {
                const Color stm = static_cast<Color>(c);
                ASSERT_EQ(NNUE::Simd::forward(*net, acc, stm), NNUE::forwardScalar(*net, acc, stm))
                    << PLY_NNUE_SIMD << " " << fen;
            }
            for (int16_t v : acc.v[0]) clampedLow += v < 0, clampedHigh += v > NNUE::QA;
        }
        EXPECT_GT(clampedLow, 0);
        EXPECT_GT(clampedHigh, 0);
    }
    // The engine itself runs this path (the WASM build has -msimd128 throughout).
    EXPECT_STREQ(NNUE::simdPath(), PLY_NNUE_SIMD);
#endif
}

// Applying a move's piece changes to the parent's accumulator gives the
// child's refreshed accumulator, for every move kind (captures, castling,
// en passant, promotions show up in long random playouts).
TEST(Nnue, IncrementalEqualsRefresh) {
    const auto net = randomNet(9);
    Rng r{4242};
    int moves = 0;
    for (int game = 0; game < 60; game++) {
        BitBoard b;
        b.setStartPos();
        NNUE::Accumulator acc;
        NNUE::refresh(*net, b, acc);
        for (int ply = 0; ply < 200; ply++) {
            const std::vector<Move> legal = b.generateLegalMoves();
            if (legal.empty()) break;
            Piece before[64];
            for (int s = 0; s < 64; s++) before[s] = b.pieceAt(static_cast<Square>(s));
            b.makeMove(legal[r.next() % legal.size()]);
            for (int s = 0; s < 64; s++) {
                const Piece after = b.pieceAt(static_cast<Square>(s));
                if (after == before[s]) continue;
                if (before[s] != NO_PIECE) NNUE::removePiece(*net, acc, before[s], s);
                if (after != NO_PIECE) NNUE::addPiece(*net, acc, after, s);
            }
            // With king buckets, a king in another bucket rebuilds its half
            // (as BitBoard::makeMove does).
            for (Color c : {WHITE, BLACK})
                if (NNUE::kingBucket(c, b.kingSquare(c)) != acc.bucket[c]) NNUE::refreshPerspective(*net, b, acc, c);
            NNUE::Accumulator fresh;
            NNUE::refresh(*net, b, fresh);
            ASSERT_EQ(acc.v, fresh.v) << b.toFEN();
            moves++;
        }
    }
    EXPECT_GT(moves, 5000);
}

// The same position with the colours swapped (board mirrored top to bottom,
// the other side to move) evaluates the same: the two perspectives are
// built the same way.
std::string mirrorFen(const std::string &fen) {
    std::istringstream in(fen);
    std::string board, stm, castling, ep, half, full;
    in >> board >> stm >> castling >> ep >> half >> full;
    std::vector<std::string> ranks;
    std::stringstream bs(board);
    for (std::string r; std::getline(bs, r, '/');) ranks.push_back(r);
    std::string out;
    for (int i = 7; i >= 0; i--) {
        for (char &c : ranks[i]) c = std::isupper(static_cast<unsigned char>(c)) ? std::tolower(c) : std::toupper(c);
        out += ranks[i] + (i ? "/" : "");
    }
    std::string cas;
    for (char c : castling) cas += c == '-' ? '-' : (std::isupper(static_cast<unsigned char>(c)) ? std::tolower(c) : std::toupper(c));
    std::string casSorted;
    for (char c : std::string("KQkq"))
        if (cas.find(c) != std::string::npos) casSorted += c;
    if (casSorted.empty()) casSorted = "-";
    if (ep != "-") ep[1] = ep[1] == '3' ? '6' : '3';
    return out + " " + (stm == "w" ? "b" : "w") + " " + casSorted + " " + ep + " " + half + " " + full;
}

TEST(Nnue, ColourSymmetry) {
    const auto net = randomNet(5);
    for (const std::string &fen : playoutFens(2000, 31)) {
        BitBoard a, b;
        ASSERT_TRUE(a.setFromFEN(fen));
        ASSERT_TRUE(b.setFromFEN(mirrorFen(fen))) << mirrorFen(fen);
        ASSERT_EQ(NNUE::evaluate(*net, a), NNUE::evaluate(*net, b)) << fen;
    }
}

std::vector<uint8_t> serialize(const NNUE::Network &net) {
    std::vector<uint8_t> out(8);
    std::memcpy(out.data(), "PLYNNUE1", 8);
    auto put32 = [&out](uint32_t v) { for (int i = 0; i < 4; i++) out.push_back(static_cast<uint8_t>(v >> (8 * i))); };
    auto put16 = [&out](int16_t v) { out.push_back(static_cast<uint8_t>(v)); out.push_back(static_cast<uint8_t>(static_cast<uint16_t>(v) >> 8)); };
    for (int v : {NNUE::kVersion, NNUE::kInputs, NNUE::kHidden, NNUE::QA, NNUE::QB, NNUE::kScale}) put32(static_cast<uint32_t>(v));
    for (int16_t v : net.w1) put16(v);
    for (int16_t v : net.b1) put16(v);
    for (int16_t v : net.w2) put16(v);
    put32(static_cast<uint32_t>(net.b2));
    return out;
}

TEST(Nnue, LoadsItsOwnFormat) {
    const auto net = randomNet(11);
    const std::vector<uint8_t> bytes = serialize(*net);
    ASSERT_EQ(bytes.size(), static_cast<size_t>(NNUE::kFileBytes));
    std::string error;
    const auto loaded = NNUE::load(bytes, error);
    ASSERT_TRUE(loaded) << error;
    EXPECT_EQ(loaded->w1, net->w1);
    EXPECT_EQ(loaded->b1, net->b1);
    EXPECT_EQ(loaded->w2, net->w2);
    EXPECT_EQ(loaded->b2, net->b2);
}

TEST(Nnue, RejectsBadFiles) {
    const std::vector<uint8_t> good = serialize(*randomNet(12));
    std::string error;
    std::vector<uint8_t> shorter(good.begin(), good.end() - 1);
    EXPECT_FALSE(NNUE::load(shorter, error));
    std::vector<uint8_t> magic = good;
    magic[0] = 'X';
    EXPECT_FALSE(NNUE::load(magic, error));
    std::vector<uint8_t> hidden = good;
    for (int i = 0; i < 4; i++) hidden[8 + 2 * 4 + i] = 0;  // hidden = 0 instead of kHidden
    EXPECT_FALSE(NNUE::load(hidden, error));
    EXPECT_NE(error.find("hidden"), std::string::npos) << error;
}

TEST(Nnue, FeatureIndexMirrorsForBlack) {
    // A white pawn on e2 is "our pawn on e2" for White and "their pawn on
    // e7" for Black.
    EXPECT_EQ(NNUE::featureIndex(WHITE, WHITE_PAWN, 12), 0 * 64 + 12);
    EXPECT_EQ(NNUE::featureIndex(BLACK, WHITE_PAWN, 12), 6 * 64 + 52);
    EXPECT_EQ(NNUE::featureIndex(BLACK, BLACK_KING, 60), 5 * 64 + 4);
    EXPECT_EQ(NNUE::featureIndex(WHITE, BLACK_KING, 60), 11 * 64 + 60);
}

// King buckets (experiment 3, DESIGN.md). The mapping and the feature
// offsets are checked in every build; with 1 bucket everything is bucket 0
// and the net file is version 1, as before.
TEST(Nnue, KingBuckets) {
    if constexpr (NNUE::kBuckets == 1) {
        for (int sq = 0; sq < 64; sq++) {
            EXPECT_EQ(NNUE::kingBucket(WHITE, sq), 0);
            EXPECT_EQ(NNUE::kingBucket(BLACK, sq), 0);
        }
        EXPECT_EQ(NNUE::kVersion, 1);
        EXPECT_EQ(NNUE::kInputs, 768);
    } else {
        // White: a1-d1 = 0, e1-h1 = 1, ranks 2-3 = 2, ranks 4-8 = 3.
        EXPECT_EQ(NNUE::kingBucket(WHITE, 0), 0);   // a1
        EXPECT_EQ(NNUE::kingBucket(WHITE, 2), 0);   // c1
        EXPECT_EQ(NNUE::kingBucket(WHITE, 3), 0);   // d1
        EXPECT_EQ(NNUE::kingBucket(WHITE, 4), 1);   // e1
        EXPECT_EQ(NNUE::kingBucket(WHITE, 6), 1);   // g1
        EXPECT_EQ(NNUE::kingBucket(WHITE, 12), 2);  // e2
        EXPECT_EQ(NNUE::kingBucket(WHITE, 23), 2);  // h3
        EXPECT_EQ(NNUE::kingBucket(WHITE, 24), 3);  // a4
        EXPECT_EQ(NNUE::kingBucket(WHITE, 60), 3);  // e8
        // Black, mirrored: e8 is its "e1", d7 its "d2".
        EXPECT_EQ(NNUE::kingBucket(BLACK, 60), 1);  // e8
        EXPECT_EQ(NNUE::kingBucket(BLACK, 58), 0);  // c8
        EXPECT_EQ(NNUE::kingBucket(BLACK, 51), 2);  // d7
        EXPECT_EQ(NNUE::kingBucket(BLACK, 4), 3);   // e1
        EXPECT_EQ(NNUE::kVersion, 2);
        EXPECT_EQ(NNUE::kInputs, 4 * 768);
        for (int b = 0; b < 4; b++)
            EXPECT_EQ(NNUE::featureIndex(BLACK, WHITE_PAWN, 12, b), b * 768 + 6 * 64 + 52);
    }
}

// Make and unmake against a refresh from scratch, on a random net, from
// positions where kings castle both ways and walk across the buckets: the
// halves and the buckets they were built for must equal the refresh's.
TEST(Nnue, BoardStackEqualsRefreshWithKingMoves) {
    const auto net = randomNet(21);
    const char *starts[] = {
        "r3k2r/pppq1ppp/2npbn2/2b1p3/2B1P3/2NPBN2/PPPQ1PPP/R3K2R w KQkq - 0 1",
        "r3k2r/8/8/8/8/8/8/R3K2R b KQkq - 0 1",
        "4k3/pp4pp/8/8/8/8/PP4PP/4K3 w - - 0 1",
        "8/2k5/8/3p4/3P4/8/5K2/8 w - - 0 1",
    };
    Rng r{77};
    int castles = 0, bucketChanges = 0;
    for (const char *fen : starts) {
        for (int game = 0; game < 10; game++) {
            BitBoard b;
            ASSERT_TRUE(b.setFromFEN(fen));
            b.attachNet(net.get());
            int made = 0;
            for (int ply = 0; ply < 120; ply++) {
                const std::vector<Move> legal = b.generateLegalMoves();
                if (legal.empty()) break;
                const Move m = legal[r.next() % legal.size()];
                const Color side = b.sideToMove();
                const int before = b.accumulator().bucket[side];
                castles += m.flag() == KING_CASTLE || m.flag() == QUEEN_CASTLE;
                b.makeMove(m);
                made++;
                bucketChanges += b.accumulator().bucket[side] != before;
                NNUE::Accumulator fresh;
                NNUE::refresh(*net, b, fresh);
                ASSERT_EQ(b.accumulator().v, fresh.v) << "after " << moveToUCI(m) << ": " << b.toFEN();
                ASSERT_EQ(b.accumulator().bucket, fresh.bucket) << b.toFEN();
            }
            for (; made > 0; made--) {
                b.unmakeMove();
                NNUE::Accumulator fresh;
                NNUE::refresh(*net, b, fresh);
                ASSERT_EQ(b.accumulator().v, fresh.v) << "after unmake: " << b.toFEN();
                ASSERT_EQ(b.accumulator().bucket, fresh.bucket) << b.toFEN();
            }
        }
    }
    EXPECT_GT(castles, 0);
    if constexpr (NNUE::kBuckets > 1) EXPECT_GT(bucketChanges, 20);
    else EXPECT_EQ(bucketChanges, 0);
}

}  // namespace
