// SPDX-License-Identifier: AGPL-3.0-or-later
// The compressor as the audio thread runs it (ADR-0343): feedforward, its
// gain worked out in decibels from a smooth detector (Giannoulis, Massberg
// and Reiss, 2012), with a knee, a range, a parallel mix, makeup, stereo link,
// a side-chain high-pass, a release that follows the music, hold, lookahead
// and 2x oversampling, in four characters of its own.
#include "effect_processor.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <numbers>
#include <span>
#include <vector>

namespace ghostnote::audio::detail {

namespace {

using CompP = core::CompressorParameter;
using core::CompressorCharacter;

// Frames over which the mix and the makeup glide to new values: about 5 ms,
// the grid on which mix changes move (ADR-0191).
constexpr int kMoveFrames = 256;
// dB per unit of log2 of a level, and its inverse.
constexpr double kDbPerLog2 = 6.020599913279624;
constexpr double kLog2PerDb = 1.0 / kDbPerLog2;
// Below this a reduction in dB is none, and a state is silence (ADR-0340).
constexpr double kTinyDb = 1e-9;
constexpr double kTiny = 1e-20;
// Internal samples between two flushes of the filters' state, counted from
// the last reset, so that the render and playback flush at the same frames.
constexpr int kFlushEvery = 64;
// The time constant of the average level a character may hear (glue).
constexpr double kRmsSeconds = 0.010;
// A release that follows the music: a second, slower stage that charges in
// four release times and lets go in five, so that a long reduction lets go
// slowly and a short one as fast as the release set.
constexpr double kSlowCharge = 4.0;
constexpr double kSlowRelease = 5.0;
// The tail: the reduction falls from its range to this (dB) once the sound
// stops.
constexpr double kTailFloorDb = 0.01;
// The base frames of 2x oversampling's latency: its half-band filter's
// delay, up and down.
constexpr std::int64_t kOversampleLatency = 31;
// Base frames run at once through the oversampler.
constexpr std::size_t kChunk = 64;

// log2 of a positive, finite, normal `x`, within 1e-9: its exponent, and
// the series of atanh on its mantissa brought near 1 (a level in dB within
// 1e-8 dB), several times as fast as std::log2.
double fastLog2(double x) noexcept {
    auto bits = std::bit_cast<std::uint64_t>(x);
    auto exponent = static_cast<int>((bits >> 52U) & 0x7ffU) - 1023;
    bits = (bits & 0x000fffffffffffffULL) | 0x3ff0000000000000ULL;
    double m = std::bit_cast<double>(bits); // from 1 to 2
    if (m > std::numbers::sqrt2) {
        m *= 0.5;
        ++exponent;
    }
    // log m = 2 atanh(s) = 2 (s + s^3/3 + s^5/5 ...), s = (m - 1) / (m + 1),
    // |s| < 0.172.
    const double s = (m - 1.0) / (m + 1.0);
    const double s2 = s * s;
    constexpr std::array<double, 5> kOdd{2.0, 2.0 / 3.0, 2.0 / 5.0, 2.0 / 7.0, 2.0 / 9.0};
    double series = kOdd[4];
    for (std::size_t k = 4; k-- > 0;) {
        series = (series * s2) + kOdd[k];
    }
    series *= s;
    return static_cast<double>(exponent) + (series * std::numbers::log2e);
}

// 2 to the power `y`, for y from -1000 to 1000, within 1e-8 of it: a power of
// two times the Taylor series of 2^f for |f| <= 1/2 (a gain in dB within 1e-7
// dB), several times as fast as std::exp2.
double fastExp2(double y) noexcept {
    const int whole = static_cast<int>(y + 1024.5) - 1024; // y rounded
    const double f = (y - static_cast<double>(whole)) * std::numbers::ln2;
    constexpr std::array<double, 8> kTaylor{1.0,        1.0,         1.0 / 2.0,   1.0 / 6.0,
                                            1.0 / 24.0, 1.0 / 120.0, 1.0 / 720.0, 1.0 / 5040.0};
    double series = kTaylor[7];
    for (std::size_t k = 7; k-- > 0;) {
        series = (series * f) + kTaylor[k];
    }
    const auto scale = std::bit_cast<double>(static_cast<std::uint64_t>(whole + 1023) << 52U);
    return series * scale;
}

// What a character changes: the knee (scaled, then widened), the attack and
// release (scaled), how much at least the release follows the music, whether
// it hears the average level rather than the peaks, and whether its peak
// stage is decoupled from its attack (the release rounded by the attack).
struct Character {
    double kneeScale = 1.0;
    double kneeAdd = 0.0;
    double attackScale = 1.0;
    double releaseScale = 1.0;
    double followsAtLeast = 0.0;
    bool rms = false;
    bool decoupled = false;
    // The seam for the saturation core (ADR-0340, section 7, PR 5): how much
    // a character colours what comes out of its gain. None yet: no shaper is
    // built here.
    double colour = 0.0;
};

constexpr std::array<Character, 4> kCharacters{{
    // Clean: the curve and the times as set, from the peaks.
    {},
    // Glue: the average level, a knee 6 dB wider, a release that follows
    // the music at least half way.
    {.kneeAdd = 6.0, .followsAtLeast = 0.5, .rms = true},
    // Punch: a knee half as wide, an attack twice as slow that lets the hits
    // through, a release twice as fast, rounded by the attack.
    {.kneeScale = 0.5, .attackScale = 2.0, .releaseScale = 0.5, .decoupled = true},
    // Opto: a knee 12 dB wider, so that the ratio grows as it goes deeper,
    // slow to grip, a release twice as long in two stages.
    {.kneeAdd = 12.0, .attackScale = 3.0, .releaseScale = 2.0, .followsAtLeast = 1.0},
}};
static_assert(kCharacters.size() == core::EnumNames<CompressorCharacter>::kNames.size());

// The static curve (Giannoulis, Massberg and Reiss, 2012, the soft knee): what it
// takes off a level of x dB, at most its range.
struct Curve {
    double threshold = 0.0;
    double slope = 1.0; // 1 / ratio: 0 for a limiter
    double knee = 0.0;
    double range = 0.0;

