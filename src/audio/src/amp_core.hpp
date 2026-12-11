// SPDX-License-Identifier: AGPL-3.0-or-later
// The amp's core (ADR-0416): two or three driven stages with a coupling
// filter and a roll-off after each, all inside one oversampled section, then
// a passive tone stack (Yeh and Smith, "Discretization of the '59 Fender
// Bassman tone stack", DAFx 2006) as one third-order filter worked out from
// its components, a presence shelf and the master level. The stages are data
// (AmpStage) over the saturation core's shaper. The amp keeps its own section:
// sharing one with neighbouring drives was measured to cost more or alias
// more (ADR-0410, section 4).
#pragma once

#include <ghostnote/core/mix_effects.hpp>

#include "oversampler.hpp"
#include "saturation_core.hpp"

#include <array>
#include <complex>
#include <cstddef>
#include <cstdint>
#include <span>

namespace ghostnote::audio::detail {

/// One driven stage: its curve, the bias before it and the gain into it.
struct AmpStage {
    Curve curve = Curve::Soft;
    double bias = 0.0;
    double gain = 1.0; ///< linear, into the curve
};

/// The tone stack's three knobs as the network's pot positions, 0 to 1: the
/// treble and the middle linear, the bass logarithmic.
struct ToneStackKnobs {
    double treble = 0.5;
    double bass = 0.5;
    double middle = 0.5;
};

/// The knobs' `percent` values (0 to 100) as pot positions.
[[nodiscard]] ToneStackKnobs toneStackKnobs(double bass, double middle, double treble) noexcept;

/// The stack's analog transfer function at `frequency` Hz, from the published
/// coefficients (the test's reference).
[[nodiscard]] std::complex<double> toneStackAnalog(const ToneStackKnobs& knobs,
                                                   double frequency) noexcept;

/// The stack's digital filter at `rate`, by the bilinear transform: the
/// numerator and denominator in z^-1, a[0] = 1.
struct ToneStackFilter {
    std::array<double, 4> b{};
    std::array<double, 4> a{1.0, 0.0, 0.0, 0.0};
    /// Its slowest pole's time constant, in seconds (a bound).
    double slowest = 0.0;
};
[[nodiscard]] ToneStackFilter toneStackFilter(const ToneStackKnobs& knobs, double rate) noexcept;

/// The digital filter's response at `frequency` Hz.
[[nodiscard]] std::complex<double> toneStackResponse(const ToneStackFilter& filter, double rate,
                                                     double frequency) noexcept;

/// How the amp sounds.
struct AmpSettings {
    std::array<AmpStage, 3> stages{};
    std::size_t count = 2;   ///< the stages in use
    double inputCut = 40.0;  ///< Hz, a one-pole high-pass before the section
    double coupling = 40.0;  ///< Hz, the high-pass after each stage
    double rolloff = 9000.0; ///< Hz, the low-pass after each stage
    ToneStackKnobs stack{};  ///< the tone stack
    double presenceDb = 0.0; ///< the shelf after the stack, 0 to 9
    double presenceFrequency = 3500.0;
    double master = 1.0;    ///< linear, after the presence
    std::size_t factor = 4; ///< the oversampling: 4, or 8 in an export
};

/// The core's settings for an amp's `values` (ADR-0416): its voicing's
/// stages and filters, the gain knob spread over the stages, the stack, the
/// presence and the master; 8x when `exporting`, else 4x.
[[nodiscard]] AmpSettings ampSettings(std::span<const double> values, bool exporting) noexcept;

/// The core: real-time safe once made; set() works coefficients out only
/// when called, process() never allocates, locks or throws. From a reset
/// state silence in gives exactly silence out; states are flushed below 1e-20
/// on a grid counted from reset, and the knobs glide on a grid counted from
/// the glide's start, so that the output does not depend on how the frames
/// are split.
class AmpCore {
public:
    /// At `sampleRate`, oversampling up to 8x. Not real-time safe.
    explicit AmpCore(double sampleRate);

    /// Audio thread: sounds as `settings` say from now on: the gains, the
    /// stack, the presence and the master glide there over `glide` frames (at
    /// once for 0), the rest at once. A new voicing or factor starts from a
    /// reset state.
    void set(const AmpSettings& settings, std::size_t glide) noexcept;

    [[nodiscard]] const AmpSettings& settings() const noexcept { return settings_; }

    /// Audio thread: runs `left` and `right` (empty for mono) in place.
    void process(std::span<float> left, std::span<float> right) noexcept;

    /// Audio thread: forgets the sound before, as after silence.
    void reset() noexcept;

    /// How late it gives the sound at 0 Hz, in frames.
    [[nodiscard]] double latency() const noexcept;

    /// The frames it may still sound for once its input is silent.
    [[nodiscard]] std::int64_t tailFrames() const noexcept { return tail_; }

private:
    struct Ramp {
        double now = 0.0;
        double to = 0.0;
        double step = 0.0;
        std::size_t left = 0;

        void go(double target, std::size_t frames) noexcept;
        [[nodiscard]] double at(std::size_t i) const noexcept {
            return i < left ? now + (step * static_cast<double>(i + 1)) : to;
        }
        void advance(std::size_t frames) noexcept;
    };

    // One stage's memory in one channel.
    struct StageState {
        Shaper shaper;
        float dcIn = 0.0f;
        float dcOut = 0.0f;
        float lowpass = 0.0f;
    };
    struct Channel {
        FirstOrder inputCut;
        std::array<StageState, 3> stages;
        std::array<double, 3> stack{}; // the tone stack's transposed state
        Biquad presence;
    };

    void design() noexcept;
    void designStack(const ToneStackKnobs& knobs, double presenceDb) noexcept;
    void flush() noexcept;
    // `frames` of one channel through the stages, at the top rate.
    void stages(Channel& channel, std::span<float> frames) noexcept;
    // The stack, the presence and the master over `frames` at the base rate.
    void finish(Channel& channel, std::span<float> frames) noexcept;
    // Moves the knobs one step along their glide, when it is time.
    void stepGlide() noexcept;

    double rate_;
    AmpSettings settings_{};
    Oversampler oversampler_;
    std::array<Channel, 2> channels_{};
    std::array<Ramp, 3> gains_;      // at the top rate
    Ramp master_;                    // at the base rate
    std::array<float, 3> offsets_{}; // each stage's output for silence
    float dcPass_ = 1.0f;
    float lowpassGain_ = 0.0f;
    float inputPass_ = 1.0f;
    ToneStackFilter stack_{};
    // The stack and presence glide from `from_` to `to_` in steps of
    // kStep frames counted from the glide's start.
    ToneStackKnobs knobsFrom_{};
    ToneStackKnobs knobsTo_{};
    double presenceFrom_ = 0.0;
    double presenceTo_ = 0.0;
    std::size_t glideLength_ = 0;
    std::size_t glideDone_ = 0;
    std::size_t age_ = 0; // frames since reset, for the flush grid
    std::int64_t tail_ = 0;
};

} // namespace ghostnote::audio::detail
