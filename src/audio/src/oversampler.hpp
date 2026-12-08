// SPDX-License-Identifier: AGPL-3.0-or-later
// Oversampling by polyphase half-band filters made of allpasses (ADR-0344): a
// stage doubles the rate, stages in a row give 4x and 8x.
#pragma once

#include <algorithm>
#include <array>
#include <complex>
#include <cstddef>
#include <span>
#include <vector>

namespace ghostnote::audio::detail {

/// The coefficients of a half-band low-pass of `count` first-order allpasses
/// in two paths, `count` even (Valenzuela and Constantinides' elliptic design,
/// as Laurent de Soras's HIIR computes it): H(z) = (A0(z^2) + z^-1 A1(z^2)) / 2,
/// the coefficients of even places in A0, of odd places in A1, each allpass
/// (a + z^-2) / (1 + a z^-2). `transition` is half the transition band's width
/// over the filter's rate: it passes up to (0.25 - transition) times its rate
/// and stops from (0.25 + transition). Not real-time safe.
[[nodiscard]] std::vector<double> halfBandCoefficients(std::size_t count, double transition);

/// The response of the half-band low-pass of `coefficients` at `frequency`
/// cycles per sample of its rate.
[[nodiscard]] std::complex<double> halfBandResponse(std::span<const double> coefficients,
                                                    double frequency) noexcept;

/// The half-band low-pass's group delay at 0 Hz, in samples of its rate.
[[nodiscard]] double halfBandDelay(std::span<const double> coefficients) noexcept;

/// Four floats worked at once: a channel's two allpass paths, for the left
/// and the right channel.
struct alignas(16) Lanes {
    std::array<float, 4> v{};
};

/// Frames at 1, 2, 4 or 8 times a rate and back, stereo or mono, by stages of
/// polyphase half-band allpass filters, each in four SIMD lanes. The first
/// stage passes up to 20 kHz at 44.1 kHz and stops more than 100 dB from
/// 24.1 kHz on; the later ones are wider, the first having taken the band
/// above already.
///
/// Real-time safe once made: process() never allocates, locks or throws; it
/// runs in pieces on a grid of kPiece frames counted from reset(), flushing
/// its filters' states to zero below 1e-20 at each grid point, so that its
/// output does not depend on how the frames are split.
class Oversampler {
public:
    /// The frames between flushes, and the most process() raises at once.
    static constexpr std::size_t kPiece = 64;
    /// The highest factor.
    static constexpr std::size_t kMostFactor = 8;

    /// Up to `most` (1, 2, 4 or 8) times the rate of frames at `sampleRate`,
    /// starting at `factor` (up to `most`; 1 for none). Not real-time safe.
    Oversampler(double sampleRate, std::size_t factor, std::size_t most);

    /// The factor in use.
    [[nodiscard]] std::size_t factor() const noexcept { return std::size_t{1} << stages_; }

    /// Audio thread: uses `factor` (1, 2, 4 or 8, up to the most it was made
    /// for) from now on, from a reset state.
    void setFactor(std::size_t factor) noexcept;

    /// How late the frames come out at 0 Hz, in frames of the base rate: each
    /// stage's filter up and down.
    [[nodiscard]] double latency() const noexcept;

    /// The frames, of the base rate, its filters take to fall 100 dB once
    /// their input is silent.
    [[nodiscard]] double tail() const noexcept;

    /// Audio thread: forgets the frames before, as after silence.
    void reset() noexcept;

    /// Audio thread: raises `left` and `right` (empty for mono, of the same
    /// size otherwise) to factor() times their rate, a piece at a time; calls
    /// `atRate(left, right)` on each piece's raised frames (`right` empty for
    /// mono), which works them in place; and brings them back down into
    /// `left` and `right`.
    template <class AtRate>
    void process(std::span<float> left, std::span<float> right, AtRate&& atRate) noexcept {
        const bool stereo = !right.empty();
        std::size_t done = 0;
        while (done < left.size()) {
            const std::size_t n = std::min(left.size() - done, kPiece - phase_);
            const std::span<float> l = left.subspan(done, n);
            const std::span<float> r = stereo ? right.subspan(done, n) : right;
            const std::size_t high = n << stages_;
            if (stages_ == 0) {
                atRate(l, r);
            } else {
                up(l, r);
                atRate(top(0).first(high), stereo ? top(1).first(high) : std::span<float>());
                down(l, r);
            }
            done += n;
            phase_ += n;
            if (phase_ == kPiece) {
                phase_ = 0;
                flush();
            }
        }
    }

private:
    static constexpr std::size_t kMostPairs = 5; // the first stage's ten coefficients

    // One stage's filters' memory in one direction: for each pair of
    // allpasses (one of each path), the input and output before, in lanes.
    struct Memory {
        std::array<Lanes, kMostPairs> in{};
        std::array<Lanes, kMostPairs> out{};
    };
    struct Stage {
        std::array<Lanes, kMostPairs> coefficients{}; // a(2p) a(2p+1) a(2p) a(2p+1)
        std::size_t pairs = 0;
        double delay = 0.0;   // its filter's at 0 Hz, in samples of its rate
        double slowest = 0.0; // its largest coefficient: its slowest pole
        Memory up{};
        Memory down{};
    };

    // Channel `channel` (0 left, 1 right) of the buffer stage `s` raises into.
    [[nodiscard]] std::span<float> buffer(std::size_t s, std::size_t channel) noexcept;
    // Channel `channel` of the frames at the top rate.
    [[nodiscard]] std::span<float> top(std::size_t channel) noexcept {
        return buffer(stages_ - 1, channel);
    }
    // `left` and `right` up through each stage in use.
    void up(std::span<const float> left, std::span<const float> right) noexcept;
    // The frames at the top rate down through each stage into `left` and
    // `right`.
    void down(std::span<float> left, std::span<float> right) noexcept;
    void flush() noexcept;

    std::vector<Stage> made_; // the stages for the most factor
    std::size_t stages_ = 0;  // those in use
    std::size_t phase_ = 0;   // frames since the last grid point
    // Two buffers a channel, the stages raising from one into the other.
    std::vector<float> high_;
    std::size_t stride_ = 0; // floats in one channel of one buffer
};

} // namespace ghostnote::audio::detail