    [[nodiscard]] double reduction(double x) const noexcept {
        const double over = x - threshold;
        double off = 0.0;
        if (2.0 * over > knee) {
            off = over * (1.0 - slope);
        } else if (2.0 * over >= -knee && knee > 0.0) {
            const double into = over + (knee / 2.0);
            off = (1.0 - slope) * into * into / (2.0 * knee);
        }
        return std::min(off, range);
    }
};

// A one-pole's coefficient for a time constant of `seconds` at `rate`: 0
// (at once) for none.
double pole(double seconds, double rate) noexcept {
    return seconds > 0.0 ? std::exp(-1.0 / (seconds * rate)) : 0.0;
}

// How a detector moves, at the rate it runs.
struct Timing {
    double attack = 0.0;
    double release = 0.0;
    double slowCharge = 0.0;
    double slowRelease = 0.0;
    double follows = 0.0; // how much the slow stage counts, 0 to 1
    int hold = 0;         // samples
    bool decoupled = false;
};

// One detector's memory: the reduction (dB) it smooths, the slow stage of a
// release that follows the music, the peak stage of a decoupled one, and the
// hold still to run.
struct Detector {
    double fast = 0.0;
    double slow = 0.0;
    double peak = 0.0;
    int held = 0;

    // The smoothed reduction, from the reduction `r` the curve gives this
    // sample (the smooth branching or decoupled peak detector, in dB).
    double next(double r, const Timing& t) noexcept {
        if (t.decoupled) {
            if (r >= peak) {
                peak = r;
                held = t.hold;
            } else if (held > 0) {
                --held;
            } else {
                peak = (t.release * peak) + ((1.0 - t.release) * r);
            }
            fast = (t.attack * fast) + ((1.0 - t.attack) * peak);
            peak = peak < kTinyDb ? 0.0 : peak;
        } else if (r > fast) {
            fast = (t.attack * fast) + ((1.0 - t.attack) * r);
            held = t.hold;
        } else if (held > 0) {
            --held;
        } else {
            fast = (t.release * fast) + ((1.0 - t.release) * r);
        }
        fast = fast < kTinyDb ? 0.0 : fast;
        if (t.follows <= 0.0) {
            return fast;
        }
        const double a = r > slow ? t.slowCharge : t.slowRelease;
        slow = (a * slow) + ((1.0 - a) * r);
        slow = slow < kTinyDb ? 0.0 : slow;
        return std::max(fast, t.follows * slow);
    }

