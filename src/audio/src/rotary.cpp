// SPDX-License-Identifier: AGPL-3.0-or-later
// The rotary speaker as the audio thread runs it (ADR-0428): the sound split
// at a crossover into what a horn plays and what a drum plays, each turning
// at its own speed; each rotor's turning moves its source towards and away
// from a mic (a Doppler shift, from a delay line read at a delay that swings)
// and points it at the mic or away (a swell, from a level that swings); two
// mics stand a width apart, so that the two sides differ. A new speed is
// moved to as a rotor's weight lets it, the drum slower than the horn.
#include "modulation_core.hpp"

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

using P = core::RotaryParameter;

// The drum turns a little slower than the horn, and takes three times as
// long to get to a new speed.
constexpr double kDrumSpeed = 0.9;
constexpr double kDrumWeight = 3.0;
// A rotor's rate goes most of the way (95 %) to a new one in the ramp.
constexpr double kRampTimeConstants = 3.0;
// Where each rotor's source stands from the mic: its delay in seconds at rest,
// and how far the turning swings it (about the radius over the speed of
// sound).
constexpr double kHornBase = 0.0015;
constexpr double kHornSwing = 0.0005;
constexpr double kDrumBase = 0.0020;
constexpr double kDrumSwing = 0.0009;
// How far each rotor's level swings at depth 100 %: the horn is quite
// directional, the drum hardly.
constexpr float kHornSwell = 0.6f;
constexpr float kDrumSwell = 0.3f;
// The mics stand a quarter turn apart at width 100 %.
constexpr double kMicShift = 0.25;
// The most delay any read reaches, in seconds.
constexpr double kMostDelay = 0.004;
// The sound a frame after its input stopped is gone by this long.
constexpr double kTailSeconds = 0.05;

// A rotor: its rate eased to where it is going, its place in the turn.
struct Rotor {
    double phase = 0.0;
    double rate = 0.0;   // turns a second now
    double target = 0.0; // and where it is going
    double ease = 0.0;   // the share of the way a frame goes

    double step(double sampleRate) noexcept {
        rate += (target - rate) * ease;
        const double at = phase;
        phase += rate / sampleRate;
        phase -= std::floor(phase);
        return at;
    }
};

class Rotary final : public EffectProcessor {
public:
    Rotary(const core::Effect& effect, double sampleRate)
        : EffectProcessor(effect), rate_(sampleRate) {
        const auto frames = static_cast<std::size_t>(std::ceil(kMostDelay * sampleRate));
        horn_.size(frames);
        drum_.size(frames);
        takeFirst();
    }

protected:
    void take(std::span<const double> values, bool snap) noexcept override {
        const bool fast =
            static_cast<core::RotarySpeed>(values[P::kSpeed]) == core::RotarySpeed::Fast;
        const double speed = fast ? values[P::kFast] : values[P::kSlow];
        const double ramp = std::max(values[P::kRamp], 0.01);
        hornRotor_.target = speed;
        drumRotor_.target = speed * kDrumSpeed;
        hornRotor_.ease = 1.0 - std::exp(-kRampTimeConstants / (ramp * rate_));
        drumRotor_.ease = 1.0 - std::exp(-kRampTimeConstants / (ramp * kDrumWeight * rate_));
        if (snap) {
            hornRotor_.rate = hornRotor_.target;
            drumRotor_.rate = drumRotor_.target;
        }
        cut_.tune(values[P::kCrossover], rate_);
        depth_.retune(values[P::kDepth] / 100.0, snap);
        hornGain_.retune(std::pow(10.0, values[P::kBalance] / 20.0), snap);
        width_.retune(values[P::kWidth] / 100.0, snap);
        mix_.retune(values[P::kMix] / 100.0, snap);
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
            const float depth = depth_.next();
            const float horn = hornGain_.next();
            const float width = width_.next();
            const float mix = mix_.next();
            const double hornAt = hornRotor_.step(rate_);
            const double drumAt = drumRotor_.step(rate_);
            const float in = stereo ? 0.5f * (left[i] + right[i]) : left[i];
            // The crossover: a fourth-order Linkwitz-Riley pair.
            const float low = flush(lowState_[1].low(cut_, lowState_[0].low(cut_, in)));
            const float high = flush(highState_[1].high(cut_, highState_[0].high(cut_, in)));
            horn_.write(high);
            drum_.write(low);
            left[i] = mic(left[i], hornAt, drumAt, 0.0, depth, horn, mix);
            if (stereo) {
                right[i] = mic(right[i], hornAt, drumAt, kMicShift * static_cast<double>(width),
                               depth, horn, mix);
            }
        }
    }

    void resume() noexcept override { clear(); }

    void clear() noexcept override {
        horn_.clear();
        drum_.clear();
        lowState_ = {};
        highState_ = {};
        hornRotor_.phase = 0.0;
        drumRotor_.phase = 0.0;
        hornRotor_.rate = hornRotor_.target;
        drumRotor_.rate = drumRotor_.target;
    }

private:
    // What a mic `shift` turns round hears of the dry `x` and the two rotors.
    float mic(float x, double hornAt, double drumAt, double shift, float depth, float horn,
              float mix) noexcept {
        const float hornWave = sineAt(hornAt, -shift);
        const float drumWave = sineAt(drumAt, -shift);
        const auto d = static_cast<double>(depth);
        const auto hornDelay = static_cast<float>(
            (kHornBase + (kHornSwing * d * static_cast<double>(hornWave))) * rate_);
        const auto drumDelay = static_cast<float>(
            (kDrumBase + (kDrumSwing * d * static_cast<double>(drumWave))) * rate_);
        // The level is at its most while the source stands nearest (its
        // delay at its least).
        const float hornLevel = 1.0f - (kHornSwell * depth * 0.5f * (1.0f + hornWave));
        const float drumLevel = 1.0f - (kDrumSwell * depth * 0.5f * (1.0f + drumWave));
        const float wet =
            flush((horn * hornLevel * horn_.read(hornDelay)) + (drumLevel * drum_.read(drumDelay)));
        return (x * (1.0f - mix)) + (wet * mix);
    }

    double rate_;
    Line horn_;
    Line drum_;
    Rotor hornRotor_{};
    Rotor drumRotor_{};
    Cut cut_{};
    std::array<CutState, 2> lowState_{};
    std::array<CutState, 2> highState_{};
    Glide depth_{};
    Glide hornGain_{};
    Glide width_{};
    Glide mix_{};
};

} // namespace

std::unique_ptr<EffectProcessor> makeRotary(const core::Effect& effect, double sampleRate) {
    return std::make_unique<Rotary>(effect, sampleRate);
}

} // namespace ghostnote::audio::detail
