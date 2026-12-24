// SPDX-License-Identifier: AGPL-3.0-or-later
// Chord names (ADR-0080): the pitches a chord symbol's name spells, so that
// writers can name them and transposition can move them. This is the one place
// that reads a name's symbols and its root; parseChordDescription() reads the
// suffix on top of it (chord_description.hpp).
#pragma once

#include <ghostnote/core/pitch.hpp>

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

namespace ghostnote::core {

/// A pitch of a chord name, without an octave: a step and its sharps (+) or
/// flats (-).
struct ChordPitch {
    Step step = Step::C;
    int alter = 0;

    /// The step's letter and its accidentals: "Bb", "F#".
    [[nodiscard]] std::string toString() const;

    friend constexpr bool operator==(const ChordPitch&, const ChordPitch&) noexcept = default;
};

/// A chord pitch read from the start of a text, and the bytes it takes.
struct ChordPitchRead {
    ChordPitch pitch{};
    std::size_t length = 0;
};

/// The pitch `text` starts with: a letter A to G and up to two sharps or two
/// flats, never both ("#", "b", or the symbols U+266F and U+266D); std::nullopt
/// for a text that starts otherwise or whose accidentals are mixed or more than
/// two ("C#b", "C###").
[[nodiscard]] std::optional<ChordPitchRead> readChordPitch(std::string_view text) noexcept;

/// `text` with the other spellings of a chord written in the usual ASCII: sharp
/// and flat signs as "#" and "b", the degree sign as "dim", the slashed o as
/// "m7b5", the delta as "maj7" ("maj" before a number), and before a number
/// "ma" or "Ma" as "maj" and "mi" as "m".
[[nodiscard]] std::string normalizeChordSymbols(std::string_view text);

/// A chord name split into its parts: "Bb7/F" is the root B flat, the suffix
/// "7" and the bass F. The suffix is a view into the name.
struct ChordNameParts {
    ChordPitch root{};
    std::string_view suffix{};
    std::optional<ChordPitch> bass{};
};

/// The parts of `name`, which starts with a pitch (readChordPitch()); std::nullopt
/// for a name that starts otherwise ("N.C.") or whose root is refused ("C#b7").
/// A slash names a bass only when a pitch follows it to the end: "C6/9" has the
/// suffix "6/9".
[[nodiscard]] std::optional<ChordNameParts> splitChordName(std::string_view name);

} // namespace ghostnote::core