    [[nodiscard]] bool idle() const noexcept { return fast == 0.0 && slow == 0.0 && peak == 0.0; }
};

// A second-order Butterworth high-pass for the side chain (Simper's
// trapezoidal state-variable filter), in double.
struct HighPass {
    double a1 = 0.0;
    double a2 = 0.0;
    double a3 = 0.0;
    double k = std::numbers::sqrt2;

    void tune(double frequency, double rate) noexcept {
        const double g = std::tan(std::numbers::pi * frequency / rate);
        a1 = 1.0 / (1.0 + (g * (g + k)));
        a2 = g * a1;
        a3 = g * a2;
    }
};

struct HighPassState {
    double band = 0.0;
    double low = 0.0;

    double tick(double v0, const HighPass& f) noexcept {
        const double v3 = v0 - low;
        const double v1 = (f.a1 * band) + (f.a2 * v3);
        const double v2 = low + (f.a2 * band) + (f.a3 * v3);
        band = (2.0 * v1) - band;
        low = (2.0 * v2) - low;
        return v0 - (f.k * v1) - v2;
    }

    void flush() noexcept {
        band = std::abs(band) < kTiny ? 0.0 : band;
        low = std::abs(low) < kTiny ? 0.0 : low;
    }
};

// The taps of a linear-phase half-band low-pass of 63 taps (a Kaiser window
// of beta 7.86, about 80 dB down, its band passing to 0.42 of the base rate):
// its 32 taps away from the centre that are not zero, the centre being 0.5.
using HalfBandTaps = std::array<float, 32>;

HalfBandTaps designHalfBand() {
    constexpr double kBeta = 7.857;
    constexpr int kHalf = 31;
    // The modified Bessel function of the first kind, order 0, by its series.
    const auto bessel0 = [](double x) {
        double sum = 1.0;
        double term = 1.0;
        for (int k = 1; k < 40; ++k) {
            term *= (x / (2.0 * k)) * (x / (2.0 * k));
            sum += term;
        }
        return sum;
    };
    HalfBandTaps taps{};
    for (int i = 0; i < 32; ++i) {
        const int n = (2 * i) - kHalf; // odd, from -31 to 31
        const double ratio = static_cast<double>(n) / kHalf;
        const double window = bessel0(kBeta * std::sqrt(1.0 - (ratio * ratio))) / bessel0(kBeta);
        const double sinc = std::sin(std::numbers::pi * n / 2.0) / (std::numbers::pi * n);
        taps[static_cast<std::size_t>(i)] = static_cast<float>(sinc * window);
    }
    return taps;
}

// One side of 2x oversampling through the half-band filter, as polyphase
// branches: up, each base frame gives two samples; down, two give one frame.
// Its delay, up and down, is kOversampleLatency base frames.
class Oversampler {
public:
    // Up: base frame `x` into the two samples it becomes, in time order.
    void up(float x, const HalfBandTaps& taps, float& first, float& second) noexcept {
        upAt_ = upAt_ == 0 ? kTaps - 1 : upAt_ - 1;
        upHistory_[upAt_] = x;
        upHistory_[upAt_ + kTaps] = x;
        const float* h = &upHistory_[upAt_]; // h[i] is x[m - i]
        float sum = 0.0f;
        for (std::size_t i = 0; i < kTaps; ++i) {
            sum += taps[i] * h[i];
        }
        first = 2.0f * sum;
        second = h[15];
    }

