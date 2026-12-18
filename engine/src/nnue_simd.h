#pragma once
// The output layer's SIMD paths (DESIGN.md, "Four inference paths"): AVX2,
// WASM SIMD128, NEON. Each must give exactly forwardScalar's integer. Same
// arithmetic in every path: clamp each int16 lane to [0, QA], multiply by
// the int16 weight, sum pairs and lanes in int32 (no saturating adds; the
// export proves nothing overflows, so the order of additions can't matter).
//
// Header-only with internal linkage, so a test file built with other flags
// (the WASM unit tests get -msimd128; the engine doesn't, yet) can compare
// a path the engine itself isn't built with.
#include <cstdint>

#include "nnue.h"

// PLY_NNUE_FORCE_SCALAR (CMake -DPLY_NNUE_SCALAR=ON): no SIMD path, for
// measuring the scalar speed on a machine that has one.
#if defined(PLY_NNUE_FORCE_SCALAR)
#elif defined(__AVX2__)
#include <immintrin.h>
#define PLY_NNUE_SIMD "avx2"
#elif defined(__wasm_simd128__)
#include <wasm_simd128.h>
#define PLY_NNUE_SIMD "wasm-simd128"
#elif defined(__ARM_NEON)
#include <arm_neon.h>
#define PLY_NNUE_SIMD "neon"
#endif

namespace NNUE::Simd {

#ifdef PLY_NNUE_SIMD

// Sum over i of clamp(acc[i], 0, QA) * w[i], for kHidden lanes.
static inline int32_t dotClamped(const int16_t *acc, const int16_t *w) {
#if defined(__AVX2__)
    const __m256i zero = _mm256_setzero_si256();
    const __m256i qa = _mm256_set1_epi16(QA);
    __m256i sum = _mm256_setzero_si256();
    for (int i = 0; i < kHidden; i += 16) {
        __m256i a = _mm256_load_si256(reinterpret_cast<const __m256i *>(acc + i));
        a = _mm256_min_epi16(_mm256_max_epi16(a, zero), qa);
        const __m256i b = _mm256_load_si256(reinterpret_cast<const __m256i *>(w + i));
        sum = _mm256_add_epi32(sum, _mm256_madd_epi16(a, b));
    }
    __m128i s = _mm_add_epi32(_mm256_castsi256_si128(sum), _mm256_extracti128_si256(sum, 1));
    s = _mm_add_epi32(s, _mm_shuffle_epi32(s, 0x4E));
    s = _mm_add_epi32(s, _mm_shuffle_epi32(s, 0xB1));
    return _mm_cvtsi128_si32(s);
#elif defined(__wasm_simd128__)
    const v128_t zero = wasm_i16x8_splat(0);
    const v128_t qa = wasm_i16x8_splat(QA);
    v128_t sum = wasm_i32x4_splat(0);
    for (int i = 0; i < kHidden; i += 8) {
        v128_t a = wasm_v128_load(acc + i);
        a = wasm_i16x8_min(wasm_i16x8_max(a, zero), qa);
        const v128_t b = wasm_v128_load(w + i);
        sum = wasm_i32x4_add(sum, wasm_i32x4_dot_i16x8(a, b));
    }
    return wasm_i32x4_extract_lane(sum, 0) + wasm_i32x4_extract_lane(sum, 1) +
           wasm_i32x4_extract_lane(sum, 2) + wasm_i32x4_extract_lane(sum, 3);
#elif defined(__ARM_NEON)
    const int16x8_t zero = vdupq_n_s16(0);
    const int16x8_t qa = vdupq_n_s16(QA);
    int32x4_t sum = vdupq_n_s32(0);
    for (int i = 0; i < kHidden; i += 8) {
        int16x8_t a = vld1q_s16(acc + i);
        a = vminq_s16(vmaxq_s16(a, zero), qa);
        const int16x8_t b = vld1q_s16(w + i);
        sum = vmlal_s16(sum, vget_low_s16(a), vget_low_s16(b));
        sum = vmlal_s16(sum, vget_high_s16(a), vget_high_s16(b));
    }
    return vaddvq_s32(sum);
#endif
}

static inline int32_t forward(const Network &net, const Accumulator &acc, Color stm) {
    return dotClamped(acc.v[stm].data(), net.w2.data()) +
           dotClamped(acc.v[stm ^ 1].data(), net.w2.data() + kHidden) + net.b2;
}

#endif  // PLY_NNUE_SIMD

}  // namespace NNUE::Simd
