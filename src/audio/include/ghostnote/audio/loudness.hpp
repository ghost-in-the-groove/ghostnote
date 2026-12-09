// SPDX-License-Identifier: AGPL-3.0-or-later
// Loudness as ITU-R BS.1770-4 measures it, integrated as EBU R 128 gates it
// (ADR-0252), and the true peak it defines (ADR-0348): what an export reports
// and is normalised to besides its peak.
#pragma once

#include <array>
#include <cstddef>
#include <span>
#include <vector>

namespace ghostnote::audio {

/// Measures the loudness of stereo audio fed to it block by block, in LUFS:
/// K-weighted, in blocks of 400 ms every 100 ms. Integrated, those below
/// -70 LUFS left out and then those 10 LU below the loudness of the rest;
/// momentary and short-term, over the last 400 ms and 3 s, as the meters
/// show them (EBU Tech 3341, ADR-0386). It holds one number for every
/// 100 ms (80 KB for an hour), not the audio.
class LoudnessMeter {
public:
    explicit LoudnessMeter(double sampleRate);

    /// Adds interleaved stereo samples, any number of frames at a time.
    void add(std::span<const float> interleaved) noexcept;

    /// The integrated loudness of everything added, in LUFS; -inf when no
    /// block is loud enough to count (silence, or under 400 ms).
    [[nodiscard]] double integrated() const;

    /// The loudness of the last 400 ms added, as far as its 100 ms steps are
    /// whole; -inf before the first 400 ms or for silence.
    [[nodiscard]] double momentary() const noexcept;

    /// The loudness of the last 3 s added, as far as its 100 ms steps are
    /// whole; -inf before the first 3 s or for silence.
    [[nodiscard]] double shortTerm() const noexcept;

    /// The 100 ms steps measured so far.
    [[nodiscard]] std::size_t steps() const noexcept { return steps_.size(); }

private:
    // The loudness of the last `count` steps, or -inf when fewer were made.
    [[nodiscard]] double lastSteps(std::size_t count) const noexcept;

    struct Biquad {
        double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;
        double z1 = 0.0, z2 = 0.0;
        double process(double x) noexcept {
            const double y = (b0 * x) + z1;
            z1 = (b1 * x) - (a1 * y) + z2;
            z2 = (b2 * x) - (a2 * y);
            return y;
        }
    };
    struct Channel {
        Biquad shelf;    // the head's effect: +4 dB above about 1.5 kHz
        Biquad highPass; // the RLB curve: little below 100 Hz
    };

    Channel left_{};
    Channel right_{};
    std::size_t stepFrames_; // 100 ms
    std::size_t framesInStep_ = 0;
    double stepEnergy_ = 0.0;     // the K-weighted squares of the step so far
    std::vector<double> steps_{}; // each 100 ms step's energy, both channels
};

/// Measures the true peak of stereo audio fed to it block by block, as
/// ITU-R BS.1770-4 (Annex 2) defines it: the largest magnitude of the samples
/// and of the points four times oversampling puts between them (the
/// limiter's interpolator, ADR-0348). A number, not the audio.
class TruePeakMeter {
public:
    /// Adds interleaved stereo samples, any number of frames at a time.
    void add(std::span<const float> interleaved) noexcept;

    /// The true peak of everything added, as a factor of full scale (1 is
    /// 0 dBTP); 0 for silence.
    [[nodiscard]] float peak() const noexcept;

    /// The true peak of what was added since the last call, as far as the
    /// points between samples were reached (all but those of the last few
    /// frames, which the next call counts), and starts again from silence:
    /// what a meter shows while the audio goes on (ADR-0386).
    [[nodiscard]] float takePeak() noexcept {
        const float peak = peak_;
        peak_ = 0.0f;
        return peak;
    }

private:
    static constexpr std::size_t kSpan = 12; // the samples each point reads
    static constexpr std::size_t kHeld = kSpan - 1 + 3;
    // Each channel's samples not yet the newest of a point's (at most three:
    // points are worked out four frames at a time) after the kSpan - 1
    // before them, oldest first.
    std::array<float, kHeld> left_{};
    std::array<float, kHeld> right_{};
    std::size_t waiting_ = 0;
    float peak_ = 0.0f;
};

/// The gain, as a factor, that brings audio of `peak` (largest magnitude) to
/// `targetDbfs`; 1 for silence.
[[nodiscard]] double peakGain(float peak, double targetDbfs) noexcept;

/// The gain that brings audio of `loudness` LUFS to `targetLufs`, but no
/// further than keeps its `peak` (its true peak on export, ADR-0348) at
/// `ceilingDbfs`; 1 for silence.
[[nodiscard]] double loudnessGain(double loudness, float peak, double targetLufs,
                                  double ceilingDbfs) noexcept;

} // namespace ghostnote::audio
