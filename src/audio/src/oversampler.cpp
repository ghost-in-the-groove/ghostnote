// SPDX-License-Identifier: AGPL-3.0-or-later
#include "oversampler.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <span>
#include <vector>

#if defined(__SSE2__) || defined(_M_X64) || defined(_M_AMD64) ||                                   \
    (defined(_M_IX86_FP) && _M_IX86_FP >= 2)
#include <emmintrin.h>
#define GHOSTNOTE_LANES_SSE2 1
#elif defined(__ARM_NEON) || defined(__aarch64__) || defined(_M_ARM64)
#include <arm_neon.h>
#define GHOSTNOTE_LANES_NEON 1
#endif

namespace ghostnote::audio::detail {

namespace {

// ---- Four lanes ------------------------------------------------------------

#if defined(GHOSTNOTE_LANES_SSE2)
using V = __m128;
V load(const Lanes& lanes) noexcept {
    return _mm_load_ps(lanes.v.data());
}
void store(Lanes& lanes, V v) noexcept {
    _mm_store_ps(lanes.v.data(), v);
}
V make(float a, float b, float c, float d) noexcept {
    return _mm_setr_ps(a, b, c, d);
}
V sub(V a, V b) noexcept {
    return _mm_sub_ps(a, b);
}
V mul(V a, V b) noexcept {
    return _mm_mul_ps(a, b);
}
V add(V a, V b) noexcept {
    return _mm_add_ps(a, b);
}
#elif defined(GHOSTNOTE_LANES_NEON)
using V = float32x4_t;
V load(const Lanes& lanes) noexcept {
    return vld1q_f32(lanes.v.data());
}
void store(Lanes& lanes, V v) noexcept {
    vst1q_f32(lanes.v.data(), v);
}
V make(float a, float b, float c, float d) noexcept {
    const Lanes lanes{{a, b, c, d}};
    return vld1q_f32(lanes.v.data());
}
V sub(V a, V b) noexcept {
    return vsubq_f32(a, b);
}
V mul(V a, V b) noexcept {
    return vmulq_f32(a, b);
}
V add(V a, V b) noexcept {
    return vaddq_f32(a, b);
}
#else
using V = Lanes;
V load(const Lanes& lanes) noexcept {
    return lanes;
}
void store(Lanes& lanes, V v) noexcept {
    lanes = v;
}
V make(float a, float b, float c, float d) noexcept {
    return Lanes{{a, b, c, d}};
}
template <class Op>
V each(V a, V b, Op op) noexcept {
    V out;
    for (std::size_t i = 0; i < 4; ++i) {
        out.v[i] = op(a.v[i], b.v[i]);
    }
    return out;
}
V sub(V a, V b) noexcept {
    return each(a, b, [](float x, float y) { return x - y; });
}
V mul(V a, V b) noexcept {
    return each(a, b, [](float x, float y) { return x * y; });
}
V add(V a, V b) noexcept {
    return each(a, b, [](float x, float y) { return x + y; });
}
#endif

// ---- The design ------------------------------------------------------------

// The elliptic half-band's modulus and nome for a transition band.
struct Elliptic {
    double k = 0.0;
    double q = 0.0;
};

Elliptic elliptic(double transition) noexcept {
    const double t = std::tan((1.0 - (transition * 2.0)) * std::numbers::pi / 4.0);
    const double k = t * t;
    const double root = std::pow(1.0 - (k * k), 0.25);
    const double e = 0.5 * (1.0 - root) / (1.0 + root);
    const double e4 = e * e * e * e;
    const double q = e * (1.0 + (e4 * (2.0 + (e4 * (15.0 + (150.0 * e4))))));
    return {.k = k, .q = q};
}

// Coefficient `index` of a filter of order `order` (twice the count plus one).
double coefficient(std::size_t index, const Elliptic& design, double order) noexcept {
    const double c = static_cast<double>(index + 1);
    const double pi = std::numbers::pi;
    double numerator = 0.0;
    double sign = 1.0;
    for (int i = 0; i < 64; ++i) {
        const double di = static_cast<double>(i);
        const double term = std::pow(design.q, di * (di + 1.0)) *
                            std::sin(((di * 2.0) + 1.0) * c * pi / order) * sign;
        numerator += term;
        sign = -sign;
        if (std::abs(term) < 1e-100) {
            break;
        }
    }
    numerator *= std::pow(design.q, 0.25);
    double denominator = 0.5;
    sign = -1.0;
    for (int i = 1; i < 64; ++i) {
        const double di = static_cast<double>(i);
        const double term =
            std::pow(design.q, di * di) * std::cos(di * 2.0 * c * pi / order) * sign;
        denominator += term;
        sign = -sign;
        if (std::abs(term) < 1e-100) {
            break;
        }
    }
    const double w = numerator / denominator;
    const double w2 = w * w;
    const double x = std::sqrt((1.0 - (w2 * design.k)) * (1.0 - (w2 / design.k))) / (1.0 + w2);
    return (1.0 - x) / (1.0 + x);
}

// Each stage's coefficient count, and the first stage's narrowest and widest
// transition band: wider at higher rates, as 20 kHz is further below the
// stage's quarter rate.
constexpr std::array<std::size_t, 3> kCounts{10, 6, 4};
constexpr double kPassed = 20000.0; // Hz kept flat by the first stage
constexpr double kNarrowest = 0.0232;
constexpr double kWidest = 0.2;
constexpr float kTiny = 1e-20f; // below this a filter's memory is silence

std::size_t stagesFor(std::size_t factor) noexcept {
    std::size_t stages = 0;
    while ((std::size_t{1} << stages) < factor && stages < 3) {
        ++stages;
    }
    return stages;
}

// One pair of allpasses (one of each path) in four lanes, over a sample.
// Plain arrays: GCC drops __m128's alignment attribute as a template
// argument of std::array (-Wignored-attributes).
template <std::size_t Pairs>
struct Allpasses {
    V c[Pairs];   // NOLINT(*-avoid-c-arrays)
    V in[Pairs];  // NOLINT(*-avoid-c-arrays)
    V out[Pairs]; // NOLINT(*-avoid-c-arrays)

