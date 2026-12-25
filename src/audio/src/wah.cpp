// SPDX-License-Identifier: AGPL-3.0-or-later
// The wah as the audio thread runs it (ADR-0431): one resonant band-pass (a
// state-variable filter, which stays stable while its centre moves) whose
// centre is swept between two frequencies by a position from 0 to 1, along
// the exponential curve a pedal's rocker gives; the position comes from the
// value it was set to or a lane it follows, or from the level of the sound.
// It is eased by a lag before it moves the filter, so that a step in it (a
// mark, a note) glides and never zips. Everything advances a sample at a
// time, with the filter's coefficients made every kRefresh samples counted
// from the last reset, so what a block holds never depends on how the frames
// were split.
#include "effect_parts.hpp"
#include "effect_processor.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <numbers>
#include <span>

namespace ghostnote::audio::detail {

namespace {

using P = core::WahParameter;

// The filter's centre is made again this often, in samples.
constexpr int kRefresh = 16;
// The level that opens the pedal all the way at sensitivity 0 and 100 %:
// the level is multiplied by 2 up to 40.
constexpr double kLeastGain = 2.0;
constexpr double kMostGain = 40.0;
// The sound a frame after its input stopped is gone by this long.
constexpr double kTailSeconds = 0.1;

// One side's state-variable filter (a trapezoidal integrator pair).
struct Side {
    float ic1 = 0.0f;
    float ic2 = 0.0f;

    // The band-pass, with a peak of 1 at the centre when `k` is 1 / Q.
    float run(float x, float a1, float a2, float a3, float k) noexcept {
        const float v3 = x - ic2;
        const float v1 = flush((a1 * ic1) + (a2 * v3));
        const float v2 = flush(ic2 + (a2 * ic1) + (a3 * v3));
        ic1 = (2.0f * v1) - ic1;
        ic2 = (2.0f * v2) - ic2;
        return k * v1;
    }
};

class Wah final : public EffectProcessor {
public:
    Wah(const core::Effect& effect, double sampleRate)
        : EffectProcessor(effect), rate_(sampleRate) {
        takeFirst();
        settle();
    }

protected:
    void take(std::span<const double> values, bool snap) noexcept override {
        envelope_ = static_cast<core::WahMode>(values[P::kMode]) == core::WahMode::Envelope;
        low_ = values[P::kLow];
        high_ = std::max(values[P::kHigh], low_ + 1.0);
        position_.retune(values[P::kPosition] / 100.0, snap);
        resonance_.retune(values[P::kResonance], snap);
        mix_.retune(values[P::kMix] / 100.0, snap);
        const double sensitivity = values[P::kSensitivity] / 100.0;
        gain_ = kLeastGain + ((kMostGain - kLeastGain) * sensitivity);
        attack_ = coefficient(values[P::kAttack]);
        release_ = coefficient(values[P::kRelease]);
        lag_ = values[P::kLag] > 0.0 ? coefficient(values[P::kLag]) : 1.0;
        if (snap) {
            smooth_ = static_cast<double>(position_.now);
        }
    }

    [[nodiscard]] bool changes() const noexcept override {
        return mix_.left > 0 || mix_.now != 0.0f;
    }

    [[nodiscard]] std::int64_t tailFrames() const noexcept override {
        return static_cast<std::int64_t>(std::ceil(kTailSeconds * rate_));
    }

    void process(std::span<float> left, std::span<float> right) noexcept override {
        const bool stereo = !right.empty();
        for (std::size_t i = 0; i < left.size(); ++i) {
            const float set = position_.next();
            const float q = resonance_.next();
            const float mix = mix_.next();
            double target = static_cast<double>(set);
            if (envelope_) {
                const double level =
                    std::abs(static_cast<double>(stereo ? 0.5f * (left[i] + right[i]) : left[i]));
                follow_ += (level - follow_) * (level > follow_ ? attack_ : release_);
                follow_ = static_cast<double>(flush(static_cast<float>(follow_)));
                // The set position is where the sweep starts; the level
                // opens it from there.
                target += (1.0 - target) * std::min(1.0, follow_ * gain_);
            }
            smooth_ += (target - smooth_) * lag_;
            if (until_ == 0) {
                retuneFilter(smooth_, static_cast<double>(q));
                until_ = kRefresh;
            }
            --until_;
            const float dryLeft = left[i];
            left[i] = (dryLeft * (1.0f - mix)) + (mix * sides_[0].run(dryLeft, a1_, a2_, a3_, k_));
            if (stereo) {
                const float dryRight = right[i];
                right[i] =
                    (dryRight * (1.0f - mix)) + (mix * sides_[1].run(dryRight, a1_, a2_, a3_, k_));
            }
        }
    }

    void resume() noexcept override { clear(); }

    void clear() noexcept override {
        sides_ = {};
        follow_ = 0.0;
        smooth_ = static_cast<double>(position_.now);
        until_ = 0;
    }

private:
    // The share of the way a sample goes in `ms` (to 63 %).
    [[nodiscard]] double coefficient(double ms) const noexcept {
        return 1.0 - std::exp(-1.0 / (std::max(ms, 0.01) * 0.001 * rate_));
    }

    // The band's centre at `position` of the sweep, as the coefficients.
    void retuneFilter(double position, double q) noexcept {
        const double hertz = low_ * std::pow(high_ / low_, std::clamp(position, 0.0, 1.0));
        const double g = std::tan(std::numbers::pi * std::min(hertz, 0.45 * rate_) / rate_);
        const double k = 1.0 / std::max(q, 0.1);
        const double a1 = 1.0 / (1.0 + (g * (g + k)));
        a1_ = static_cast<float>(a1);
        a2_ = static_cast<float>(g * a1);
        a3_ = static_cast<float>(g * g * a1);
        k_ = static_cast<float>(k);
    }

    // Where it stands before the first frame: the position as it was set.
    void settle() noexcept {
        smooth_ = static_cast<double>(position_.now);
        retuneFilter(smooth_, static_cast<double>(resonance_.now));
        until_ = kRefresh;
    }

    double rate_;
    bool envelope_ = false;
    double low_ = 350.0;
    double high_ = 2200.0;
    double gain_ = 1.0;
    double attack_ = 1.0;
    double release_ = 1.0;
    double lag_ = 1.0;
    double follow_ = 0.0;
    double smooth_ = 0.0;
    int until_ = 0;
    float a1_ = 0.0f;
    float a2_ = 0.0f;
    float a3_ = 0.0f;
    float k_ = 1.0f;
    std::array<Side, 2> sides_{};
    Glide position_{};
    Glide resonance_{};
    Glide mix_{};
};

} // namespace

std::unique_ptr<EffectProcessor> makeWah(const core::Effect& effect, double sampleRate) {
    return std::make_unique<Wah>(effect, sampleRate);
}

} // namespace ghostnote::audio::detail
