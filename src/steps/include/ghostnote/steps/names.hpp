// SPDX-License-Identifier: AGPL-3.0-or-later
// The names ghostnote-cli takes where a word names something (an instrument
// preset, a tuning, a key), and the nearest of a list to a word that is none
// of them, for the failures that say what was allowed (ADR-0230).
#pragma once

#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ghostnote::steps {

/// The ids of the instrument presets, as `add-track` and `new --track` take
/// them ("electric-guitar").
[[nodiscard]] std::vector<std::string> instrumentPresetIds();

/// The names of the tuning presets, as `--tuning` and the `tuning` step take
/// them ("guitar", "drop-d").
[[nodiscard]] std::vector<std::string> tuningPresetIds();

/// Every key a key signature can have, as `key` reads and writes them: the
/// major keys from seven flats to seven sharps, then the minor keys.
[[nodiscard]] std::vector<std::string> keyNames();

/// The names of `names` nearest to `word`, at most `most` of them: first those
/// that hold the word or that it holds, then those a few letters away, the
/// nearer first. Empty when none is near.
[[nodiscard]] std::vector<std::string>
nearestNames(std::string_view word, std::span<const std::string_view> names, std::size_t most = 5);

/// The same for names held as strings.
[[nodiscard]] std::vector<std::string>
nearestNames(std::string_view word, std::span<const std::string> names, std::size_t most = 5);

} // namespace ghostnote::steps
