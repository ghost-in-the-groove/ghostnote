// SPDX-License-Identifier: AGPL-3.0-or-later
// Multiband dynamics as the audio thread runs them (ADR-0389): the sound split
// into three bands by two Linkwitz-Riley crossovers of the fourth order, the
// lows put through the allpass of the higher crossover so that the three add
// up flat, each band compressed by the compressor's curve and detector
// (ADR-0343) on what both sides hear, one depth scaling what every band's
// curve asks for, and each band's gain after it.
#include "dynamics.hpp"
#include "effect_parts.hpp"
#include "effect_processor.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <numbers>
#include <span>

namespace ghostnote::audio::detail {

namespace {

using MbP = core::MultibandParameter;
constexpr std::size_t kBands = MbP::kMostBands;

// Every band's knee and the most it takes off: a soft knee as the
// compressor's by default, and a range as deep as a compressor's.
constexpr double kKneeDb = 6.0;
constexpr double kRangeDb = 60.0;
// The tail: a band's reduction falls from its range to this (dB) once the
// sound stops, as the compressor's does.
constexpr double kTailFloorDb = 0.01;
// The lowest and highest a crossover may sit, whatever the rate.
constexpr double kLowestCrossover = 10.0;
constexpr double kHighestShare = 0.45;

// A crossover's tan(pi f / rate), the frequency kept where its filters work.
double crossoverTan(double frequency, double rate) noexcept {
    const double f = std::clamp(frequency, kLowestCrossover, kHighestShare * rate);
    return std::tan(std::numbers::pi * f / rate);
}

// The frames a crossover at `frequency` rings for: its Butterworth poles'
// decay, e^(-2 pi f t / sqrt 2), over 16 of their time constants (to -139
// dB), as the utility's lows count it (ADR-0386).
std::int64_t crossoverTail(double frequency, double rate) noexcept {
    const double decay = 2.0 * std::numbers::pi * frequency / std::numbers::sqrt2;
    return static_cast<std::int64_t>(std::ceil(16.0 / decay * rate));
}

// What one side's filters remember: the low crossover, the high crossover
// over what is above the low one, and the lows' allpass at the high one.
struct SideFilters {
    CrossoverState low;
    CrossoverState high;
    CutState lowsAllpass;

    // Splits `x` into the three bands, which add up to x through two
    // allpasses.
    void run(const Cut& lowCut, const Cut& highCut, float x,
             std::array<float, kBands>& bands) noexcept {
        float lows = 0.0f;
        float rest = 0.0f;
        low.run(lowCut, x, lows, rest);
        high.run(highCut, rest, bands[1], bands[2]);
        bands[0] = lowsAllpass.allpass(highCut, lows);
    }
};

class Multiband final : public EffectProcessor {
public:
    Multiband(const core::Effect& effect, double sampleRate)
        : EffectProcessor(effect), rate_(sampleRate) {
        takeFirst();
        primed_ = true;
    }

    [[nodiscard]] float gainReduction() const noexcept override {
        float deepest = 0.0f;
        for (const std::atomic<float>& r : reductions_) {
            deepest = std::max(deepest, r.load(std::memory_order_relaxed));
        }
        return deepest;
    }

    [[nodiscard]] std::size_t bands() const noexcept override {
        return bandsHeard_.load(std::memory_order_relaxed);
    }

