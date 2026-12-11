// SPDX-License-Identifier: AGPL-3.0-or-later
// What the modulation effects share (ADR-0426): a slow wave whose rate is in
// Hz or in note values from the tempo, and a delay line read between its
// samples. Everything advances a sample at a time, so that what a block
// holds never depends on how the frames were split.
#pragma once

#include "effect_parts.hpp"
#include "effect_processor.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <vector>

namespace ghostnote::audio::detail {

/// The turns of a slow wave: its rate in Hz, or one turn per note value of
/// the song's tempo. Only its rate follows the song, never its place in the
/// turn: that is counted from the last reset (as the delay's wobble is,
/// ADR-0412), so that a render and playback agree.
class Lfo {
public:
    explicit Lfo(double sampleRate) : rate_(sampleRate) {}

    /// Its rate in `hz`, or `note` (a TempoSync's place; 0 for off) when on.
    void set(double hz, double note) noexcept {
        hz_ = hz;
        wholes_ = syncWholes(note);
        retune();
    }

    /// The song is at `secondsPerWhole` seconds a whole note.
    void tempo(double secondsPerWhole) noexcept {
        perWhole_ = secondsPerWhole;
        if (wholes_ > 0.0) {
            retune();
        }
    }

    /// Where it stands in its turn (0 up to 1) and a frame on.
    double step() noexcept {
        const double at = phase_;
        phase_ += turn_;
        if (phase_ >= 1.0) {
            phase_ -= 1.0;
        }
        return at;
    }

    void reset() noexcept { phase_ = 0.0; }

    /// Its turns a second, as the values and the tempo stand.
    [[nodiscard]] double hertz() const noexcept { return turn_ * rate_; }

private:
    void retune() noexcept {
        const double cycle = wholes_ > 0.0 ? wholes_ * perWhole_ : 1.0 / std::max(hz_, 1e-3);
        turn_ = 1.0 / (std::max(cycle, 1e-3) * rate_);
    }

    double rate_;
    double hz_ = 1.0;
    double wholes_ = 0.0;
    double perWhole_ = kNoTempo;
    double turn_ = 0.0;
    double phase_ = 0.0;
};

/// The sine of a place `at` in a turn, from -1 to 1, with the turn offset by
/// `shift` turns.
[[nodiscard]] inline float sineAt(double at, double shift = 0.0) noexcept {
    double p = at + shift;
    p -= std::floor(p);
    return static_cast<float>(std::sin(2.0 * std::numbers::pi * p));
}

/// A delay line read between its samples (a cubic through four, as the
/// delay's is). Its memory is made once, for the longest delay.
class Line {
public:
    Line() = default;

    /// Room for `frames` frames of delay.
    void size(std::size_t frames) {
        const std::size_t length = std::bit_ceil(frames + 8);
        memory_.assign(length, 0.0f);
        mask_ = length - 1;
        at_ = 0;
    }

    void clear() noexcept {
        std::ranges::fill(memory_, 0.0f);
        at_ = 0;
    }

    /// Writes the next sample.
    void write(float x) noexcept {
        at_ = (at_ + 1) & mask_;
        memory_[at_] = x;
    }

    /// The sample written `delay` frames (1 up to the size) before the
    /// newest.
    [[nodiscard]] float read(float delay) const noexcept {
        const auto whole = static_cast<std::size_t>(delay);
        const float t = delay - static_cast<float>(whole);
        const float u = 1.0f - t;
        const float pm1 = memory_[(at_ - whole - 2) & mask_];
        const float p0 = memory_[(at_ - whole - 1) & mask_];
        const float p1 = memory_[(at_ - whole) & mask_];
        const float p2 = memory_[(at_ - whole + 1) & mask_];
        return p0 + (0.5f * u *
                     (p1 - pm1 +
                      (u * ((2.0f * pm1) - (5.0f * p0) + (4.0f * p1) - p2 +
                            (u * ((3.0f * (p0 - p1)) + p2 - pm1))))));
    }

private:
    std::vector<float> memory_;
    std::size_t mask_ = 0;
    std::size_t at_ = 0;
};

/// A kind whose wave follows the tempo: what its chain hands it goes to the
/// wave.
class Swept : public EffectProcessor {
public:
    Swept(const core::Effect& effect, double sampleRate)
        : EffectProcessor(effect), rate_(sampleRate), lfo_(sampleRate) {}

    [[nodiscard]] bool followsTempo() const noexcept override { return true; }

    void tempo(double secondsPerWhole, bool snap) noexcept override {
        static_cast<void>(snap);
        lfo_.tempo(secondsPerWhole);
    }

protected:
    double rate_;
    Lfo lfo_;
};

} // namespace ghostnote::audio::detail
