#pragma once
// NNUE evaluation (DESIGN.md, Phase 4): 768 -> 256 (shared, two
// perspectives) -> 512 -> clipped ReLU -> 1, integer inference.
//
// Net file (written by tools/nnue/export.py; all little-endian):
//   bytes 0-7    "PLYNNUE1"
//   6 x uint32   version (1; 2 for a king-bucketed net), inputs (768 x the
//                bucket count), hidden (256), QA (255), QB (256), output
//                scale (400)
//   int16        W1[inputs][256] feature-major: row f is feature f's column
//                               of the accumulator, at scale QA
//   int16        b1[256]        at QA
//   int16        w2[512]        side to move's half first, at QB
//   int32        b2             at QA * QB
#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "types.h"

class BitBoard;

namespace NNUE {

// King buckets (experiment 3, DESIGN.md): 1 in every shipped build, 4 only
// for the experiment (CMake -DPLY_NNUE_BUCKETS=4). With 4, each perspective's
// 768 features are repeated per bucket of its own king's square.
#ifndef PLY_NNUE_BUCKETS
#define PLY_NNUE_BUCKETS 1
#endif
constexpr int kBuckets = PLY_NNUE_BUCKETS;
static_assert(kBuckets == 1 || kBuckets == 4, "1 (no buckets) or 4");
constexpr int kInputs = 768 * kBuckets;
// The header's version: 1 for the plain 768 net (unchanged), 2 for the
// 4-bucket layout below.
constexpr int kVersion = kBuckets == 1 ? 1 : 2;
// 256 in every shipped build; 128 and 512 only for the hidden-size
// experiment (CMake -DPLY_NNUE_HIDDEN=..., DESIGN.md "Experiments").
#ifndef PLY_NNUE_HIDDEN
#define PLY_NNUE_HIDDEN 256
#endif
constexpr int kHidden = PLY_NNUE_HIDDEN;
static_assert(kHidden % 16 == 0 && kHidden >= 16, "the SIMD paths step 16 lanes at a time");
constexpr int QA = 255;
// 256, not the 64 first designed: at 64 the rounding of w2 cost the pilot
// net 5.2 cp on average (DESIGN.md, "Quantization").
constexpr int QB = 256;
constexpr int kScale = 400;
constexpr int kFileBytes = 8 + 6 * 4 + (kInputs * kHidden + kHidden + 2 * kHidden) * 2 + 4;

struct Network {
    alignas(64) std::array<int16_t, kInputs * kHidden> w1;
    alignas(64) std::array<int16_t, kHidden> b1;
    alignas(64) std::array<int16_t, 2 * kHidden> w2;
    int32_t b2 = 0;
};

// Parses a net file's bytes; returns nullptr and sets `error` if invalid.
std::unique_ptr<Network> load(const std::vector<uint8_t> &bytes, std::string &error);
std::unique_ptr<Network> loadFile(const std::string &path, std::string &error);

// The bucket of `perspective`'s own king on `kingSquare`, the board mirrored
// for Black as for the features: 0 = rank 1 files a-d, 1 = rank 1 files e-h,
// 2 = ranks 2-3, 3 = ranks 4-8. Always 0 without buckets.
inline int kingBucket(Color perspective, int kingSquare) {
    if constexpr (kBuckets == 1) {
        (void)perspective, (void)kingSquare;
        return 0;
    } else {
        const int sq = perspective == WHITE ? kingSquare : kingSquare ^ 56;
        const int rank = sq / 8, file = sq % 8;
        if (rank == 0) return file < 4 ? 0 : 1;
        return rank <= 2 ? 2 : 3;
    }
}

// Feature index of `piece` on `square` seen from `perspective`: "our"
// pieces first, the board mirrored (square ^ 56) for Black, in the block of
// that perspective's king bucket.
inline int featureIndex(Color perspective, Piece piece, int square, int bucket = 0) {
    const int colour = piece / 6, type = piece % 6;
    const int rel = (colour == static_cast<int>(perspective)) ? 0 : 1;
    const int sq = perspective == WHITE ? square : square ^ 56;
    return bucket * 768 + (rel * 6 + type) * 64 + sq;
}

struct Accumulator {
    // [perspective][neuron]: WHITE's, then BLACK's.
    alignas(64) std::array<std::array<int16_t, kHidden>, 2> v;
    // The king bucket each perspective's half was built for.
    std::array<int8_t, 2> bucket{0, 0};
};

// From scratch: b1 plus every active feature's row, both perspectives.
void refresh(const Network &net, const BitBoard &board, Accumulator &acc);
// One perspective from scratch (a king moved into another bucket).
void refreshPerspective(const Network &net, const BitBoard &board, Accumulator &acc, Color perspective);
// Incremental: one piece added to / removed from `square`, both perspectives,
// each in the bucket its half was built for.
void addPiece(const Network &net, Accumulator &acc, Piece piece, int square);
void removePiece(const Network &net, Accumulator &acc, Piece piece, int square);
// Both at once: `piece` from `from` to `to` (one pass over the accumulator).
void movePiece(const Network &net, Accumulator &acc, Piece piece, int from, int to);

// The output layer on an accumulator: the raw int32 at scale QA * QB, from
// the side to move's point of view. forwardScalar is the reference;
// forward uses the build's SIMD path (simdPath() names it) when there is one.
int32_t forwardScalar(const Network &net, const Accumulator &acc, Color stm);
int32_t forward(const Network &net, const Accumulator &acc, Color stm);
const char *simdPath();

// Raw output -> centipawns (truncated toward zero, as the Python reference).
inline int toCentipawns(int32_t raw) {
    return static_cast<int>(static_cast<int64_t>(raw) * kScale / (QA * QB));
}

// From scratch: refresh + forward, in centipawns, side to move's view.
int evaluate(const Network &net, const BitBoard &board);

// The net built into this binary (engine/nets/, embedded by CMake;
// DESIGN.md, "NNUE in the search"), parsed once on first use; nullptr in a
// build without one (the website's ply.wasm). embeddedName() is its file
// name, or "" without one.
const Network *embedded();
const char *embeddedName();

}  // namespace NNUE
