// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <ghostnote/core/chord_name.hpp>
#include <ghostnote/core/pitch.hpp>

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ghostnote::core {

/// Core triad or suspension quality of a chord symbol.
enum class ChordQuality : std::uint8_t {
    Major,
    Minor,
    Diminished,
    Augmented,
    Suspended2,
    Suspended4,
    Power,
};

/// Quality of the seventh in a chord symbol.
enum class ChordSeventh : std::uint8_t {
    None,
    Minor7,
    Major7,
    Diminished7,
};

/// A diatonic interval relative to the chord root, with semitone alteration.
struct ChordInterval {
    int degree = 1; // diatonic degree: 1, 2, 3, 4, 5, 6, 7, 9, 11, 13
    int alter = 0;  // semitone alteration relative to major/perfect interval (-2..+2)

    /// Formatted interval label, e.g. "1", "b3", "3", "5", "#5", "b7", "7", "9", "#11", "b13".
    [[nodiscard]] std::string toString() const;

    /// Exact semitone distance from the root, clamped to 0..23.
    [[nodiscard]] int semitones() const noexcept;

    friend constexpr bool operator==(const ChordInterval&, const ChordInterval&) noexcept = default;
};

/// A resolved chord tone with spelling, interval role, and voicing flags.
struct ChordTone {
    ChordPitch pitch{};
    ChordInterval interval{};
    int pitchClass = 0; // 0..11
    bool required = true;
    bool doubled = false;
    bool isBass = false;
    bool outsideChord = false;

    friend constexpr bool operator==(const ChordTone&, const ChordTone&) noexcept = default;
};

/// Fingering-independent structural description of a chord symbol.
struct ChordDescription {
    ChordPitch root{};
    ChordQuality quality = ChordQuality::Major;
    ChordSeventh seventh = ChordSeventh::None;
    bool hasSixth = false;
    std::vector<int> extensions;             // ascending: 9, 11, 13
    std::vector<ChordInterval> addedTones;   // e.g. add2, add4, add6, add9, add11, add13
    std::vector<ChordInterval> alterations;  // e.g. b5, #5, b9, #9, #11, b13
    std::vector<int> omissions;              // omitted degrees, e.g. 3, 5
    std::vector<ChordInterval> doubledTones; // explicitly doubled intervals
    std::optional<ChordPitch> bass;          // optional slash bass
    std::string writtenName;                 // original verbatim name when parsed

    /// Clean canonical chord symbol reconstructed from the structured fields.
    [[nodiscard]] std::string canonicalName() const;

    friend bool operator==(const ChordDescription&, const ChordDescription&) = default;
};

/// Full harmonic analysis of a chord description, including spelled tones and inversion.
struct ChordAnalysis {
    ChordDescription description{};
    std::vector<ChordTone> tones;
    ChordPitch bassPitch{};
    std::optional<int>
        inversion; // 0=root, 1=1st, 2=2nd, 3=3rd; nullopt if bass outside chord or upper extension
    bool bassOutsideChord = false;
    std::string canonicalName;
};

/// Entry in the supported chord vocabulary table.
struct ChordVocabularyEntry {
    std::string_view family;
    std::string_view label;
    std::string_view suffix;
    std::string_view aliases;
    std::string_view example;
};

/// Stable lowercase name for a chord quality.
[[nodiscard]] std::string_view chordQualityName(ChordQuality quality) noexcept;

/// Stable lowercase name for a chord seventh.
[[nodiscard]] std::string_view chordSeventhName(ChordSeventh seventh) noexcept;

/// Parses a chord symbol into a structured ChordDescription, or std::nullopt if unrecognized.
[[nodiscard]] std::optional<ChordDescription> parseChordDescription(std::string_view name);

/// Resolves tones, diatonic spellings, required/optional roles, and inversion for a description.
[[nodiscard]] ChordAnalysis describeChord(const ChordDescription& description);

/// Convenience wrapper combining parseChordDescription() and describeChord().
[[nodiscard]] std::optional<ChordAnalysis> describeChordName(std::string_view name);

/// The inversion a chord is in with the tone of `degree` (1 to 7) in the bass:
/// 0 with its root, 1 with its third or what stands for it, 2 with its fifth
/// and 3 with its sixth or seventh. None for any other degree.
[[nodiscard]] std::optional<int> inversionForDegree(int degree) noexcept;

/// `midi` as `chord` writes it: a note of one of its tones takes that tone's
/// letter and accidentals (Cm's third is Eb, the third of E is G#), any other
/// note is spelled as `fallback` says. Throws std::invalid_argument outside
/// 0..127.
[[nodiscard]] Pitch spellInChord(int midi, const ChordAnalysis& chord, SpellingPreference fallback);

/// Built-in chord vocabulary entries covering triads through altered dominants and slash chords.
[[nodiscard]] std::span<const ChordVocabularyEntry> chordVocabulary() noexcept;

} // namespace ghostnote::core
