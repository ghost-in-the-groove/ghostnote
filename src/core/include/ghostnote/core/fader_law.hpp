// SPDX-License-Identifier: AGPL-3.0-or-later
// The fader law (ADR-0020), said once for playback and for the window: a fader
// at `position` is a gain of (position / unity)^2, `unity` being where it
// neither raises nor lowers.
#pragma once

#include <ghostnote/core/song.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

namespace ghostnote::core {

/// Where the master fader neither raises nor lowers; a track's is
/// TrackMix::kDefaultVolume.
inline constexpr double kMasterUnity = 1.0;

/// The level a typed value is taken for silence at and below, in dB.
inline constexpr double kFaderSilenceDb = -96.0;

[[nodiscard]] constexpr double faderGain(double position,
                                         double unity = TrackMix::kDefaultVolume) noexcept {
    const double along = position / unity;
    return along * along;
}

/// The gain at `position` in dB; minus infinity for silence.
[[nodiscard]] inline double faderDecibels(double position,
                                          double unity = TrackMix::kDefaultVolume) noexcept {
    return position > 0.0 ? 20.0 * std::log10(faderGain(position, unity))
                          : -std::numeric_limits<double>::infinity();
}

/// Where the fader stands for `decibels`, from 0 to 1.
[[nodiscard]] inline double faderPosition(double decibels,
                                          double unity = TrackMix::kDefaultVolume) noexcept {
    return decibels <= kFaderSilenceDb
               ? 0.0
               : std::clamp(unity * std::pow(10.0, decibels / 40.0), 0.0, 1.0);
}

} // namespace ghostnote::core
