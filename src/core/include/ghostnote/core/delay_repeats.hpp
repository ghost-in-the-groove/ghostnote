// SPDX-License-Identifier: AGPL-3.0-or-later
// What a delay does to a single sound (ADR-0346, ADR-0413, ADR-0446): when
// each repeat comes, how loud it is, what its cuts have taken from its highs
// and its lows, and which side it is on, worked out from the values and the
// tempo when one of them changes, never while the sound plays. The delay in
// `ghostnote_audio` runs the same loop, and its tests hold the numbers to
// what an impulse comes out as, so that what a window draws is what is heard.
#pragma once

#include "mix_effects.hpp"

#include <array>
#include <cstddef>
#include <span>

namespace ghostnote::core {

/// The longest time a delay reaches, in ms or in note values, in seconds: the
/// room its line has.
inline constexpr double kMostDelaySeconds = 4.0;
/// The nearest repeats come, in seconds: the line's own least delay.
inline constexpr double kLeastDelaySeconds = 0.0001;

/// The seconds between a delay's repeats: its time in ms, or its note value at
/// `secondsPerWhole` seconds a whole note when it follows the tempo; held to
/// kMostDelaySeconds.
[[nodiscard]] double delaySeconds(std::span<const double> values, double secondsPerWhole) noexcept;

/// What one pass of a delay's cuts (its low cut and its high cut, each a
/// second-order Butterworth filter) does to `frequency` Hz at `sampleRate`, in
/// dB: 0 or less.
[[nodiscard]] double delayCutsDb(std::span<const double> values, double sampleRate,
                                 double frequency) noexcept;

/// One repeat of a single sound that goes in at the middle of the stereo
/// field.
struct DelayRepeat {
    /// When it comes, in seconds after the sound.
    double seconds = 0.0;
    /// Its level against the sound going in, in dB, at the middle frequency
    /// (DelayRepeats::kMiddleHz): the mix, the feedback its turn of the loop
    /// asks and the cuts' loss in each pass; -inf for none.
    double levelDb = 0.0;
    /// The same at the high and at the low frequency, which the cuts take most
    /// from.
    double highsDb = 0.0;
    double lowsDb = 0.0;
    /// Whether it comes out of the right side: in ping-pong, every second
    /// repeat.
    bool right = false;
};

/// The repeats of a delay, kept until the values or the tempo change.
class DelayRepeats {
public:
    /// The most repeats listed.
    static constexpr std::size_t kMost = 32;
    /// The repeats listed end once one is this far below the first, in dB.
    static constexpr double kRangeDb = 60.0;
    /// The frequencies of the levels each repeat tells.
    static constexpr double kMiddleHz = 1000.0;
    static constexpr double kHighsHz = 8000.0;
    static constexpr double kLowsHz = 100.0;
    /// The rate the cuts are worked out at when the song's is not known.
    static constexpr double kRate = 48000.0;

    /// Works the repeats out for a delay's `values` (in the order of
    /// core::DelayParameter) at `secondsPerWhole` and `sampleRate`, unless
    /// every value they depend on is what they were worked out from. Returns
    /// whether they changed.
    bool take(std::span<const double> values, double secondsPerWhole, double sampleRate = kRate);

    /// The repeats, the first first: none before the first `take()`.
    [[nodiscard]] std::span<const DelayRepeat> repeats() const noexcept {
        return {repeats_.data(), count_};
    }
    /// The seconds between repeats.
    [[nodiscard]] double seconds() const noexcept { return seconds_; }
    /// Whether the sound goes between the sides, and whether the cuts act.
    [[nodiscard]] bool pingPong() const noexcept { return pingPong_; }
    [[nodiscard]] bool lowCut() const noexcept { return lowCut_; }
    [[nodiscard]] bool highCut() const noexcept { return highCut_; }
    /// The feedback, 0 to 1.
    [[nodiscard]] double feedback() const noexcept { return feedback_; }

private:
    static constexpr std::size_t kDepends = 7;

    std::array<DelayRepeat, kMost> repeats_{};
    std::size_t count_ = 0;
    std::array<double, kDepends + 2> held_{};
    bool primed_ = false;
    double seconds_ = 0.0;
    double feedback_ = 0.0;
    bool pingPong_ = false;
    bool lowCut_ = false;
    bool highCut_ = false;
};

} // namespace ghostnote::core