    // Down: two samples, in time order, into one base frame.
    float down(float first, float second, const HalfBandTaps& taps) noexcept {
        downAt_ = downAt_ == 0 ? kTaps - 1 : downAt_ - 1;
        evens_[downAt_] = first;
        evens_[downAt_ + kTaps] = first;
        const float* e = &evens_[downAt_];
        float sum = 0.0f;
        for (std::size_t i = 0; i < kTaps; ++i) {
            sum += taps[i] * e[i];
        }
        // The odd sample 16 frames back, through the centre tap.
        const float late = odds_[oddAt_];
        odds_[oddAt_] = second;
        oddAt_ = oddAt_ + 1 == odds_.size() ? 0 : oddAt_ + 1;
        return sum + (0.5f * late);
    }

    void clear() noexcept {
        upHistory_ = {};
        evens_ = {};
        odds_ = {};
    }

private:
    static constexpr std::size_t kTaps = 32;
    std::array<float, 2 * kTaps> upHistory_{};
    std::array<float, 2 * kTaps> evens_{};
    std::array<float, 16> odds_{};
    std::size_t upAt_ = 0;
    std::size_t downAt_ = 0;
    std::size_t oddAt_ = 0;
};

// A value that glides to new values over kMoveFrames base frames.
struct Moving {
    double now = 0.0;
    double to = 0.0;
    double step = 0.0;
    int left = 0;

    void retune(double target, int samples, bool snap) noexcept {
        if (snap) {
            now = target;
            to = target;
            left = 0;
            return;
        }
        if (target == to) {
            return;
        }
        to = target;
        step = (to - now) / samples;
        left = samples;
    }

    void advance() noexcept {
        if (left > 0) {
            now = --left == 0 ? to : now + step;
        }
    }
};

class Compressor final : public EffectProcessor {
public:
    Compressor(const core::Effect& effect, double sampleRate)
        : EffectProcessor(effect), rate_(sampleRate), taps_(designHalfBand()) {
        // Room for the longest lookahead at twice the rate.
        const auto most = static_cast<std::size_t>(std::ceil(2.0 * parameterMax(CompP::kLookahead) *
                                                             sampleRate / 1000.0)) +
                          1;
        delay_[0].assign(most, 0.0f);
        delay_[1].assign(most, 0.0f);
        takeFirst();
        primed_ = true;
    }

