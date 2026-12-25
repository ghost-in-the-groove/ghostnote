// SPDX-License-Identifier: AGPL-3.0-or-later
// The modulation effects as the audio thread runs them (ADR-0426): a chorus
// and a flanger (one swept delay line each side), a phaser (allpass stages
// swept by a wave) and a tremolo (the level swung by a wave).
#include "modulation_core.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <numbers>
#include <span>
#include <type_traits>

namespace ghostnote::audio::detail {

namespace {

using core::EffectKind;

// How far a side's wave is from the other's at width 100 %: a quarter turn
// for the delays (the sides out of step but both moving), half a turn for
// the tremolo (one side up as the other goes down).
constexpr double kDelayShift = 0.25;
constexpr double kTremoloShift = 0.5;
// A delay's swing at depth 100 %, as a share of its middle.
constexpr double kChorusSwing = 0.6;
constexpr double kFlangerSwing = 0.9;
// The longest delay any of them reaches, in seconds (40 ms swung up by 60 %).
constexpr double kMostDelaySeconds = 0.07;
// A tail ends once its feedback has fallen this far: -100 dB.
constexpr double kTailLevel = 1e-5;
constexpr double kMostTailSeconds = 5.0;
// The phaser's corner frequency, in Hz, in the middle of its sweep, and how
// many octaves each way it sweeps at depth 100 %.
constexpr double kPhaserMiddle = 600.0;
constexpr double kPhaserOctaves = 2.0;
// A phaser's coefficients are worked out afresh every this many frames.
constexpr std::int64_t kCoefficientFrames = 8;
constexpr std::size_t kMostStages = 8;
// The vibe's four stages, their corner frequencies as multiples of the
// sweep's: uneven, as the rotary-speaker pedals' are.
constexpr std::array<double, 4> kVibeRatios = {0.5, 1.0, 2.2, 4.8};
// The soft square's steepness.
constexpr double kSquareSteepness = 5.0;

// Frames a tail of `loops` passes of `loopSeconds` lasts, each `feedback`
// of the last.
[[nodiscard]] std::int64_t feedbackTail(double feedback, double loopSeconds, double rate,
                                        double floorSeconds) noexcept {
    const double magnitude = std::abs(feedback);
    double seconds = floorSeconds;
    if (magnitude > 0.01) {
        seconds += loopSeconds * std::log(kTailLevel) / std::log(magnitude);
    }
    return static_cast<std::int64_t>(std::ceil(std::min(seconds, kMostTailSeconds) * rate));
}

// The chorus and the flanger: one swept delay line a side, the flanger with
// feedback. `Flanger` tells them apart at compile time.
template <bool Flanger>
class SweptDelay final : public Swept {
public:
    using P = std::conditional_t<Flanger, core::FlangerParameter, core::ChorusParameter>;

    SweptDelay(const core::Effect& effect, double sampleRate) : Swept(effect, sampleRate) {
        const auto frames = static_cast<std::size_t>(std::ceil(kMostDelaySeconds * sampleRate));
        lines_[0].size(frames);
        lines_[1].size(frames);
        takeFirst();
    }

protected:
    void take(std::span<const double> values, bool snap) noexcept override {
        lfo_.set(values[P::kRate], values[P::kRateNote]);
        depth_.retune(values[P::kDepth] / 100.0, snap);
        delay_.retune(values[P::kDelay] / 1000.0 * rate_, snap);
        width_.retune(values[P::kWidth] / 100.0, snap);
        mix_.retune(values[P::kMix] / 100.0, snap);
        if constexpr (Flanger) {
            feedback_.retune(values[P::kFeedback] / 100.0, snap);
            loop_ = values[P::kDelay] / 1000.0;
        }
        retail();
    }

    [[nodiscard]] bool changes() const noexcept override {
        return mix_.left > 0 || mix_.now != 0.0f;
    }

    [[nodiscard]] std::int64_t tailFrames() const noexcept override { return tail_; }

