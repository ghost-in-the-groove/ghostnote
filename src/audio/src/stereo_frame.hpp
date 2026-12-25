// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <cstddef>
#include <span>

namespace ghostnote::audio::detail {

/// A frame of a recording of any number of channels as two sides: one goes to
/// both, and those after the second half to each, all brought down to fit.
inline void stereoFrame(std::span<const float> frame, float& left, float& right) noexcept {
    const std::size_t channels = frame.size();
    if (channels <= 2) {
        left = channels == 0 ? 0.0f : frame.front();
        right = channels == 0 ? 0.0f : frame.back();
        return;
    }
    double leftSum = static_cast<double>(frame[0]);
    double rightSum = static_cast<double>(frame[1]);
    for (const float sample : frame.subspan(2)) {
        const double extra = 0.5 * static_cast<double>(sample);
        leftSum += extra;
        rightSum += extra;
    }
    const double norm = 1.0 + (0.5 * static_cast<double>(channels - 2));
    left = static_cast<float>(leftSum / norm);
    right = static_cast<float>(rightSum / norm);
}

} // namespace ghostnote::audio::detail