    [[nodiscard]] float bandReduction(std::size_t band) const noexcept override {
        return band < kBands ? reductions_[band].load(std::memory_order_relaxed) : 0.0f;
    }

protected:
    void take(std::span<const double> values, bool snapping) noexcept override {
        const bool snap = snapping || !primed_;
        const bool was = changes();
        const std::size_t heard = core::multibandBands(values);
        bandsHeard_.store(heard, std::memory_order_relaxed);
        lowTan_.retune(crossoverTan(values[MbP::kLowCrossover], rate_), snap);
        highTan_.retune(crossoverTan(values[MbP::kHighCrossover], rate_), snap);
        depth_.retune(values[MbP::kDepth] / 100.0, kGlideFrames, snap);
        mix_.retune(values[MbP::kMix] / 100.0, kGlideFrames, snap);
        const double attack = values[MbP::kAttack] / 1000.0;
        const double release = values[MbP::kRelease] / 1000.0;
        timing_ = {.attack = pole(attack, rate_),
                   .release = pole(release, rate_),
                   .slowCharge = 0.0,
                   .slowRelease = 0.0,
                   .follows = 0.0,
                   .hold = 0,
                   .decoupled = false};
        compresses_ = false;
        for (std::size_t band = 0; band < kBands; ++band) {
            // With two bands the high band is the middle one's other half: it
            // hears with it and takes its gain, gliding there.
            const std::size_t own = heard == 3 || band < 2 ? band : 1;
            const double ratio = values[MbP::ratio(own)];
            curves_[band] = {.threshold = values[MbP::threshold(own)],
                             .slope = ratio >= 1.0 ? 1.0 / ratio : 1.0,
                             .knee = kKneeDb,
                             .range = kRangeDb};
            quiet_[band] = std::pow(10.0, (curves_[band].threshold - (kKneeDb / 2.0)) / 20.0);
            compresses_ = compresses_ || curves_[band].slope < 1.0;
            gains_[band].retune(values[MbP::gain(own)], kGlideFrames, snap);
        }
        joined_ = heard == 2;
        // Its tail: the release letting go from the deepest it may be to
        // next to nothing, after the crossovers' ringing.
        const double fall = std::log(kRangeDb / kTailFloorDb);
        tail_ = static_cast<std::int64_t>(std::ceil(release * fall * rate_)) +
                crossoverTail(std::max(kLowestCrossover, values[MbP::kLowCrossover]), rate_);
        if (!changes()) {
            for (std::atomic<float>& r : reductions_) {
                r.store(0.0f, std::memory_order_relaxed);
            }
        } else if (primed_ && !was) {
            clearState(); // back from passing the sound: from a reset state
        }
    }

    [[nodiscard]] bool changes() const noexcept override {
        bool gliding = mix_.left > 0 || depth_.left > 0;
        bool gained = false;
        for (const Moving& gain : gains_) {
            gliding = gliding || gain.left > 0;
            gained = gained || gain.now != 0.0;
        }
        return gliding || (mix_.now > 0.0 && ((depth_.now > 0.0 && compresses_) || gained));
    }

    [[nodiscard]] std::int64_t tailFrames() const noexcept override { return tail_; }

    void process(std::span<float> left, std::span<float> right) noexcept override {
        if (right.empty()) {
            run<false>(left, right);
        } else {
            run<true>(left, right);
        }
    }

    void clear() noexcept override {
        clearState();
        for (std::atomic<float>& r : reductions_) {
            r.store(0.0f, std::memory_order_relaxed);
        }
    }

private:
    void clearState() noexcept {
        filters_ = {};
        detectors_ = {};
    }

