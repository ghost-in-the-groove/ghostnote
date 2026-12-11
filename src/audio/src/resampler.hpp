// SPDX-License-Identifier: AGPL-3.0-or-later
// A windowed-sinc resampler of Ghostnote's own, for sounds read once and
// kept (a cabinet's impulse responses, ADR-0410 section 10): not for the
// audio thread.
#pragma once

#include <span>
#include <vector>

namespace ghostnote::audio::detail {

/// `in`, sampled at `fromRate`, sampled again at `toRate` (both positive):
/// round(size × toRate / fromRate) samples, the first at the same instant as
/// the first of `in`. Each is a sum of the samples around it weighted by a
/// sinc cut off at 0.94 of the lower of the two Nyquist frequencies and
/// shaped by a Kaiser window (beta 8.96) 48 zero crossings wide on each side:
/// flat to the ear below 0.85 of that frequency, and what lies at or above
/// it, which would fold back or image, held about 90 dB down. Equal rates
/// give `in` as it is. Allocates; runs in time proportional to the samples
/// out and to the ratio when going down.
[[nodiscard]] std::vector<float> resample(std::span<const float> in, double fromRate,
                                          double toRate);

} // namespace ghostnote::audio::detail
