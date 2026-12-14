// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <ghostnote/core/chord_description.hpp>
#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/pitch.hpp>
#include <ghostnote/core/song.hpp>

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace ghostnote::core {

/// A single sounding pitch contributing to chord identification, preserving its written spelling
/// and score provenance.
struct IdentifiedNote {
    Pitch pitch{};
    int midi = 0;
    int pitchClass = 0;
    std::size_t voice = 0;
    std::size_t measure = 0;
    std::size_t beat = 0;
    bool tied = false;

    friend bool operator==(const IdentifiedNote&, const IdentifiedNote&) = default;
};

/// Options controlling harmonic identification at a beat or across a passage.
struct ChordIdentifyOptions {
    bool combineVoices = false;
    std::size_t voice = 0;
    bool allowIncomplete = true;
    bool allowExtraTones = true;
    std::size_t maxCandidates = 6;

    friend bool operator==(const ChordIdentifyOptions&, const ChordIdentifyOptions&) = default;
};

/// A ranked candidate chord name explaining a set of sounding pitches.
struct IdentifiedChordCandidate {
    ChordDescription description{};
    std::string name;
    ChordPitch bass{};
    std::optional<int> inversion;
    bool bassOutsideChord = false;
    bool exact = false;
    std::vector<ChordInterval> missingTones;
    std::vector<ChordPitch> extraTones;
    std::vector<ChordPitch> doubledTones;
    int score = 0;

    friend bool operator==(const IdentifiedChordCandidate&,
                           const IdentifiedChordCandidate&) = default;
};

/// Ranked chord identification for one sounding instant (or coalesced tied sustain) in a score.
struct ChordMomentIdentification {
    std::size_t measure = 0;
    Fraction offset{};
    Fraction duration{};
    std::vector<IdentifiedNote> notes;
    std::optional<IdentifiedNote> bassNote;
    std::vector<IdentifiedChordCandidate> candidates;
    bool ambiguous = false;

    friend bool operator==(const ChordMomentIdentification&,
                           const ChordMomentIdentification&) = default;
};

/// Identifies candidate chords from explicitly supplied sounding notes, preserving bass and
/// accidental spellings.
[[nodiscard]] ChordMomentIdentification
identifyChordFromNotes(std::span<const IdentifiedNote> notes,
                       const ChordIdentifyOptions& options = {});

/// Convenience overload identifying candidate chords from raw pitches.
[[nodiscard]] ChordMomentIdentification
identifyChordFromPitches(std::span<const Pitch> pitches, const ChordIdentifyOptions& options = {});

/// Identifies candidate chords sounding at `(track, staff, measure, beat)`, including tied notes
/// sustained into that beat and optionally combining voices.
[[nodiscard]] ChordMomentIdentification
identifyChordAtBeat(const Song& song, std::size_t track, std::size_t staff, std::size_t measure,
                    std::size_t beat, const ChordIdentifyOptions& options = {});

/// Identifies chords at every distinct harmonic moment in `[firstMeasure, lastMeasure]`,
/// separating moments where the note set changes instead of merging successive melody notes.
[[nodiscard]] std::vector<ChordMomentIdentification>
identifyChordsInPassage(const Song& song, std::size_t track, std::size_t staff,
                        std::size_t firstMeasure, std::size_t lastMeasure,
                        const ChordIdentifyOptions& options = {});

} // namespace ghostnote::core
