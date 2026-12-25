// SPDX-License-Identifier: AGPL-3.0-or-later
// A colour from the saturation's core inside another effect (ADR-0412): the
// core in one of the saturation's styles, off until asked, crossing between
// the core and the frames as they came when it turns on or off.
#pragma once

#include <ghostnote/core/mix_effects.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>

namespace ghostnote::audio::detail {

class SaturationCore;

/// The saturation's core (ADR-0344) as a character of another effect, at 2x
/// in playback and export alike. Made on the control thread; everything else
/// runs on the audio thread and never allocates, locks or throws. Its tail
/// and latency follow the values it was given, never its state, so that a
/// render sounds as playback does (ADR-0342).
class Colour {
public:
    /// Frames over which it crosses between the core and the frames as they
    /// came, the core being a few frames late; and, turned on, over which the
    /// core hears the frames before the crossing, so that its filters have
    /// settled on them.
    static constexpr std::size_t kFade = 64;

    /// How loud it leaves the sound.
    enum class Level : std::uint8_t {
        /// As the saturation's level match leaves a sine at -12 dBFS
        /// (ADR-0344): quieter sounds come out a little louder.
        Matched,
        /// Never louder: no gain where its curve is steepest, so quiet sounds
        /// pass at their level and loud ones are held down, and no head
        /// bump. For a feedback loop, whose repeats must never grow (the
        /// delay's, ADR-0412, section 7).
        Unity,
    };

    /// At `sampleRate`. Not real-time safe.
    explicit Colour(double sampleRate, Level level = Level::Matched);
    ~Colour();
    Colour(const Colour&) = delete;
    Colour& operator=(const Colour&) = delete;
    Colour(Colour&&) = delete;
    Colour& operator=(Colour&&) = delete;

    /// Audio thread, where its effect takes its values: bends the sound in
    /// `colour` (none: not at all) driven by `driveDb`, its level matched
    /// (ADR-0344), `mix` of it (0 to 1) blended with the sound as it came;
    /// the mix glides, and the sound as it was bent crosses into the sound as
    /// it is to be, over kGlideFrames frames, at once with `snap`.
    /// Turning on, the core hears kFade frames first, then crosses in over
    /// kFade; turning off crosses out over kFade, from the next process().
    void set(core::EffectColour colour, double driveDb, bool snap, double mix = 1.0) noexcept;

    /// Whether process() may change the frames: on at this set() or the one
    /// before (a crossing out lasts until the next), or crossing.
    [[nodiscard]] bool sounds() const noexcept {
        return active_ || fade_ > 0 || warm_ > 0 || direct_ != wantDirect_;
    }

    /// The frames it may still sound for once its input is silent, as its
    /// values stand.
    [[nodiscard]] std::int64_t tailFrames() const noexcept { return tail_; }

    /// The frames by which it delays the sound while on: the core's latency
    /// to the nearest frame.
    [[nodiscard]] std::int64_t latencyFrames() const noexcept { return latency_; }

    /// Audio thread: runs `left` and `right` (empty for mono) in place.
    void process(std::span<float> left, std::span<float> right) noexcept;

    /// Audio thread: forgets the sound before, and stands where it is to be.
    void reset() noexcept;

    /// Audio thread, after reset(): the sound came through as it is up to
    /// here (EffectProcessor::enter()), so that one turned on crosses in.
    void enter() noexcept { direct_ = true; }

private:
    // The frames through the core or as they came, or crossing between.
    void cross(std::span<float> left, std::span<float> right) noexcept;

    std::unique_ptr<SaturationCore> core_;
    Level level_;
    bool wantDirect_ = true; // off, as last set
    bool direct_ = true;     // the frames left as they came
    bool active_ = false;    // on at the last set() or the one before
    std::size_t fade_ = 0;   // frames of a crossing still to come
    std::size_t warm_ = 0;   // frames the core hears before crossing in
    std::int64_t tail_ = 0;
    std::int64_t latency_ = 0;
    std::array<float, kFade> dryLeft_{};
    std::array<float, kFade> dryRight_{};
};

} // namespace ghostnote::audio::detail
