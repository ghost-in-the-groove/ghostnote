// SPDX-License-Identifier: AGPL-3.0-or-later
// Pitch-preserving recording time-stretcher and fine pitch shifter (Milestone 6, ADR-0382).
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>

namespace ghostnote::audio {

/// Supported parameter bounds for `RecordingStretcher` and `RecordingStretchDriver`.
inline constexpr double kMinStretchSampleRate = 1000.0;
inline constexpr double kMaxStretchSampleRate = 384000.0;
inline constexpr double kMinStretchSemitones = -12.0;
inline constexpr double kMaxStretchSemitones = 12.0;
inline constexpr double kMinStretchSpeedRatio = 0.125;
inline constexpr double kMaxStretchSpeedRatio = 4.0;
inline constexpr std::size_t kDefaultMaxStretchOutputFrames = 4096;
inline constexpr std::size_t kDefaultMaxStretchInputFrames = 16384;

/// Configuration applied on the control thread when creating or reconfiguring
/// a `RecordingStretcher`.
struct RecordingStretcherConfig {
    double sampleRate = 48000.0;
    std::uint16_t channels = 2;
    std::size_t maxOutputFrames = kDefaultMaxStretchOutputFrames;
    std::size_t maxInputFrames = kDefaultMaxStretchInputFrames;

    friend bool operator==(const RecordingStretcherConfig&,
                           const RecordingStretcherConfig&) = default;
};

/// Real-time-safe wrapper around Signalsmith Stretch for pitch-preserving
/// time-stretching and fine tuning transposition of external recordings.
///
/// Control thread: constructor, destructor, move operations, and configure().
/// Audio thread: process(), seek(), reset(), setSemitones(), and all query
/// methods are `noexcept` and perform zero heap allocations, locks, or I/O.
class RecordingStretcher {
public:
    using Config = RecordingStretcherConfig;

    explicit RecordingStretcher(Config config = {});
    ~RecordingStretcher();

    RecordingStretcher(const RecordingStretcher&) = delete;
    RecordingStretcher& operator=(const RecordingStretcher&) = delete;
    RecordingStretcher(RecordingStretcher&&) noexcept;
    RecordingStretcher& operator=(RecordingStretcher&&) noexcept;

    /// Control thread: reconfigures internal STFT and scratch buffers for a new
    /// sample rate, channel count, or maximum block capacity.
    void configure(Config config);

    /// Audio thread: clears internal STFT and phase-vocoder history in place
    /// without deallocating memory. Preserves the active semitone shift.
    void reset() noexcept;

    /// Audio thread: sets fine-tuning pitch transposition in semitones, clamped
    /// to [-12.0, 12.0]. Updates the underlying processor only when changed.
    void setSemitones(double semitones) noexcept;

    /// Audio thread: stretches `inputFrames` of planar audio from `inLeft`/
    /// `inRight` into `outputFrames` in `outLeft`/`outRight`. Counts are clamped
    /// to configured buffer limits and provided span lengths.
    void process(std::span<const float> inLeft, std::span<const float> inRight,
                 std::size_t inputFrames, std::span<float> outLeft, std::span<float> outRight,
                 std::size_t outputFrames) noexcept;

    /// Audio thread: primes STFT input history from `inLeft`/`inRight` after a
    /// seek without producing output samples (up to `seekHistoryFrames()`).
    void seek(std::span<const float> inLeft, std::span<const float> inRight,
              std::size_t inputFrames, double speedRatio) noexcept;

    [[nodiscard]] std::size_t inputLatencyFrames() const noexcept;
    [[nodiscard]] std::size_t outputLatencyFrames() const noexcept;
    [[nodiscard]] std::size_t seekHistoryFrames() const noexcept;
    [[nodiscard]] std::size_t maxInputFrames() const noexcept;
    [[nodiscard]] std::size_t maxOutputFrames() const noexcept;
    [[nodiscard]] std::size_t maxBlockFrames() const noexcept { return maxOutputFrames(); }
    [[nodiscard]] std::uint16_t channels() const noexcept;
    [[nodiscard]] double sampleRate() const noexcept;
    [[nodiscard]] double semitones() const noexcept;

    /// Approximate heap bytes held by preallocated STFT and scratch buffers.
    [[nodiscard]] std::size_t memoryBytes() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

/// Tracks fractional input frame phase across fixed-size audio callback blocks
/// so arbitrary speed ratios (`0.125` to `4.0`) advance without cumulative drift.
class RecordingStretchDriver {
public:
    /// Audio thread: advances fractional phase by `outputFrames * speedRatio`
    /// (clamped to [0.125, 4.0]) and returns integer input frames to consume for
    /// this block, capped at `maxInputFrames`.
    [[nodiscard]] std::size_t
    nextInputFrames(std::size_t outputFrames, double speedRatio,
                    std::size_t maxInputFrames = kDefaultMaxStretchInputFrames) noexcept;

    /// Audio thread: clears accumulated fractional phase (for reset or seek).
    void resetPhase() noexcept { phase_ = 0.0; }

    [[nodiscard]] double fractionalPhase() const noexcept { return phase_; }

private:
    double phase_ = 0.0;
};

} // namespace ghostnote::audio