    void process(std::span<float> left, std::span<float> right) noexcept override {
        const bool stereo = !right.empty();
        for (std::size_t i = 0; i < left.size(); ++i) {
            const double at = lfo_.step();
            const float depth = depth_.next();
            const float middle = delay_.next();
            const float width = width_.next();
            const float mix = mix_.next();
            const float feedback = Flanger ? feedback_.next() : 0.0f;
            const float swing =
                static_cast<float>(Flanger ? kFlangerSwing : kChorusSwing) * depth * middle;
            left[i] = side(0, left[i], at, 0.0, middle, swing, feedback, mix);
            if (stereo) {
                right[i] = side(1, right[i], at, kDelayShift * static_cast<double>(width), middle,
                                swing, feedback, mix);
            }
        }
        age_ += static_cast<std::int64_t>(left.size());
    }

    void resume() noexcept override { clear(); }

    void clear() noexcept override {
        lines_[0].clear();
        lines_[1].clear();
        wet_ = {};
        lfo_.reset();
        age_ = 0;
        retail();
    }

private:
    float side(std::size_t side, float x, double at, double shift, float middle, float swing,
               float feedback, float mix) noexcept {
        const float wave = sineAt(at, shift);
        const float delay = std::max(middle + (swing * wave), 2.0f);
        Line& line = lines_[side];
        line.write(flush(x + (feedback * wet_[side])));
        const float wet = flush(line.read(delay));
        wet_[side] = wet;
        return (x * (1.0f - mix)) + (wet * mix);
    }

    void retail() noexcept {
        const double longest = (Flanger ? 1.0 + kFlangerSwing : 1.0 + kChorusSwing) *
                               (static_cast<double>(delay_.to) / rate_);
        tail_ = Flanger ? feedbackTail(static_cast<double>(feedback_.to), loop_, rate_, longest)
                        : static_cast<std::int64_t>(std::ceil(longest * rate_));
    }

    std::array<Line, 2> lines_{};
    std::array<float, 2> wet_{};
    Glide depth_{};
    Glide delay_{};
    Glide width_{};
    Glide mix_{};
    Glide feedback_{};
    double loop_ = 0.0;
    std::int64_t tail_ = 0;
    std::int64_t age_ = 0;
};

// The phaser: allpass stages, their corner frequencies swept by a wave.
class Phaser final : public Swept {
public:
    using P = core::PhaserParameter;

    Phaser(const core::Effect& effect, double sampleRate) : Swept(effect, sampleRate) {
        takeFirst();
    }

protected:
    void take(std::span<const double> values, bool snap) noexcept override {
        lfo_.set(values[P::kRate], values[P::kRateNote]);
        depth_.retune(values[P::kDepth] / 100.0, snap);
        vibe_ = values[P::kVibe] != 0.0;
        stages_ =
            vibe_ ? kVibeRatios.size() : 4 + (2 * static_cast<std::size_t>(values[P::kStages]));
        // The vibe has no feedback, whatever it is set to.
        feedback_.retune(vibe_ ? 0.0 : values[P::kFeedback] / 100.0, snap);
        width_.retune(values[P::kWidth] / 100.0, snap);
        mix_.retune(values[P::kMix] / 100.0, snap);
        retail();
    }

    [[nodiscard]] bool changes() const noexcept override {
        return mix_.left > 0 || mix_.now != 0.0f;
    }

    [[nodiscard]] std::int64_t tailFrames() const noexcept override { return tail_; }

    void process(std::span<float> left, std::span<float> right) noexcept override {
        const bool stereo = !right.empty();
        for (std::size_t i = 0; i < left.size(); ++i) {
            const double at = lfo_.step();
            const float depth = depth_.next();
            const float feedback = feedback_.next();
            const float width = width_.next();
            const float mix = mix_.next();
            if (age_ % kCoefficientFrames == 0) {
                sweep(0, at, 0.0, depth);
                if (stereo) {
                    sweep(1, at, kDelayShift * static_cast<double>(width), depth);
                }
            }
            ++age_;
            left[i] = side(0, left[i], feedback, mix);
            if (stereo) {
                right[i] = side(1, right[i], feedback, mix);
            }
        }
    }

    void resume() noexcept override { clear(); }

    void clear() noexcept override {
        state_ = {};
        last_ = {};
        lfo_.reset();
        age_ = 0;
        retail();
    }

private:
    // Side `side`'s coefficients for the wave at `at`.
    void sweep(std::size_t side, double at, double shift, float depth) noexcept {
        const double octaves =
            kPhaserOctaves * static_cast<double>(depth) * static_cast<double>(sineAt(at, shift));
        const double centre = kPhaserMiddle * std::exp2(octaves);
        for (std::size_t s = 0; s < stages_; ++s) {
            const double corner = std::min(centre * (vibe_ ? kVibeRatios[s] : 1.0), 0.45 * rate_);
            const double t = std::tan(std::numbers::pi * corner / rate_);
            coefficient_[side][s] = static_cast<float>((1.0 - t) / (1.0 + t));
        }
    }

