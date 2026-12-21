// SPDX-License-Identifier: AGPL-3.0-or-later
// Playable chord fingering validation, barre/finger assignment, hand limits,
// and reserved-string detection (Milestone 9E, CH-05).
#pragma once

#include <ghostnote/core/chord_description.hpp>
#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/pitch.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tuning.hpp>

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ghostnote::core {

/// Assumed hand capabilities used to judge whether a chord fingering is playable.
struct HandLimits {
    int maxFingers = 4;
    int maxSpan = 4;
    int maxFret = 24;
    bool allowBarres = true;
    int maxBarreSpan = 4;

    friend constexpr bool operator==(const HandLimits&, const HandLimits&) noexcept = default;
};

/// One assigned barre across contiguous strings `[highString, lowString]` at `fret`.
struct BarreSpan {
    int finger = 1;
    int fret = 0;
    int highString = 1; // smaller 1-based string index (higher pitch side)
    int lowString = 1;  // larger 1-based string index (lower pitch side)

    friend constexpr bool operator==(const BarreSpan&, const BarreSpan&) noexcept = default;
};

/// Resolved fret, finger assignment, and sounding pitch for one string.
struct StringFingering {
    int string = 1;
    int fret = -1;  // -1 = muted, 0 = open/capo, >0 = stopped relative fret
    int finger = 0; // 0 = muted or open, 1..4 = fretting finger
    std::optional<int> midi;
    std::optional<Pitch> pitch;

    friend constexpr bool operator==(const StringFingering&,
                                     const StringFingering&) noexcept = default;
};

/// Machine-readable code and message explaining why a shape was rejected.
struct FingeringRejection {
    std::string code;
    std::string message;

    friend bool operator==(const FingeringRejection&, const FingeringRejection&) = default;
};

/// Complete fingering validation result including assumed limits, finger/barre
/// assignments, recomputed sounding pitches, and any rejection reasons.
struct FingeringValidation {
    bool playable = false;
    HandLimits assumedLimits{};
    std::vector<StringFingering> strings;
    std::vector<BarreSpan> barres;
    int fingersUsed = 0;
    int stoppedSpan = 0;
    std::vector<FingeringRejection> rejections;

    friend bool operator==(const FingeringValidation&, const FingeringValidation&) = default;
};

/// Parses a standard low-to-high chord fret notation (`"x32010"`, `"133211"`,
/// or delimited `"10-12-12-11-10-10"`, `"x 3 2 0 1 0"`, `"x/3/2/0/1/0"`) into
/// a string-1-first vector of length `stringCount` (`-1` for muted `x`/`X`).
/// Thin wrapper around `parseCanonicalFretShape()`.
[[nodiscard]] std::optional<std::vector<int>> parseFretShape(std::string_view text,
                                                             int stringCount);

/// Sorted unique 1-based strings reserved at `offset` in `measure` of
/// `(track, staff)` by other voices (`v != activeVoice`) or by ties continuing
/// into the beat in `activeVoice`. Throws `std::out_of_range` if out of bounds.
[[nodiscard]] std::vector<int> reservedStringsAt(const Song& song, std::size_t track,
                                                 std::size_t staff, std::size_t measure,
                                                 Fraction offset, std::size_t activeVoice);

/// Validates `relativeFrets` (1-based string 1 first) against `tuning`, `capo`,
/// `limits`, `reservedStrings`, and optional `chord` harmony requirements,
/// recomputing all sounding pitches and proving a consistent finger/barre assignment.
[[nodiscard]] FingeringValidation
validateChordFingering(const Tuning& tuning, std::span<const int> relativeFrets, int capo = 0,
                       const HandLimits& limits = {}, std::span<const int> reservedStrings = {},
                       const ChordAnalysis* chord = nullptr,
                       SpellingPreference spelling = SpellingPreference::Sharps);

} // namespace ghostnote::core
