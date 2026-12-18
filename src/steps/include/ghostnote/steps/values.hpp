// SPDX-License-Identifier: AGPL-3.0-or-later
// The values ghostnote-cli reads from words, the same for an option of a
// command and a word of an edit step: a time signature, a tuning, a key, a
// duration, and the measures `--measures` names. Each gives the value, or a
// Failure that says what was given and how such a value is written (ADR-0230).
#pragma once

#include <ghostnote/core/duration.hpp>
#include <ghostnote/core/signature.hpp>
#include <ghostnote/core/tuning.hpp>

#include <cstddef>
#include <expected>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ghostnote::steps {

/// What a command that failed says, so that the call can be put right
/// (ADR-0230): what went wrong, how the call is written ("--tuning takes a
/// preset or open strings..."), and the names allowed where it gave another
/// (or, where they are many, the nearest of them).
struct Failure {
    std::string message;
    std::string hint{};
    std::vector<std::string> valid{};
};

/// Beats and their note value: "4/4", "6/8".
[[nodiscard]] std::expected<core::TimeSignature, Failure> readTimeSignature(std::string_view text);

/// A tuning preset ("guitar", "drop-d") or open strings from the lowest
/// ("D2 A2 D3 G3 B3 E4"); a failure lists the presets.
[[nodiscard]] std::expected<core::Tuning, Failure> readTuning(std::string_view text);

/// A tonic and major or minor: "D major", "Bb minor"; a failure lists them all.
[[nodiscard]] std::expected<core::KeySignature, Failure> readKey(std::string_view text);

/// A note value, a dot after for dotted, *3:2 after for a triplet: "4", "8.",
/// "16*3:2".
[[nodiscard]] std::expected<core::Duration, Failure> readDuration(std::string_view text);

/// Measures from FIRST to LAST, both counted from 0.
struct MeasureRange {
    std::size_t first = 0;
    std::size_t last = 0;
};

/// The measures `--measures FIRST LAST` names in a song of `count` measures:
/// every one when `given` is empty (none for an empty song).
[[nodiscard]] std::expected<MeasureRange, Failure> readMeasures(std::span<const std::size_t> given,
                                                                std::size_t count);

} // namespace ghostnote::steps
