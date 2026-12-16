// SPDX-License-Identifier: AGPL-3.0-or-later
// Checked chord writing as sounding notes (plus optional symbol/diagram) with
// optional strum/arpeggio performance rendering, collision detection,
// target revalidation, and one-step undo (Milestone 9E, CH-12 & CH-13).
#pragma once

#include <ghostnote/core/chord_description.hpp>
#include <ghostnote/core/chord_fingering.hpp>
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/duration.hpp>
#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/entry.hpp>
#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/measure.hpp>
#include <ghostnote/core/names.hpp>
#include <ghostnote/core/pitch.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tuning.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ghostnote::core {

/// Output mode controlling whether written notes also carry a symbol or diagram.
enum class ChordWriteOutputMode : std::uint8_t {
    NotesOnly,
    NotesWithSymbol,
    NotesWithDiagram,
};
template <>
struct EnumNames<ChordWriteOutputMode> {
    static constexpr auto kNames =
        std::to_array<std::string_view>({"notes", "notes-with-symbol", "notes-with-diagram"});
};
static_assert(namesEnd(ChordWriteOutputMode::NotesWithDiagram));

/// Whether to replace the target beat or insert a new beat before `caret.beat`.
enum class ChordWritePlacement : std::uint8_t {
    Replace,
    Insert,
};
template <>
struct EnumNames<ChordWritePlacement> {
    static constexpr auto kNames = std::to_array<std::string_view>({"replace", "insert"});
};
static_assert(namesEnd(ChordWritePlacement::Insert));

/// How written chord notes are articulated or broken across time (CH-13).
enum class ChordPerformanceMode : std::uint8_t {
    Block,
    StrumDown,
    StrumUp,
    ArpeggioUp,
    ArpeggioDown,
};
template <>
struct EnumNames<ChordPerformanceMode> {
    static constexpr auto kNames = std::to_array<std::string_view>(
        {"block", "strum-down", "strum-up", "arpeggio-up", "arpeggio-down"});
};
static_assert(namesEnd(ChordPerformanceMode::ArpeggioDown));

/// Optional performance styling applied when writing a chord (CH-13).
struct ChordPerformanceOptions {
    static constexpr double kStrumStepSeconds = 0.01; // matches audio::Sequence ADR-0025

    ChordPerformanceMode mode = ChordPerformanceMode::Block;
    /// Written duration of each note when `mode` is ArpeggioUp or ArpeggioDown
    /// (defaults to an eighth note when omitted).
    std::optional<Duration> arpeggioStepDuration{};
    /// Marks written arpeggio notes with `letRing` so earlier notes sustain.
    bool holdArpeggioNotes = false;

    friend constexpr bool operator==(const ChordPerformanceOptions&,
                                     const ChordPerformanceOptions&) noexcept = default;
};

/// Request to write a chord as sounding notes onto a fretted or pitched staff.
struct ChordWriteRequest {
    ChordWriteOutputMode outputMode = ChordWriteOutputMode::NotesOnly;
    ChordWritePlacement placement = ChordWritePlacement::Replace;
    Duration duration{};
    std::string chordSymbol{};
    std::optional<std::vector<int>> relativeFrets{}; // 1-based string 1 first (-1 = muted)
    std::optional<int> baseFret{}; // explicit diagram grid start for NotesWithDiagram
    std::vector<Pitch> pitches{};  // explicit pitches for non-fretted staves
    int defaultOctave = 4;         // octave for symbol-derived pitched notes
    HandLimits handLimits{};
    SpellingPreference spelling = SpellingPreference::Sharps;
    bool allowMeasureOverflow = false;
    ChordPerformanceOptions performance{};

    friend bool operator==(const ChordWriteRequest&, const ChordWriteRequest&) = default;
};

/// Explains one blocking collision (other voice, held/tied string, or time).
struct ChordWriteCollision {
    std::string code{};
    std::string message{};
    std::optional<int> string{};
    std::optional<std::size_t> voice{};

    friend bool operator==(const ChordWriteCollision&, const ChordWriteCollision&) = default;
};

/// Preview of one note's direction order, offset and duration under a performance mode.
struct ChordPerformanceEventPreview {
    Note note{};
    std::size_t orderIndex = 0;
    Fraction writtenOffset{};
    Duration writtenDuration{};
    double strumOffsetSeconds = 0.0;

    friend bool operator==(const ChordPerformanceEventPreview&,
                           const ChordPerformanceEventPreview&) = default;
};

/// Non-mutating validation, resolved notes/symbol, and collision/performance report for a write.
struct ChordWritePreview {
    bool valid = false;
    std::string code{};
    std::string message{};
    Caret target{};
    Fraction targetOffset{};
    Fraction remainingCapacity{};
    std::vector<Note> notes{};
    std::optional<ChordSymbol> symbol{};
    std::vector<ChordWriteCollision> collisions{};
    ChordPerformanceMode performanceMode = ChordPerformanceMode::Block;
    Strum beatStrum = Strum::None;
    std::size_t writtenBeatCount = 0;
    Duration arpeggioStepDuration{};
    Fraction totalWrittenSpan{};
    std::vector<ChordPerformanceEventPreview> performanceEvents{};

    friend bool operator==(const ChordWritePreview&, const ChordWritePreview&) = default;
};

/// Result of creating an undoable chord-note write command.
struct ChordWriteResult {
    ChordWritePreview preview{};
    Entry entry{};
};

/// Revalidates `caret`, target tuning, hand limits, time capacity, performance
/// duration/span, and voice/tie collisions without mutating `song`.
[[nodiscard]] ChordWritePreview previewChordNoteWrite(const Song& song, const Caret& caret,
                                                      const ChordWriteRequest& request);

/// Builds a single undo step (`ReplaceMeasure`) writing sounding chord notes
/// (or a strummed chord / multi-note arpeggio pattern plus optional
/// symbol/diagram) while preserving unrelated lyrics, text, effects, and
/// existing symbols in `NotesOnly` replace mode. Writes nothing when invalid
/// or colliding.
[[nodiscard]] ChordWriteResult writeChordNotes(const Song& song, const Caret& caret,
                                               const ChordWriteRequest& request);

} // namespace ghostnote::core