    float side(std::size_t side, float x, float feedback, float mix) noexcept {
        float y = flush(x + (feedback * last_[side]));
        for (std::size_t s = 0; s < stages_; ++s) {
            const float a = coefficient_[side][s];
            float& z = state_[side][s];
            const float out = (a * y) + z;
            z = flush(y - (a * out));
            y = out;
        }
        last_[side] = y;
        return (x * (1.0f - mix)) + (y * mix);
    }

    void retail() noexcept {
        tail_ = feedbackTail(static_cast<double>(feedback_.to), 0.002, rate_, 0.25);
    }

    std::array<std::array<float, kMostStages>, 2> state_{};
    std::array<std::array<float, kMostStages>, 2> coefficient_{};
    std::array<float, 2> last_{};
    std::size_t stages_ = 4;
    bool vibe_ = false;
    Glide depth_{};
    Glide feedback_{};
    Glide width_{};
    Glide mix_{};
    std::int64_t tail_ = 0;
    std::int64_t age_ = 0;
};

// The tremolo: the level swung between full and 1 - depth.
class Tremolo final : public Swept {
public:
    using P = core::TremoloParameter;

    Tremolo(const core::Effect& effect, double sampleRate) : Swept(effect, sampleRate) {
        takeFirst();
    }

protected:
    void take(std::span<const double> values, bool snap) noexcept override {
        lfo_.set(values[P::kRate], values[P::kRateNote]);
        depth_.retune(values[P::kDepth] / 100.0, snap);
        shape_ = static_cast<core::TremoloShape>(values[P::kShape]);
        width_.retune(values[P::kWidth] / 100.0, snap);
    }

    [[nodiscard]] bool changes() const noexcept override {
        return depth_.left > 0 || depth_.now != 0.0f;
    }

    [[nodiscard]] std::int64_t tailFrames() const noexcept override { return 0; }

    void process(std::span<float> left, std::span<float> right) noexcept override {
        const bool stereo = !right.empty();
        for (std::size_t i = 0; i < left.size(); ++i) {
            const double at = lfo_.step();
            const float depth = depth_.next();
            const float width = width_.next();
            left[i] *= gain(at, depth);
            if (stereo) {
                right[i] *= gain(at + (kTremoloShift * static_cast<double>(width)), depth);
            }
        }
    }

    void clear() noexcept override { lfo_.reset(); }

private:
    // The level at place `at` of the turn: 1 at the wave's top.
    [[nodiscard]] float gain(double at, float depth) const noexcept {
        at -= std::floor(at);
        float up = 0.0f; // 0 at the bottom, 1 at the top
        switch (shape_) {
        case core::TremoloShape::Sine:
            up = 0.5f + (0.5f * sineAt(at));
            break;
        case core::TremoloShape::Triangle:
            up = static_cast<float>(at < 0.5 ? 2.0 * at : 2.0 - (2.0 * at));
            break;
        case core::TremoloShape::Square:
            up = 0.5f + (0.5f * static_cast<float>(
                                    std::tanh(kSquareSteepness * static_cast<double>(sineAt(at))) /
                                    std::tanh(kSquareSteepness)));
            break;
        }
        return 1.0f - (depth * (1.0f - up));
    }

    core::TremoloShape shape_ = core::TremoloShape::Sine;
    Glide depth_{};
    Glide width_{};
};

} // namespace

std::unique_ptr<EffectProcessor> makeModulation(const core::Effect& effect, double sampleRate) {
    switch (effect.kind) {
    case EffectKind::Chorus:
        return std::make_unique<SweptDelay<false>>(effect, sampleRate);
    case EffectKind::Flanger:
        return std::make_unique<SweptDelay<true>>(effect, sampleRate);
    case EffectKind::Phaser:
        return std::make_unique<Phaser>(effect, sampleRate);
    case EffectKind::Tremolo:
        return std::make_unique<Tremolo>(effect, sampleRate);
    default:
        return nullptr;
    }
}

} // namespace ghostnote::audio::detail