    Allpasses(const std::array<Lanes, 5>& coefficients, const std::array<Lanes, 5>& memoryIn,
              const std::array<Lanes, 5>& memoryOut) noexcept {
        for (std::size_t p = 0; p < Pairs; ++p) {
            c[p] = load(coefficients[p]);
            in[p] = load(memoryIn[p]);
            out[p] = load(memoryOut[p]);
        }
    }
    void keep(std::array<Lanes, 5>& memoryIn, std::array<Lanes, 5>& memoryOut) const noexcept {
        for (std::size_t p = 0; p < Pairs; ++p) {
            store(memoryIn[p], in[p]);
            store(memoryOut[p], out[p]);
        }
    }
    // y = a (x - y') + x', each allpass in turn.
    V run(V v) noexcept {
        for (std::size_t p = 0; p < Pairs; ++p) {
            const V y = add(mul(sub(v, out[p]), c[p]), in[p]);
            in[p] = v;
            out[p] = y;
            v = y;
        }
        return v;
    }
};

// `count` frames of `inL`/`inR` up to twice the rate into `outL`/`outR`: the
// even samples from the first path, the odd from the second.
template <std::size_t Pairs>
void raise(const std::array<Lanes, 5>& coefficients, std::array<Lanes, 5>& memoryIn,
           std::array<Lanes, 5>& memoryOut, std::span<const float> inL, std::span<const float> inR,
           std::span<float> outL, std::span<float> outR) noexcept {
    Allpasses<Pairs> filter(coefficients, memoryIn, memoryOut);
    Lanes got;
    const bool stereo = !inR.empty();
    for (std::size_t i = 0; i < inL.size(); ++i) {
        const float l = inL[i];
        const float r = stereo ? inR[i] : 0.0f;
        store(got, filter.run(make(l, l, r, r)));
        outL[2 * i] = got.v[0];
        outL[(2 * i) + 1] = got.v[1];
        if (stereo) {
            outR[2 * i] = got.v[2];
            outR[(2 * i) + 1] = got.v[3];
        }
    }
    filter.keep(memoryIn, memoryOut);
}

// `count` frames of `inL`/`inR` at twice the rate down into `outL`/`outR`
// (which may be them): the later sample of each pair through the first path,
// the earlier through the second, averaged.
template <std::size_t Pairs>
void lower(const std::array<Lanes, 5>& coefficients, std::array<Lanes, 5>& memoryIn,
           std::array<Lanes, 5>& memoryOut, std::span<const float> inL, std::span<const float> inR,
           std::span<float> outL, std::span<float> outR, std::size_t count) noexcept {
    Allpasses<Pairs> filter(coefficients, memoryIn, memoryOut);
    Lanes got;
    const bool stereo = !inR.empty();
    for (std::size_t j = 0; j < count; ++j) {
        const float l0 = inL[2 * j];
        const float l1 = inL[(2 * j) + 1];
        const float r0 = stereo ? inR[2 * j] : 0.0f;
        const float r1 = stereo ? inR[(2 * j) + 1] : 0.0f;
        store(got, filter.run(make(l1, l0, r1, r0)));
        outL[j] = 0.5f * (got.v[0] + got.v[1]);
        if (stereo) {
            outR[j] = 0.5f * (got.v[2] + got.v[3]);
        }
    }
    filter.keep(memoryIn, memoryOut);
}

void zero(std::array<Lanes, 5>& lanes) noexcept {
    for (Lanes& each : lanes) {
        each.v.fill(0.0f);
    }
}

void flushed(std::array<Lanes, 5>& lanes) noexcept {
    for (Lanes& each : lanes) {
        for (float& value : each.v) {
            if (std::abs(value) < kTiny) {
                value = 0.0f;
            }
        }
    }
}

} // namespace

std::vector<double> halfBandCoefficients(std::size_t count, double transition) {
    const Elliptic design = elliptic(transition);
    const double order = static_cast<double>((count * 2) + 1);
    std::vector<double> out;
    out.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        out.push_back(coefficient(i, design, order));
    }
    return out;
}

