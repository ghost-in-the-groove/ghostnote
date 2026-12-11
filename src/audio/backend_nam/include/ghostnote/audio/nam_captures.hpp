// SPDX-License-Identifier: AGPL-3.0-or-later
// Captures of real amps and pedals played by NeuralAmpModelerCore, resampled
// around by r8brain-free-src for a song at another rate (ADR-0212, ADR-0410
// section 9). Neither library appears here.
#pragma once

#include <ghostnote/audio/capture.hpp>

#include <memory>

namespace ghostnote::audio {

/// The rate a capture runs at, whatever the song's (ADR-0212).
inline constexpr double kCaptureRate = 48000.0;

/// The source of captures that plays `.nam` files (NeuralAmpModelerCore's),
/// read from the bytes a rig carries. One for the whole program; any thread.
[[nodiscard]] std::shared_ptr<const CaptureSource> namCaptures();

} // namespace ghostnote::audio
