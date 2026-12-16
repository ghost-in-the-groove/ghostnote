// SPDX-License-Identifier: AGPL-3.0-or-later
// What a `.nam` file says of itself, read without making its network
// (ADR-0447), and the checks of a file from anywhere that come before
// NeuralAmpModelerCore reads it.
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace ghostnote::audio::detail {

/// The longest version a file may state ("0.7.0"): the library matches it
/// with a regular expression that recurses for each character.
inline constexpr std::size_t kMaxVersionText = 32;

/// Why a file is not played, as what follows its name in a sentence: one whose
/// network slims itself while it plays (ADR-0212), one nested past
/// kMaxCaptureDepth, and one whose version is longer than kMaxVersionText.
inline constexpr std::string_view kSlimmableRefusal =
    "is a slimmable WaveNet, which is not played yet";
inline constexpr std::string_view kDeepRefusal = "nests too deep to be a capture";
inline constexpr std::string_view kVersionRefusal = "has a version that is not one";

/// Whether the JSON in `bytes` nests its arrays and objects more than `most`
/// deep. One pass over the bytes, so that what walks the parsed file by
/// recursion has a bound.
[[nodiscard]] bool nestsDeeperThan(std::span<const std::uint8_t> bytes, int most) noexcept;

} // namespace ghostnote::audio::detail