std::complex<double> halfBandResponse(std::span<const double> coefficients,
                                      double frequency) noexcept {
    const std::complex<double> z = std::polar(1.0, -2.0 * std::numbers::pi * frequency); // z^-1
    const std::complex<double> z2 = z * z;
    std::complex<double> a0 = 1.0;
    std::complex<double> a1 = 1.0;
    for (std::size_t i = 0; i < coefficients.size(); ++i) {
        const double a = coefficients[i];
        const std::complex<double> stage = (a + z2) / (1.0 + (a * z2));
        (i % 2 == 0 ? a0 : a1) *= stage;
    }
    return 0.5 * (a0 + (z * a1));
}

double halfBandDelay(std::span<const double> coefficients) noexcept {
    // Each allpass (a + z^-2) / (1 + a z^-2) delays 0 Hz by 2 (1 - a) / (1 + a)
    // samples; the second path one more; the sum of the two, at 0 Hz in phase,
    // by their mean.
    double first = 0.0;
    double second = 1.0;
    for (std::size_t i = 0; i < coefficients.size(); ++i) {
        const double a = coefficients[i];
        (i % 2 == 0 ? first : second) += 2.0 * (1.0 - a) / (1.0 + a);
    }
    return 0.5 * (first + second);
}

Oversampler::Oversampler(double sampleRate, std::size_t factor, std::size_t most) {
    const std::size_t stages = stagesFor(most);
    double transition = std::clamp(0.25 - (kPassed / (2.0 * sampleRate)), kNarrowest, kWidest);
    for (std::size_t s = 0; s < stages; ++s) {
        const std::vector<double> c = halfBandCoefficients(kCounts[s], transition);
        Stage& stage = made_.emplace_back();
        stage.pairs = c.size() / 2;
        stage.delay = halfBandDelay(c);
        stage.slowest = c.back();
        for (std::size_t p = 0; p < stage.pairs; ++p) {
            const auto even = static_cast<float>(c[2 * p]);
            const auto odd = static_cast<float>(c[(2 * p) + 1]);
            stage.coefficients[p].v = {even, odd, even, odd};
        }
        // The next stage passes what this one passed, at twice the rate.
        transition = 0.125 + (transition / 2.0);
    }
    stride_ = kPiece << stages;
    high_.assign(4 * stride_, 0.0f);
    setFactor(factor);
}

