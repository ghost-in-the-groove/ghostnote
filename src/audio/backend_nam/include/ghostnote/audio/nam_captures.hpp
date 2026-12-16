// SPDX-License-Identifier: AGPL-3.0-or-later
// Captures of real amps and pedals played by NeuralAmpModelerCore, resampled
// around by r8brain-free-src for a song at another rate (ADR-0212, ADR-0410
// section 9). Neither library appears here.
#pragma once

#include <ghostnote/audio/capture.hpp>

#include <cstdint>
#include <expected>
#include <memory>
#include <span>
#include <string>

namespace ghostnote::audio {

/// The rate a capture runs at, whatever the song's (ADR-0212).
inline constexpr double kCaptureRate = 48000.0;

/// The source of captures that plays `.nam` files (NeuralAmpModelerCore's),
/// read from the bytes a rig carries. One for the whole program; any thread.
[[nodiscard]] std::shared_ptr<const CaptureSource> namCaptures();

/// The deepest a capture's JSON may nest; a trainer's files stay under 12.
inline constexpr int kMaxCaptureDepth = 64;

/// What a `.nam` file's `bytes` say of the capture, read without preparing it
/// to play (ADR-0447): the same as Capture::about() of the capture prepared.
/// Or why they are not a capture Ghostnote plays, as far as that shows
/// without preparing it, as what follows the file's name in a sentence
/// ("holds no network"). Any thread; for bytes from anywhere: the file is
/// read once, nothing of its weights is kept, what nests deeper than
/// kMaxCaptureDepth is refused, and each text is cut to core::kMaxAssetText.
[[nodiscard]] std::expected<CaptureAbout, std::string>
describeCapture(std::span<const std::uint8_t> bytes);

} // namespace ghostnote::audio
