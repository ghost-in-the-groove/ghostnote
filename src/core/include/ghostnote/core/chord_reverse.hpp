// SPDX-License-Identifier: AGPL-3.0-or-later
// Reverse chord lookup from fretboard shapes and keyboard keys (Milestone 9E, CH-10).
#pragma once

#include <ghostnote/core/chord_identify.hpp>
#include <ghostnote/core/pitch.hpp>
#include <ghostnote/core/tuning.hpp>

#include <cstddef>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ghostnote::core {

/// One string's state and sounding pitch inside a fretboard shape search.
struct ShapeStringPitch {
    int string = 1;        // 1-based: 1 = highest tab line, N = lowest string
    int relativeFret = -1; // < 0 muted, 0 = open / at capo, > 0 = stopped above capo
    int physicalFret = -1; // < 0 muted, >= 0 = capo + relativeFret
    std::optional<Pitch> pitch;
    std::optional<int> midi;

    friend constexpr bool operator==(const ShapeStringPitch&,
                                     const ShapeStringPitch&) noexcept = default;
};

/// Parsed capo-relative frets from string N (lowest) to string 1 (highest).
struct ParsedFretShape {
    std::vector<int> relativeFrets;
    std::string canonical;

    friend bool operator==(const ParsedFretShape&, const ParsedFretShape&) = default;
};

/// Result of searching backwards from either a fretboard shape or keyboard keys.
struct ReverseChordSearchResult {
    bool isKeyboard = false;
    int capo = 0;
    std::string shapeInput;
    std::vector<ShapeStringPitch> strings;
    std::vector<Pitch> keyboardPitches;
    ChordMomentIdentification identification;
    bool silent = false;
    bool hasExactMatch = false;

    friend bool operator==(const ReverseChordSearchResult&,
                           const ReverseChordSearchResult&) = default;
};

/// Parses compact (`"x32010"`) or delimited (`"x-10-12-12-12-10"`, `"x 3 2 0 1 0"`)
/// capo-relative fret shapes ordered from lowest string N to highest string 1.
[[nodiscard]] std::expected<ParsedFretShape, std::string>
parseFretShape(std::string_view text, std::size_t expectedStrings);

/// Resolves sounding pitches and candidate chord names for `relativeFrets`
/// (ordered from lowest string N to highest string 1; values < 0 are muted).
[[nodiscard]] std::expected<ReverseChordSearchResult, std::string>
searchChordFromFretShape(const Tuning& tuning, std::span<const int> relativeFrets, int capo = 0,
                         int maxPhysicalFret = 24,
                         SpellingPreference spelling = SpellingPreference::Sharps,
                         const ChordIdentifyOptions& options = {});

/// Parses `shapeText` for `tuning.stringCount()` and searches candidate chord names.
[[nodiscard]] std::expected<ReverseChordSearchResult, std::string>
searchChordFromFretShape(const Tuning& tuning, std::string_view shapeText, int capo = 0,
                         int maxPhysicalFret = 24,
                         SpellingPreference spelling = SpellingPreference::Sharps,
                         const ChordIdentifyOptions& options = {});

/// Searches candidate chord names from explicitly chosen keyboard pitches.
[[nodiscard]] ReverseChordSearchResult
searchChordFromKeyboard(std::span<const Pitch> pitches, const ChordIdentifyOptions& options = {});

/// Converts MIDI keys `0..127` to spelled pitches and searches candidate chord names.
[[nodiscard]] std::expected<ReverseChordSearchResult, std::string>
searchChordFromKeyboardMidi(std::span<const int> midiKeys,
                            SpellingPreference spelling = SpellingPreference::Sharps,
                            const ChordIdentifyOptions& options = {});

} // namespace ghostnote::core