    // Over `left` and `right` (empty for mono), in place; the values in
    // locals, so that stores to the frames do not make them read again.
    template <bool kStereo>
    void run(std::span<float> left, std::span<float> right) noexcept {
        std::array<SideFilters, 2> filters = filters_;
        std::array<Detector, kBands> detectors = detectors_;
        std::array<Moving, kBands> gains = gains_;
        Glide lowTan = lowTan_;
        Glide highTan = highTan_;
        Moving depth = depth_;
        Moving mix = mix_;
        const std::array<Curve, kBands> curves = curves_;
        const std::array<double, kBands> quiet = quiet_;
        const Timing timing = timing_;
        const bool compresses = compresses_;
        const bool joined = joined_;
        Cut lowCut = Cut::at(static_cast<double>(lowTan.now));
        Cut highCut = Cut::at(static_cast<double>(highTan.now));
        std::array<double, kBands> deepest{};

        for (std::size_t i = 0; i < left.size(); ++i) {
            if (lowTan.gliding()) {
                lowCut = Cut::at(static_cast<double>(lowTan.next()));
            }
            if (highTan.gliding()) {
                highCut = Cut::at(static_cast<double>(highTan.next()));
            }
            depth.advance();
            mix.advance();
            for (Moving& gain : gains) {
                gain.advance();
            }
            std::array<float, kBands> bandsLeft{};
            std::array<float, kBands> bandsRight{};
            filters[0].run(lowCut, highCut, left[i], bandsLeft);
            if constexpr (kStereo) {
                filters[1].run(lowCut, highCut, right[i], bandsRight);
            }
            // What each band hears: the louder side's peak; with two bands,
            // the middle and the high bands as one.
            std::array<double, kBands> levels{};
            for (std::size_t band = 0; band < kBands; ++band) {
                const float l = std::abs(bandsLeft[band]);
                levels[band] =
                    static_cast<double>(kStereo ? std::max(l, std::abs(bandsRight[band])) : l);
            }
            if (joined) {
                const float l = std::abs(bandsLeft[1] + bandsLeft[2]);
                levels[1] = static_cast<double>(
                    kStereo ? std::max(l, std::abs(bandsRight[1] + bandsRight[2])) : l);
            }
            std::array<float, kBands> shares{};
            for (std::size_t band = 0; band < kBands; ++band) {
                double off = 0.0;
                if (joined && band == 2) {
                    // The middle band's, as it stands: its detector follows,
                    // so that three bands again go on from there.
                    detectors[2] = detectors[1];
                    off = detectors[2].fast;
                } else {
                    // A band its curve leaves alone lets go of what it took.
                    const bool heard = compresses && levels[band] >= quiet[band];
                    if (heard || !detectors[band].idle()) {
                        const double asked =
                            heard ? curves[band].reduction(kDbPerLog2 * fastLog2(levels[band]))
                                  : 0.0;
                        off = detectors[band].next(asked, timing);
                    }
                }
                const double taken = depth.now * off;
                deepest[band] = std::max(deepest[band], taken);
                const double gain = fastExp2((gains[band].now - taken) * kLog2PerDb);
                shares[band] = static_cast<float>((1.0 - mix.now) + (mix.now * gain));
            }
            left[i] = (bandsLeft[0] * shares[0]) + (bandsLeft[1] * shares[1]) +
                      (bandsLeft[2] * shares[2]);
            if constexpr (kStereo) {
                right[i] = (bandsRight[0] * shares[0]) + (bandsRight[1] * shares[1]) +
                           (bandsRight[2] * shares[2]);
            }
        }
        filters_ = filters;
        detectors_ = detectors;
        gains_ = gains;
        lowTan_ = lowTan;
        highTan_ = highTan;
        depth_ = depth;
        mix_ = mix;
        for (std::size_t band = 0; band < kBands; ++band) {
            reductions_[band].store(static_cast<float>(deepest[band]), std::memory_order_relaxed);
        }
    }

    double rate_;
    bool primed_ = false;
    // As its values stand.
    std::array<Curve, kBands> curves_{};
    std::array<double, kBands> quiet_{}; // the level below which a band's curve takes nothing
    Timing timing_{};
    bool compresses_ = false;
    bool joined_ = false; // two bands: the middle and the high as one
    std::int64_t tail_ = 0;
    Glide lowTan_{};
    Glide highTan_{};
    Moving depth_{};
    Moving mix_{};
    std::array<Moving, kBands> gains_{};
    // Its memory of the sound.
    std::array<SideFilters, 2> filters_{};
    std::array<Detector, kBands> detectors_{};
    // For the meters: how many bands are heard, and what each took off at
    // most in the last block.
    std::atomic<std::size_t> bandsHeard_{kBands};
    std::array<std::atomic<float>, kBands> reductions_{};
};

static_assert(std::atomic<float>::is_always_lock_free);
static_assert(std::atomic<std::size_t>::is_always_lock_free);

} // namespace

std::unique_ptr<EffectProcessor> makeMultiband(const core::Effect& effect, double sampleRate) {
    return std::make_unique<Multiband>(effect, sampleRate);
}

} // namespace ghostnote::audio::detail