    [[nodiscard]] float gainReduction() const noexcept override {
        return reduction_.load(std::memory_order_relaxed);
    }

protected:
    void take(std::span<const double> values) noexcept override {
        const bool snap = !primed_;
        const bool was = changes();
        const auto which = static_cast<std::size_t>(values[CompP::kCharacter]);
        const Character& c = kCharacters[std::min(which, kCharacters.size() - 1)];
        const bool oversample = values[CompP::kOversample] != 0.0;
        if (primed_ && oversample != oversample_) {
            clearState(); // its histories were at the other rate
        }
        oversample_ = oversample;
        const double rate = oversample ? 2.0 * rate_ : rate_;
        const double ratio = values[CompP::kRatio];
        curve_ = {.threshold = values[CompP::kThreshold],
                  .slope = ratio >= 1.0 ? 1.0 / ratio : 1.0,
                  .knee = (values[CompP::kKnee] * c.kneeScale) + c.kneeAdd,
                  .range = values[CompP::kRange]};
        compresses_ = curve_.slope < 1.0 && curve_.range > 0.0;
        // Below this level (its power for the average) nothing is taken off.
        const double below = std::pow(10.0, (curve_.threshold - (curve_.knee / 2.0)) / 20.0);
        rms_ = c.rms;
        quiet_ = rms_ ? below * below : below;
        perLog2_ = rms_ ? kDbPerLog2 / 2.0 : kDbPerLog2;
        average_ = pole(kRmsSeconds, rate);
        const double attack = values[CompP::kAttack] * c.attackScale / 1000.0;
        const double release = values[CompP::kRelease] * c.releaseScale / 1000.0;
        const double follows = std::max(values[CompP::kAutoRelease] / 100.0, c.followsAtLeast);
        timing_ = {.attack = pole(attack, rate),
                   .release = pole(release, rate),
                   .slowCharge = pole(kSlowCharge * release, rate),
                   .slowRelease = pole(kSlowRelease * release, rate),
                   .follows = follows,
                   .hold = static_cast<int>(std::lround(values[CompP::kHold] * rate / 1000.0)),
                   .decoupled = c.decoupled};
        link_ = values[CompP::kLink] / 100.0;
        const double highPass = values[CompP::kSidechainHp];
        highPassOn_ = highPass > 0.0;
        if (highPassOn_) {
            highPass_.tune(highPass, rate);
        }
        lookahead_ = std::lround(values[CompP::kLookahead] * rate_ / 1000.0);
        delayed_ = static_cast<std::size_t>(lookahead_) * (oversample ? 2U : 1U);
        // The makeup, with the estimate: half what the curve takes off a
        // full-scale level.
        double makeup = values[CompP::kMakeup];
        if (values[CompP::kAutoMakeup] != 0.0) {
            makeup += curve_.reduction(0.0) / 2.0;
        }
        const int samples = kMoveFrames * (oversample ? 2 : 1);
        makeup_.retune(makeup, samples, snap);
        mix_.retune(values[CompP::kMix] / 100.0, samples, snap);
        // Its tail: the hold, then the slowest stage letting go from the
        // deepest it may be to next to nothing, and its latency.
        const double slowest = (follows > 0.0 ? kSlowRelease * release : release) +
                               (c.decoupled ? attack : 0.0) + (rms_ ? kRmsSeconds : 0.0);
        const double fall =
            curve_.range > kTailFloorDb ? std::log(curve_.range / kTailFloorDb) : 0.0;
        const double seconds = (slowest * fall) + (values[CompP::kHold] / 1000.0);
        tail_ = static_cast<std::int64_t>(std::ceil(seconds * rate_)) + lookahead_ +
                (oversample ? kOversampleLatency : 0);
        if (!changes()) {
            reduction_.store(0.0f, std::memory_order_relaxed);
        } else if (primed_ && !was) {
            clearState(); // back from passing the sound: from a reset state
        }
    }

    [[nodiscard]] bool changes() const noexcept override {
        return mix_.left > 0 || makeup_.left > 0 ||
               (mix_.now > 0.0 && (compresses_ || makeup_.now != 0.0));
    }

    [[nodiscard]] std::int64_t tailFrames() const noexcept override { return tail_; }

    [[nodiscard]] std::int64_t latencyFrames() const noexcept override {
        return lookahead_ + (oversample_ ? kOversampleLatency : 0);
    }

    void process(std::span<float> left, std::span<float> right) noexcept override {
        const bool stereo = !right.empty();
        deepest_ = 0.0;
        if (!oversample_) {
            runAtRate(left.data(), stereo ? right.data() : nullptr, left.size());
        } else {
            std::array<float, 2 * kChunk> upLeft{};
            std::array<float, 2 * kChunk> upRight{};
            for (std::size_t at = 0; at < left.size(); at += kChunk) {
                const std::size_t n = std::min(kChunk, left.size() - at);
                for (std::size_t i = 0; i < n; ++i) {
                    up_[0].up(left[at + i], taps_, upLeft[2 * i], upLeft[(2 * i) + 1]);
                    if (stereo) {
                        up_[1].up(right[at + i], taps_, upRight[2 * i], upRight[(2 * i) + 1]);
                    }
                }
                runAtRate(upLeft.data(), stereo ? upRight.data() : nullptr, 2 * n);
                for (std::size_t i = 0; i < n; ++i) {
                    left[at + i] = up_[0].down(upLeft[2 * i], upLeft[(2 * i) + 1], taps_);
                    if (stereo) {
                        right[at + i] = up_[1].down(upRight[2 * i], upRight[(2 * i) + 1], taps_);
                    }
                }
            }
        }
        reduction_.store(static_cast<float>(deepest_), std::memory_order_relaxed);
    }

