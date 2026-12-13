// SPDX-License-Identifier: AGPL-3.0-or-later
// Resolve the instrument, tuning, capo, and playable pitch positions at a
// target measure for chord exploration (Milestone 9E, CH-03).
#pragma once

#include <ghostnote/core/chord_description.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/pitch.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tuning.hpp>

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace ghostnote::core {

/// One valid fretted position on a string, with both capo-relative and
/// physical fret numbers and its sounding pitch.
struct StringPosition {
    int string = 1;       // 1-based, string 1 at the top of tablature
    int relativeFret = 0; // fret relative to the capo (0 = open / at capo)
    int physicalFret = 0; // fret on the neck (capo + relativeFret)
    int midi = 0;
    Pitch pitch{};
    int pitchClass = 0; // 0..11

    friend constexpr bool operator==(const StringPosition&,
                                     const StringPosition&) noexcept = default;
};

/// One resolved string at the target measure, including its open pitch,
/// capo-shifted sounding open pitch, and bounded playable positions.
struct ResolvedString {
    int string = 1;
    Pitch openPitch{};         // written open string before capo
    Pitch soundingOpenPitch{}; // sounding pitch at relative fret 0 (with capo)
    int openMidi = 0;          // tuning.midiAt(string, 0, capo)
    std::vector<StringPosition> positions;

    friend constexpr bool operator==(const ResolvedString&,
                                     const ResolvedString&) noexcept = default;
};

/// One key on a standard 88-key keyboard (A0..C8, MIDI 21..108).
struct KeyboardPosition {
    int midi = 0;
    Pitch pitch{};
    int pitchClass = 0;
    bool blackKey = false;

    friend constexpr bool operator==(const KeyboardPosition&,
                                     const KeyboardPosition&) noexcept = default;
};

/// Instrument capabilities and playable positions resolved at a single
/// `(track, staff, measure)` in a `Song`.
struct ResolvedInstrument {
    std::size_t track = 0;
    std::size_t staff = 0;
    std::size_t measure = 0;
    std::string trackName;
    InstrumentKind kind = InstrumentKind::Pitched;
    bool showFrettingControls = false;
    bool supportsHarmony = true;
    std::string limitation;
    int capo = 0;
    int maxPhysicalFret = 24;
    int availableFrets = 0;
    bool reentrant = false;
    std::optional<Tuning> tuning;
    std::vector<ResolvedString> strings;
    std::vector<KeyboardPosition> keyboardPositions;
    std::optional<int> lowestSoundingMidi;
    std::optional<Pitch> lowestSoundingPitch;

    /// Valid fretted positions on this instrument matching the pitch classes of `chord`.
    [[nodiscard]] std::vector<StringPosition> positionsForChord(const ChordAnalysis& chord) const;

    /// Valid keyboard keys in `[minMidi, maxMidi]` matching the pitch classes of `chord`.
    [[nodiscard]] std::vector<KeyboardPosition>
    keyboardPositionsForChord(const ChordAnalysis& chord, int minMidi = 48, int maxMidi = 72) const;

    friend bool operator==(const ResolvedInstrument&, const ResolvedInstrument&) = default;
};

/// Resolves the instrument at `(track, staff, measure)` in `song`, taking the
/// effective tuning in force at `measure` (`Staff::tuningAt`), `capo`, and
/// bounded fret range up to `min(maxPhysicalFret, Tuning::kMaxFret)`.
/// Throws `std::out_of_range` if `track`, `staff`, or `measure` is out of range
/// or `maxPhysicalFret < 0`.
[[nodiscard]] ResolvedInstrument
resolveChordInstrument(const Song& song, std::size_t track, std::size_t measure,
                       std::size_t staff = 0, int maxPhysicalFret = 24,
                       SpellingPreference spelling = SpellingPreference::Sharps);

/// Lowest MIDI pitch sounded by `relativeFrets` (1-based string `i` uses
/// `relativeFrets[i - 1]`; values `< 0` are muted/unplayed), or `std::nullopt`
/// when no string sounds. Accounts for re-entrant tunings by comparing actual
/// sounding MIDI pitches rather than assuming the last string is lowest.
/// Throws `std::out_of_range` if `relativeFrets.size() > tuning.stringCount()`
/// or a sounding fret falls outside the neck / MIDI range.
[[nodiscard]] std::optional<int> lowestSoundingMidi(const Tuning& tuning, int capo,
                                                    std::span<const int> relativeFrets);

} // namespace ghostnote::core
