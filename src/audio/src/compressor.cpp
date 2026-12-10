// SPDX-License-Identifier: AGPL-3.0-or-later
// The compressor as the audio thread runs it (ADR-0343): feedforward, its
// gain worked out in decibels from a smooth detector (Giannoulis, Massberg
// and Reiss, 2012), with a knee, a range, a parallel mix, makeup, stereo link,
// a side-chain high-pass, a release that follows the music, hold, lookahead
// and 2x oversampling, in four characters of its own; a colour from the
// saturation's core before or after it, and its side chain heard on demand
// (ADR-0412).
#include "colour.hpp"
#include "dynamics.hpp"
#include "effect_parts.hpp"
#include "effect_processor.hpp"

#include <algorithm>
#include <array>
#include <atomic>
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

constexpr double kTinyPower = 1e-20;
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
        band = std::abs(band) < kTinyPower ? 0.0 : band;
        low = std::abs(low) < kTinyPower ? 0.0 : low;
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

class Compressor final : public EffectProcessor {
public:
    Compressor(const core::Effect& effect, double sampleRate)
        : EffectProcessor(effect), rate_(sampleRate), taps_(designHalfBand()), colour_(sampleRate) {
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
    void take(std::span<const double> values, bool snapping) noexcept override {
        const bool snap = snapping || !primed_;
        const bool was = detects();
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
        const int samples = kGlideFrames * (oversample ? 2 : 1);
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
        // The colour (ADR-0412): its drive moves with the threshold, so that
        // raising the threshold trades compression for saturation.
        const auto colour =
            static_cast<core::EffectColour>(static_cast<int>(values[CompP::kColour]));
        const double drive =
            values[CompP::kColourDrive] + (values[CompP::kColourLink] / 100.0 *
                                           (values[CompP::kThreshold] - CompP::kColourThreshold));
        colour_.set(colour, std::clamp(drive, 0.0, kMostColourDrive), snap);
        colourBefore_ = static_cast<core::ColourPlace>(static_cast<int>(
                            values[CompP::kColourPlace])) == core::ColourPlace::Before;
        listen_ = values[CompP::kListen] != 0.0;
        if (!detects()) {
            tail_ = 0; // its gain is not heard
        }
        tail_ += colour_.tailFrames();
        if (!detects()) {
            reduction_.store(0.0f, std::memory_order_relaxed);
        } else if (primed_ && !was) {
            clearState(); // back from passing the sound: from a reset state
        }
    }

    [[nodiscard]] bool changes() const noexcept override { return detects() || colour_.sounds(); }

    [[nodiscard]] std::int64_t tailFrames() const noexcept override { return tail_; }

    [[nodiscard]] std::int64_t latencyFrames() const noexcept override {
        const std::int64_t own = lookahead_ + (oversample_ ? kOversampleLatency : 0);
        return (detects() ? own : 0) + colour_.latencyFrames();
    }

    void process(std::span<float> left, std::span<float> right) noexcept override {
        if (colourBefore_) {
            colour_.process(left, right);
        }
        if (detects()) {
            compress(left, right);
        }
        if (!colourBefore_ && !listen_) {
            colour_.process(left, right);
        }
    }

    void clear() noexcept override {
        clearState();
        colour_.reset();
        reduction_.store(0.0f, std::memory_order_relaxed);
    }

private:
    // The most the colour's drive may be, its link included: the
    // saturation's.
    static constexpr double kMostColourDrive = 48.0;

    // The most parameter `p` of a compressor may be.
    static double parameterMax(std::size_t p) noexcept {
        return core::effectParameters(core::EffectKind::Compressor)[p].max;
    }

    // Whether its gain changes the sound, as its values stand and glide, or
    // its side chain is heard: whether its detector runs.
    [[nodiscard]] bool detects() const noexcept {
        return listen_ || mix_.left > 0 || makeup_.left > 0 ||
               (mix_.now > 0.0 && (compresses_ || makeup_.now != 0.0));
    }

    // The compression itself, at the rate or oversampled.
    void compress(std::span<float> left, std::span<float> right) noexcept {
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
    // or not, its side chain heard or not.
    void runAtRate(float* left, float* right, std::size_t count) noexcept {
        if (listen_) {
            runAtRate<true>(left, right, count);
        } else {
            runAtRate<false>(left, right, count);
        }
    }

    template <bool kListen>
    void runAtRate(float* left, float* right, std::size_t count) noexcept {
        if (right == nullptr) {
            runAtRate<false, true, kListen>(left, right, count);
        } else if (link_ >= 1.0) {
            runAtRate<true, true, kListen>(left, right, count);
        } else {
            runAtRate<true, false, kListen>(left, right, count);
        }
    }

    // The same, its state in locals while it runs: MSVC, which has no
    // type-based alias analysis, would otherwise read every member again
    // after each store to the frames. Listening, what its detector hears
    // comes out in place of the sound, as late as the sound would.
    template <bool kStereo, bool kLinked, bool kListen>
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

        // What the detector hears of side `side`'s sample: through the
        // high-pass when there is one.
        const auto heardOf = [&](std::size_t side, float sample) {
            const auto x = static_cast<double>(sample);
            return filtered ? states[side].tick(x, highPass) : x;
        };
        // The level it hears in side `side`'s `x`: its magnitude, or its
        // power averaged.
        const auto levelOf = [&](std::size_t side, double x) {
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
            const double heardLeft = heardOf(0, inLeft);
            const double heardRight = kStereo ? heardOf(1, inRight) : 0.0;
            const double levelLeft = levelOf(0, heardLeft);
            const double levelRight = kStereo ? levelOf(1, heardRight) : 0.0;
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
            float outLeft = kListen ? static_cast<float>(heardLeft) : inLeft;
            float outRight = kListen ? static_cast<float>(heardRight) : inRight;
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
            if constexpr (kListen) {
                left[i] = outLeft;
                if constexpr (kStereo) {
                    right[i] = outRight;
                }
            } else {
                left[i] = outLeft * shareLeft;
                if constexpr (kStereo) {
                    right[i] = outRight * shareRight;
                }
            }
            if (++sinceFlush == kFlushEvery) {
                sinceFlush = 0;
                for (std::size_t side = 0; side < 2; ++side) {
                    states[side].flush();
                    power[side] = power[side] < kTinyPower ? 0.0 : power[side];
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
    bool colourBefore_ = false;
    bool listen_ = false;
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
    // The colour from the saturation's core, before or after (ADR-0412).
    Colour colour_;
    // The most it took off in the last block, for the meters.
    std::atomic<float> reduction_{0.0f};
};

static_assert(std::atomic<float>::is_always_lock_free);

} // namespace

std::unique_ptr<EffectProcessor> makeCompressor(const core::Effect& effect, double sampleRate) {
    return std::make_unique<Compressor>(effect, sampleRate);
}

} // namespace ghostnote::audio::detail