    void clear() noexcept override {
        clearState();
        reduction_.store(0.0f, std::memory_order_relaxed);
    }

private:
    // The most parameter `p` of a compressor may be.
    static double parameterMax(std::size_t p) noexcept {
        return core::effectParameters(core::EffectKind::Compressor)[p].max;
    }

    void clearState() noexcept {
        detectors_ = {};
        highPassStates_ = {};
        power_ = {};
        std::ranges::fill(delay_[0], 0.0f);
        std::ranges::fill(delay_[1], 0.0f);
        written_ = 0;
        up_[0].clear();
        up_[1].clear();
        sinceFlush_ = 0;
    }

    // Runs it over `count` samples of `left` and `right` (null for mono) at
    // the rate it runs, oversampled or not, stereo or mono, its sides linked
    // or not.
    void runAtRate(float* left, float* right, std::size_t count) noexcept {
        if (right == nullptr) {
            runAtRate<false, true>(left, right, count);
        } else if (link_ >= 1.0) {
            runAtRate<true, true>(left, right, count);
        } else {
            runAtRate<true, false>(left, right, count);
        }
    }

    // The same, its state in locals while it runs: MSVC, which has no
    // type-based alias analysis, would otherwise read every member again
    // after each store to the frames.
    template <bool kStereo, bool kLinked>
    void runAtRate(float* left, float* right, std::size_t count) noexcept {
        const Curve curve = curve_;
        const Timing timing = timing_;
        const HighPass highPass = highPass_;
        const bool filtered = highPassOn_;
        const bool rms = rms_;
        const bool compresses = compresses_;
        const double quiet = quiet_;
        const double perLog2 = perLog2_;
        const double average = average_;
        const double link = link_;
        const std::size_t delayed = delayed_;
        float* const lineLeft = delay_[0].data();
        float* const lineRight = delay_[1].data();
        const std::size_t size = delay_[0].size();
        std::array<Detector, 2> detectors = detectors_;
        std::array<HighPassState, 2> states = highPassStates_;
        std::array<double, 2> power = power_;
        Moving mix = mix_;
        Moving makeup = makeup_;
        double deepest = deepest_;
        int sinceFlush = sinceFlush_;
        std::size_t written = written_;
        // The share of the frames when it takes nothing off and nothing
        // glides, worked out again when that changes.
        double quietFor = std::numeric_limits<double>::quiet_NaN();
        double quietMix = quietFor;
        float quietShare = 1.0f;

        // The level the detector hears of side `side`'s sample `x`: its
        // magnitude, or its power averaged.
        const auto levelOf = [&](std::size_t side, float sample) {
            auto x = static_cast<double>(sample);
            if (filtered) {
                x = states[side].tick(x, highPass);
            }
            if (!rms) {
                return std::abs(x);
            }
            power[side] = (average * power[side]) + ((1.0 - average) * x * x);
            return power[side];
        };
        // What the curve takes off such a level.
        const auto reductionOf = [&](double level) {
            if (level < quiet || !compresses) {
                return 0.0;
            }
            return curve.reduction(perLog2 * fastLog2(level));
        };
        // A side's share of its frame: the dry sound and the wet.
        const auto shareOf = [&](double off) {
            const double gain = fastExp2((makeup.now - off) * kLog2PerDb);
            return static_cast<float>((1.0 - mix.now) + (mix.now * gain));
        };

        for (std::size_t i = 0; i < count; ++i) {
            mix.advance();
            makeup.advance();
            const bool moving = mix.left > 0 || makeup.left > 0;
            const float inLeft = left[i];
            const float inRight = kStereo ? right[i] : 0.0f;
            const double levelLeft = levelOf(0, inLeft);
            const double levelRight = kStereo ? levelOf(1, inRight) : 0.0;
            float shareLeft = 1.0f;
            float shareRight = 1.0f;
            if constexpr (kLinked) {
                const double level = kStereo ? std::max(levelLeft, levelRight) : levelLeft;
                double off = 0.0;
                if (level >= quiet || !detectors[0].idle()) {
                    off = detectors[0].next(reductionOf(level), timing);
                }
                deepest = std::max(deepest, off);
                if (off == 0.0 && !moving) {
                    // The quick way: nothing taken off, nothing gliding.
                    if (makeup.now != quietFor || mix.now != quietMix) {
                        quietFor = makeup.now;
                        quietMix = mix.now;
                        quietShare = shareOf(0.0);
                    }
                    shareLeft = quietShare;
                } else {
                    shareLeft = shareOf(off);
                }
                shareRight = shareLeft;
            } else {
                const double ownLeft = reductionOf(levelLeft);
                const double ownRight = reductionOf(levelRight);
                const double both = std::max(ownLeft, ownRight);
                const double offLeft =
                    detectors[0].next((link * both) + ((1.0 - link) * ownLeft), timing);
                const double offRight =
                    detectors[1].next((link * both) + ((1.0 - link) * ownRight), timing);
                deepest = std::max({deepest, offLeft, offRight});
                shareLeft = shareOf(offLeft);
                shareRight = shareOf(offRight);
            }
            // The sound itself comes `delayed` samples late, so that the
            // detector hears it first.
            float outLeft = inLeft;
            float outRight = inRight;
            if (delayed > 0) {
                const std::size_t from =
                    written >= delayed ? written - delayed : written + size - delayed;
                lineLeft[written] = outLeft;
                outLeft = lineLeft[from];
                if constexpr (kStereo) {
                    lineRight[written] = outRight;
                    outRight = lineRight[from];
                }
                written = written + 1 == size ? 0 : written + 1;
            }
            left[i] = outLeft * shareLeft;
            if constexpr (kStereo) {
                right[i] = outRight * shareRight;
            }
            if (++sinceFlush == kFlushEvery) {
                sinceFlush = 0;
                for (std::size_t side = 0; side < 2; ++side) {
                    states[side].flush();
                    power[side] = power[side] < kTiny ? 0.0 : power[side];
                }
            }
        }
        detectors_ = detectors;
        highPassStates_ = states;
        power_ = power;
        mix_ = mix;
        makeup_ = makeup;
        deepest_ = deepest;
        sinceFlush_ = sinceFlush;
        written_ = written;
    }

