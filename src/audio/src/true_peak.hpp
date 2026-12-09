// SPDX-License-Identifier: AGPL-3.0-or-later
// The true peak (ADR-0348): the peaks between the samples, as ITU-R BS.1770-4
// (Annex 2) finds them, four times oversampled, for the limiter that holds
// them under its ceiling and for the meter that reports them on export.
#pragma once

#include "lanes4.hpp"

#include <array>
#include <cstddef>

namespace ghostnote::audio::detail {

/// The taps of the interpolator, one row per sample from the newest back:
/// row d multiplies the sample d before the newest. Its four lanes give the
/// sample 6 before the newest itself, then the points a quarter, a half and
/// three quarters of the way to the next one: a sinc over six samples each
/// side, under a Kaiser window (beta 5), each phase summing to 1. Flat to
/// 0.05 dB up to 0.35 of the rate (16.8 kHz at 48 kHz), 0.6 dB at 0.4;
/// four points a sample under-read a sine by 0.17 dB at a quarter of the
/// rate, as BS.1770's own filter does.
alignas(16) inline constexpr std::array<std::array<float, 4>, 12> kTruePeakTaps{{
    {0.000000000e+00f, -2.271164680e-03f, -4.843869890e-03f, -4.879555212e-03f},
    {0.000000000e+00f, 8.885805853e-03f, 1.632948700e-02f, 1.471955527e-02f},
    {0.000000000e+00f, -2.293281364e-02f, -3.983627340e-02f, -3.430083194e-02f},
    {0.000000000e+00f, 5.004927847e-02f, 8.515046956e-02f, 7.240195669e-02f},
    {0.000000000e+00f, -1.060842763e-01f, -1.844453255e-01f, -1.634470955e-01f},
    {0.000000000e+00f, 2.900836869e-01f, 6.276455123e-01f, 8.977754542e-01f},
    {1.000000000e+00f, 8.977754542e-01f, 6.276455123e-01f, 2.900836869e-01f},
    {0.000000000e+00f, -1.634470955e-01f, -1.844453255e-01f, -1.060842763e-01f},
    {0.000000000e+00f, 7.240195669e-02f, 8.515046956e-02f, 5.004927847e-02f},
    {0.000000000e+00f, -3.430083194e-02f, -3.983627340e-02f, -2.293281364e-02f},
    {0.000000000e+00f, 1.471955527e-02f, 1.632948700e-02f, 8.885805853e-03f},
    {0.000000000e+00f, -4.879555212e-03f, -4.843869890e-03f, -2.271164680e-03f},
}};

/// The samples the interpolator reads, and how far behind the newest its
/// points are: between the samples kTruePeakFrames and kTruePeakFrames - 1
/// before it.
inline constexpr std::size_t kTruePeakSpan = kTruePeakTaps.size();
inline constexpr std::size_t kTruePeakFrames = 6;

/// One channel's last kTruePeakSpan samples, newest first, held twice over so
/// that they read in one run.
struct TruePeakHistory {
    std::array<float, 2 * kTruePeakSpan> samples{};
    std::size_t at = 0; // the newest

    /// Takes the next sample.
    void push(float x) noexcept {
        at = (at == 0 ? kTruePeakSpan : at) - 1;
        samples[at] = x;
        samples[at + kTruePeakSpan] = x;
    }

    /// The sample kTruePeakFrames before the newest and the three points
    /// after it, one a lane.
    [[nodiscard]] f4::F4 points() const noexcept {
        const float* x = samples.data() + at;
        f4::F4 sum = f4::load(kTruePeakTaps[0].data()) * f4::all(x[0]);
        for (std::size_t d = 1; d < kTruePeakSpan; ++d) {
            sum = sum + (f4::load(kTruePeakTaps[d].data()) * f4::all(x[d]));
        }
        return sum;
    }

    void clear() noexcept {
        samples.fill(0.0f);
        at = 0;
    }
};

} // namespace ghostnote::audio::detail
