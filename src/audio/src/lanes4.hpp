// SPDX-License-Identifier: AGPL-3.0-or-later
// Four floats worked at once (ADR-0345): SSE2 on x86-64, NEON on ARM64, plain
// arrays elsewhere or when GHOSTNOTE_LANES_SCALAR is defined (to measure the
// lanes against plain code). The same arithmetic in each, lane by lane, so a
// result does not depend on which is built.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#if !defined(GHOSTNOTE_LANES_SCALAR) &&                                                            \
    (defined(__SSE2__) || defined(_M_X64) || defined(_M_AMD64) ||                                  \
     (defined(_M_IX86_FP) && _M_IX86_FP >= 2))
#include <emmintrin.h>
#define GHOSTNOTE_F4_SSE2 1
#elif !defined(GHOSTNOTE_LANES_SCALAR) &&                                                          \
    (defined(__ARM_NEON) || defined(__aarch64__) || defined(_M_ARM64))
#include <arm_neon.h>
#define GHOSTNOTE_F4_NEON 1
#endif

namespace ghostnote::audio::detail::f4 {

#if defined(GHOSTNOTE_F4_SSE2)

/// Four floats in one register.
struct F4 {
    __m128 v;
};

/// The name of the lanes built, for the benchmarks' reports.
inline constexpr const char* kLanes = "sse2";

/// Four floats from `p`, 16-byte aligned.
[[nodiscard]] inline F4 load(const float* p) noexcept {
    return {_mm_load_ps(p)};
}
/// Stores `a` at `p`, 16-byte aligned.
inline void store(float* p, F4 a) noexcept {
    _mm_store_ps(p, a.v);
}
/// Four floats from `p`, aligned or not.
[[nodiscard]] inline F4 loadu(const float* p) noexcept {
    return {_mm_loadu_ps(p)};
}
/// Four whole numbers of 16 bits from `p`, aligned or not.
[[nodiscard]] inline F4 loadu(const std::int16_t* p) noexcept {
    const __m128i four = _mm_loadl_epi64(reinterpret_cast<const __m128i*>(p));
    return {_mm_cvtepi32_ps(_mm_srai_epi32(_mm_unpacklo_epi16(four, four), 16))};
}
/// Stores `a` at `p`, aligned or not.
inline void storeu(float* p, F4 a) noexcept {
    _mm_storeu_ps(p, a.v);
}
/// `x` in every lane.
[[nodiscard]] inline F4 all(float x) noexcept {
    return {_mm_set1_ps(x)};
}
[[nodiscard]] inline F4 operator+(F4 a, F4 b) noexcept {
    return {_mm_add_ps(a.v, b.v)};
}
[[nodiscard]] inline F4 operator-(F4 a, F4 b) noexcept {
    return {_mm_sub_ps(a.v, b.v)};
}
[[nodiscard]] inline F4 operator*(F4 a, F4 b) noexcept {
    return {_mm_mul_ps(a.v, b.v)};
}
[[nodiscard]] inline F4 operator/(F4 a, F4 b) noexcept {
    return {_mm_div_ps(a.v, b.v)};
}
/// Each lane of `a`, or 0 where its magnitude is below `tiny` (ADR-0340: a
/// state that would turn denormal is silence).
[[nodiscard]] inline F4 flushed(F4 a, F4 tiny) noexcept {
    const __m128 magnitude = _mm_andnot_ps(_mm_set1_ps(-0.0f), a.v);
    return {_mm_and_ps(a.v, _mm_cmpge_ps(magnitude, tiny.v))};
}
/// (a1, a0, a3, a2): neighbours swapped.
[[nodiscard]] inline F4 swapPairs(F4 a) noexcept {
    return {_mm_shuffle_ps(a.v, a.v, _MM_SHUFFLE(2, 3, 0, 1))};
}
/// (a2, a3, a0, a1): halves swapped.
[[nodiscard]] inline F4 swapHalves(F4 a) noexcept {
    return {_mm_shuffle_ps(a.v, a.v, _MM_SHUFFLE(1, 0, 3, 2))};
}
/// a0 + a1 + a2 + a3, summed as (a0 + a2) + (a1 + a3).
[[nodiscard]] inline float sum(F4 a) noexcept {
    const __m128 halves = _mm_add_ps(a.v, _mm_movehl_ps(a.v, a.v));
    return _mm_cvtss_f32(_mm_add_ss(halves, _mm_shuffle_ps(halves, halves, 1)));
}
/// (a, b, c, d).
[[nodiscard]] inline F4 of(float a, float b, float c, float d) noexcept {
    return {_mm_setr_ps(a, b, c, d)};
}
/// a0.
[[nodiscard]] inline float first(F4 a) noexcept {
    return _mm_cvtss_f32(a.v);
}
/// Turns the four rows into the four columns: `a` holds every first lane.
inline void transpose(F4& a, F4& b, F4& c, F4& d) noexcept {
    _MM_TRANSPOSE4_PS(a.v, b.v, c.v, d.v);
}
/// Bit i set where lane i is zero (either sign).
[[nodiscard]] inline unsigned zeros(F4 a) noexcept {
    return static_cast<unsigned>(_mm_movemask_ps(_mm_cmpeq_ps(a.v, _mm_setzero_ps())));
}
/// Each lane's magnitude.
[[nodiscard]] inline F4 magnitude(F4 a) noexcept {
    return {_mm_and_ps(a.v, _mm_castsi128_ps(_mm_set1_epi32(0x7FFF'FFFF)))};
}
/// The larger of `a` and `b`, lane by lane.
[[nodiscard]] inline F4 larger(F4 a, F4 b) noexcept {
    return {_mm_max_ps(a.v, b.v)};
}
/// The largest lane.
[[nodiscard]] inline float largest(F4 a) noexcept {
    const __m128 halves = _mm_max_ps(a.v, _mm_movehl_ps(a.v, a.v));
    return _mm_cvtss_f32(_mm_max_ss(halves, _mm_shuffle_ps(halves, halves, 1)));
}

#elif defined(GHOSTNOTE_F4_NEON)

struct F4 {
    float32x4_t v;
};

inline constexpr const char* kLanes = "neon";

[[nodiscard]] inline F4 load(const float* p) noexcept {
    return {vld1q_f32(p)};
}
inline void store(float* p, F4 a) noexcept {
    vst1q_f32(p, a.v);
}
[[nodiscard]] inline F4 loadu(const float* p) noexcept {
    return {vld1q_f32(p)};
}
[[nodiscard]] inline F4 loadu(const std::int16_t* p) noexcept {
    return {vcvtq_f32_s32(vmovl_s16(vld1_s16(p)))};
}
inline void storeu(float* p, F4 a) noexcept {
    vst1q_f32(p, a.v);
}
[[nodiscard]] inline F4 all(float x) noexcept {
    return {vdupq_n_f32(x)};
}
[[nodiscard]] inline F4 operator+(F4 a, F4 b) noexcept {
    return {vaddq_f32(a.v, b.v)};
}
[[nodiscard]] inline F4 operator-(F4 a, F4 b) noexcept {
    return {vsubq_f32(a.v, b.v)};
}
[[nodiscard]] inline F4 operator*(F4 a, F4 b) noexcept {
    return {vmulq_f32(a.v, b.v)};
}
[[nodiscard]] inline F4 operator/(F4 a, F4 b) noexcept {
    return {vdivq_f32(a.v, b.v)};
}
[[nodiscard]] inline F4 flushed(F4 a, F4 tiny) noexcept {
    const uint32x4_t keep = vcgeq_f32(vabsq_f32(a.v), tiny.v);
    return {vreinterpretq_f32_u32(vandq_u32(vreinterpretq_u32_f32(a.v), keep))};
}
[[nodiscard]] inline F4 swapPairs(F4 a) noexcept {
    return {vrev64q_f32(a.v)};
}
[[nodiscard]] inline F4 swapHalves(F4 a) noexcept {
    return {vextq_f32(a.v, a.v, 2)};
}
[[nodiscard]] inline float sum(F4 a) noexcept {
    const float32x2_t halves = vadd_f32(vget_low_f32(a.v), vget_high_f32(a.v));
    return vget_lane_f32(halves, 0) + vget_lane_f32(halves, 1);
}
[[nodiscard]] inline F4 of(float a, float b, float c, float d) noexcept {
    const std::array<float, 4> lanes{a, b, c, d};
    return {vld1q_f32(lanes.data())};
}
[[nodiscard]] inline float first(F4 a) noexcept {
    return vgetq_lane_f32(a.v, 0);
}
inline void transpose(F4& a, F4& b, F4& c, F4& d) noexcept {
    const float32x4x2_t ab = vtrnq_f32(a.v, b.v); // (a0 b0 a2 b2), (a1 b1 a3 b3)
    const float32x4x2_t cd = vtrnq_f32(c.v, d.v);
    a.v = vcombine_f32(vget_low_f32(ab.val[0]), vget_low_f32(cd.val[0]));
    b.v = vcombine_f32(vget_low_f32(ab.val[1]), vget_low_f32(cd.val[1]));
    c.v = vcombine_f32(vget_high_f32(ab.val[0]), vget_high_f32(cd.val[0]));
    d.v = vcombine_f32(vget_high_f32(ab.val[1]), vget_high_f32(cd.val[1]));
}
[[nodiscard]] inline unsigned zeros(F4 a) noexcept {
    const uint32x4_t zero = vceqq_f32(a.v, vdupq_n_f32(0.0f));
    return (vgetq_lane_u32(zero, 0) & 1U) | (vgetq_lane_u32(zero, 1) & 2U) |
           (vgetq_lane_u32(zero, 2) & 4U) | (vgetq_lane_u32(zero, 3) & 8U);
}
[[nodiscard]] inline F4 magnitude(F4 a) noexcept {
    return {vabsq_f32(a.v)};
}
[[nodiscard]] inline F4 larger(F4 a, F4 b) noexcept {
    return {vmaxq_f32(a.v, b.v)};
}
[[nodiscard]] inline float largest(F4 a) noexcept {
    const float32x2_t halves = vpmax_f32(vget_low_f32(a.v), vget_high_f32(a.v));
    return vget_lane_f32(vpmax_f32(halves, halves), 0);
}

#else

struct F4 {
    std::array<float, 4> v;
};

inline constexpr const char* kLanes = "scalar";

[[nodiscard]] inline F4 load(const float* p) noexcept {
    return {{p[0], p[1], p[2], p[3]}};
}
inline void store(float* p, F4 a) noexcept {
    for (std::size_t i = 0; i < 4; ++i) {
        p[i] = a.v[i];
    }
}
[[nodiscard]] inline F4 loadu(const float* p) noexcept {
    return load(p);
}
[[nodiscard]] inline F4 loadu(const std::int16_t* p) noexcept {
    return {{static_cast<float>(p[0]), static_cast<float>(p[1]), static_cast<float>(p[2]),
             static_cast<float>(p[3])}};
}
inline void storeu(float* p, F4 a) noexcept {
    store(p, a);
}
[[nodiscard]] inline F4 all(float x) noexcept {
    return {{x, x, x, x}};
}
[[nodiscard]] inline F4 operator+(F4 a, F4 b) noexcept {
    return {{a.v[0] + b.v[0], a.v[1] + b.v[1], a.v[2] + b.v[2], a.v[3] + b.v[3]}};
}
[[nodiscard]] inline F4 operator-(F4 a, F4 b) noexcept {
    return {{a.v[0] - b.v[0], a.v[1] - b.v[1], a.v[2] - b.v[2], a.v[3] - b.v[3]}};
}
[[nodiscard]] inline F4 operator*(F4 a, F4 b) noexcept {
    return {{a.v[0] * b.v[0], a.v[1] * b.v[1], a.v[2] * b.v[2], a.v[3] * b.v[3]}};
}
[[nodiscard]] inline F4 operator/(F4 a, F4 b) noexcept {
    return {{a.v[0] / b.v[0], a.v[1] / b.v[1], a.v[2] / b.v[2], a.v[3] / b.v[3]}};
}
[[nodiscard]] inline F4 flushed(F4 a, F4 tiny) noexcept {
    F4 out = a;
    for (std::size_t i = 0; i < 4; ++i) {
        const float magnitude = a.v[i] < 0.0f ? -a.v[i] : a.v[i];
        out.v[i] = magnitude >= tiny.v[i] ? a.v[i] : 0.0f;
    }
    return out;
}
[[nodiscard]] inline F4 swapPairs(F4 a) noexcept {
    return {{a.v[1], a.v[0], a.v[3], a.v[2]}};
}
[[nodiscard]] inline F4 swapHalves(F4 a) noexcept {
    return {{a.v[2], a.v[3], a.v[0], a.v[1]}};
}
[[nodiscard]] inline float sum(F4 a) noexcept {
    return (a.v[0] + a.v[2]) + (a.v[1] + a.v[3]);
}
[[nodiscard]] inline F4 of(float a, float b, float c, float d) noexcept {
    return {{a, b, c, d}};
}
[[nodiscard]] inline float first(F4 a) noexcept {
    return a.v[0];
}
inline void transpose(F4& a, F4& b, F4& c, F4& d) noexcept {
    const std::array<F4, 4> rows{a, b, c, d};
    const std::array<F4*, 4> columns{&a, &b, &c, &d};
    for (std::size_t column = 0; column < 4; ++column) {
        for (std::size_t row = 0; row < 4; ++row) {
            columns[column]->v[row] = rows[row].v[column];
        }
    }
}
[[nodiscard]] inline unsigned zeros(F4 a) noexcept {
    unsigned bits = 0;
    for (std::size_t i = 0; i < 4; ++i) {
        bits |= a.v[i] == 0.0f ? (1U << i) : 0U;
    }
    return bits;
}
[[nodiscard]] inline F4 magnitude(F4 a) noexcept {
    F4 out = a;
    for (float& x : out.v) {
        x = x < 0.0f ? -x : x;
    }
    return out;
}
[[nodiscard]] inline F4 larger(F4 a, F4 b) noexcept {
    F4 out = a;
    for (std::size_t i = 0; i < 4; ++i) {
        out.v[i] = b.v[i] > a.v[i] ? b.v[i] : a.v[i];
    }
    return out;
}
[[nodiscard]] inline float largest(F4 a) noexcept {
    const float low = a.v[2] > a.v[0] ? a.v[2] : a.v[0];
    const float high = a.v[3] > a.v[1] ? a.v[3] : a.v[1];
    return high > low ? high : low;
}

#endif

/// The four-point Hadamard transform of `a`'s lanes, unscaled: (a0 + a1 +
/// a2 + a3, a0 - a1 + a2 - a3, a0 + a1 - a2 - a3, a0 - a1 - a2 + a3).
[[nodiscard]] inline F4 hadamard(F4 a) noexcept {
    alignas(16) static constexpr std::array<float, 4> kOdd{1.0f, -1.0f, 1.0f, -1.0f};
    alignas(16) static constexpr std::array<float, 4> kHigh{1.0f, 1.0f, -1.0f, -1.0f};
    const F4 pairs = swapPairs(a) + (a * load(kOdd.data()));
    return swapHalves(pairs) + (pairs * load(kHigh.data()));
}

} // namespace ghostnote::audio::detail::f4
