// SPDX-License-Identifier: AGPL-3.0-or-later
// How a length of whole notes is written as note values: the one rule every
// writer, reader and editor of rhythm uses, so that a gap is spelled the same
// wherever it is filled.
#pragma once

#include <ghostnote/core/duration.hpp>
#include <ghostnote/core/fraction.hpp>

#include <optional>
#include <vector>

namespace ghostnote::core {

/// Decomposes an exact positive `length` in whole notes into valid written
/// `Duration`s (plain and dotted values up to Duration::kMaxDots dots, and
/// tuplets) whose lengths sum to `length`, largest first. Preserves `preferred`
/// when `preferred->length() == length` (including tuplets and dotted values);
/// returns empty when `length <= 0` or `length` cannot be written as valid
/// durations on the written grid.
[[nodiscard]] std::vector<Duration>
splitIntoDurations(const Fraction& length, std::optional<Duration> preferred = std::nullopt);

/// The same without tuplets: plain and dotted values only, largest first. What
/// a beat outside a tuplet is spelled with. Empty when `length <= 0` or it is
/// not a multiple of what the dots allow (off the 1/128 grid).
[[nodiscard]] std::vector<Duration> splitIntoPlainDurations(const Fraction& length);

} // namespace ghostnote::core