    double rate_;
    HalfBandTaps taps_;
    bool primed_ = false;
    // As its values stand.
    Curve curve_{};
    Timing timing_{};
    HighPass highPass_{};
    bool compresses_ = false;
    bool rms_ = false;
    bool highPassOn_ = false;
    bool oversample_ = false;
    double quiet_ = 0.0;   // the level below which nothing is taken off
    double perLog2_ = 0.0; // dB per log2 of a level
    double average_ = 0.0; // the average level's pole
    double link_ = 1.0;
    std::int64_t lookahead_ = 0; // base frames
    std::size_t delayed_ = 0;    // samples at the rate it runs
    std::int64_t tail_ = 0;
    Moving mix_{};
    Moving makeup_{};
    // Its memory of the sound.
    std::array<Detector, 2> detectors_{};
    std::array<HighPassState, 2> highPassStates_{};
    std::array<double, 2> power_{};
    std::array<std::vector<float>, 2> delay_{};
    std::size_t written_ = 0;
    std::array<Oversampler, 2> up_{};
    int sinceFlush_ = 0;
    double deepest_ = 0.0;
    // The most it took off in the last block, for the meters.
    std::atomic<float> reduction_{0.0f};
};

static_assert(std::atomic<float>::is_always_lock_free);

} // namespace

std::unique_ptr<EffectProcessor> makeCompressor(const core::Effect& effect, double sampleRate) {
    return std::make_unique<Compressor>(effect, sampleRate);
}

} // namespace ghostnote::audio::detail