void Oversampler::setFactor(std::size_t factor) noexcept {
    stages_ = std::min(stagesFor(factor), made_.size());
    reset();
}

double Oversampler::latency() const noexcept {
    double frames = 0.0;
    for (std::size_t s = 0; s < stages_; ++s) {
        // Up and down at 2^(s + 1) times the rate; lowering keeps the later
        // sample of each pair, one sooner.
        frames += ((2.0 * made_[s].delay) - 1.0) / static_cast<double>(std::size_t{2} << s);
    }
    return frames;
}

double Oversampler::tail() const noexcept {
    double frames = 0.0;
    for (std::size_t s = 0; s < stages_; ++s) {
        // An allpass (a + z^-2) / (1 + a z^-2) at 2^(s + 1) times the rate
        // falls by a every two of its samples; up and down.
        const double samples = std::log(1e-5) / std::log(made_[s].slowest);
        frames += 2.0 * samples / static_cast<double>(std::size_t{1} << s);
    }
    return frames;
}

void Oversampler::reset() noexcept {
    for (Stage& stage : made_) {
        zero(stage.up.in);
        zero(stage.up.out);
        zero(stage.down.in);
        zero(stage.down.out);
    }
    phase_ = 0;
}

std::span<float> Oversampler::buffer(std::size_t s, std::size_t channel) noexcept {
    // Stages raise from one buffer into the other: the first into buffer 0.
    const std::size_t which = s % 2;
    return std::span<float>(high_).subspan(((which * 2) + channel) * stride_, stride_);
}

void Oversampler::up(std::span<const float> left, std::span<const float> right) noexcept {
    const bool stereo = !right.empty();
    std::span<const float> inL = left;
    std::span<const float> inR = right;
    for (std::size_t s = 0; s < stages_; ++s) {
        Stage& stage = made_[s];
        const std::span<float> outL = buffer(s, 0);
        const std::span<float> outR = stereo ? buffer(s, 1) : std::span<float>();
        switch (stage.pairs) {
        case 5:
            raise<5>(stage.coefficients, stage.up.in, stage.up.out, inL, inR, outL, outR);
            break;
        case 3:
            raise<3>(stage.coefficients, stage.up.in, stage.up.out, inL, inR, outL, outR);
            break;
        default:
            raise<2>(stage.coefficients, stage.up.in, stage.up.out, inL, inR, outL, outR);
            break;
        }
        const std::size_t count = inL.size() * 2;
        inL = outL.first(count);
        inR = stereo ? outR.first(count) : std::span<const float>();
    }
}

void Oversampler::down(std::span<float> left, std::span<float> right) noexcept {
    const bool stereo = !right.empty();
    const std::span<float> topL = top(0);
    const std::span<float> topR = stereo ? top(1) : std::span<float>();
    for (std::size_t s = stages_; s-- > 0;) {
        Stage& stage = made_[s];
        // Down in place, each stage halving the frames, the first into the
        // caller's frames.
        const std::size_t count = left.size() << s;
        const std::span<float> outL = s == 0 ? left : topL;
        const std::span<float> outR = s == 0 ? right : topR;
        switch (stage.pairs) {
        case 5:
            lower<5>(stage.coefficients, stage.down.in, stage.down.out, topL, topR, outL, outR,
                     count);
            break;
        case 3:
            lower<3>(stage.coefficients, stage.down.in, stage.down.out, topL, topR, outL, outR,
                     count);
            break;
        default:
            lower<2>(stage.coefficients, stage.down.in, stage.down.out, topL, topR, outL, outR,
                     count);
            break;
        }
    }
}

void Oversampler::flush() noexcept {
    for (std::size_t s = 0; s < stages_; ++s) {
        Stage& stage = made_[s];
        flushed(stage.up.in);
        flushed(stage.up.out);
        flushed(stage.down.in);
        flushed(stage.down.out);
    }
}

} // namespace ghostnote::audio::detail
