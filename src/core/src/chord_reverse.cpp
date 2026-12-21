// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/chord_reverse.hpp>
#include <ghostnote/core/midi.hpp>

#include <algorithm>
#include <cstddef>
#include <format>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ghostnote::core {

namespace {

bool anyExactCandidate(const ChordMomentIdentification& identification) noexcept {
    return std::ranges::any_of(identification.candidates, &IdentifiedChordCandidate::exact);
}

} // namespace

std::expected<ReverseChordSearchResult, std::string>
searchChordFromFretShape(const Tuning& tuning, std::span<const int> relativeFrets, int capo,
                         int maxPhysicalFret, SpellingPreference spelling,
                         const ChordIdentifyOptions& options) {
    const auto stringCount = static_cast<std::size_t>(tuning.stringCount());
    if (relativeFrets.size() != stringCount) {
        return std::unexpected(
            std::format("expected {} string entries, got {}", stringCount, relativeFrets.size()));
    }
    if (capo < 0 || capo > Tuning::kMaxFret) {
        return std::unexpected("capo out of neck range");
    }
    if (maxPhysicalFret < 0) {
        return std::unexpected("max physical fret must be non-negative");
    }
    const int effectiveMaxFret = std::min(maxPhysicalFret, Tuning::kMaxFret);

    ReverseChordSearchResult result;
    result.isKeyboard = false;
    result.capo = capo;
    result.strings.reserve(stringCount);

    std::vector<IdentifiedNote> soundingNotes;
    soundingNotes.reserve(stringCount);

    for (std::size_t i = 0; i < stringCount; ++i) {
        const int stringNumber = tuning.stringCount() - static_cast<int>(i);
        const int rel = relativeFrets[static_cast<std::size_t>(stringNumber - 1)];
        if (rel < 0) {
            result.strings.push_back(ShapeStringPitch{
                .string = stringNumber,
                .relativeFret = -1,
                .physicalFret = -1,
                .pitch = std::nullopt,
                .midi = std::nullopt,
            });
            continue;
        }
        const int physical = capo + rel;
        if (physical > effectiveMaxFret) {
            return std::unexpected(std::format("string {} physical fret {} exceeds maximum {}",
                                               stringNumber, physical, effectiveMaxFret));
        }
        int midi = 0;
        try {
            midi = tuning.midiAt(stringNumber, rel, capo);
        } catch (const std::out_of_range& err) {
            return std::unexpected(err.what());
        }
        const Pitch pitch = Pitch::fromMidi(midi, spelling);
        result.strings.push_back(ShapeStringPitch{
            .string = stringNumber,
            .relativeFret = rel,
            .physicalFret = physical,
            .pitch = pitch,
            .midi = midi,
        });
        soundingNotes.push_back(IdentifiedNote{
            .pitch = pitch,
            .midi = midi,
            .pitchClass = midi % kSemitonesPerOctave,
        });
    }

    result.shapeInput = formatFretShape(relativeFrets);
    if (soundingNotes.empty()) {
        result.silent = true;
        result.hasExactMatch = false;
        return result;
    }

    result.identification = identifyChordFromNotes(soundingNotes, options);
    result.hasExactMatch = anyExactCandidate(result.identification);
    return result;
}

std::expected<ReverseChordSearchResult, std::string>
searchChordFromFretShape(const Tuning& tuning, std::string_view shapeText, int capo,
                         int maxPhysicalFret, SpellingPreference spelling,
                         const ChordIdentifyOptions& options) {
    const auto parsed = parseCanonicalFretShape(shapeText, tuning.stringCount());
    if (!parsed) {
        return std::unexpected(parsed.error());
    }
    return searchChordFromFretShape(tuning, parsed->relativeFrets, capo, maxPhysicalFret, spelling,
                                    options);
}

ReverseChordSearchResult searchChordFromKeyboard(std::span<const Pitch> pitches,
                                                 const ChordIdentifyOptions& options) {
    ReverseChordSearchResult result;
    result.isKeyboard = true;
    result.keyboardPitches.assign(pitches.begin(), pitches.end());
    for (std::size_t i = 0; i < pitches.size(); ++i) {
        if (i > 0) {
            result.shapeInput.push_back(' ');
        }
        result.shapeInput += pitches[i].toString();
    }
    if (pitches.empty()) {
        result.silent = true;
        result.hasExactMatch = false;
        return result;
    }
    result.identification = identifyChordFromPitches(pitches, options);
    result.hasExactMatch = anyExactCandidate(result.identification);
    return result;
}

std::expected<ReverseChordSearchResult, std::string>
searchChordFromKeyboardMidi(std::span<const int> midiKeys, SpellingPreference spelling,
                            const ChordIdentifyOptions& options) {
    std::vector<Pitch> pitches;
    pitches.reserve(midiKeys.size());
    for (const int key : midiKeys) {
        if (!isMidi(key)) {
            return std::unexpected(std::format("MIDI key {} out of range (0..127)", key));
        }
        pitches.push_back(Pitch::fromMidi(key, spelling));
    }
    return searchChordFromKeyboard(pitches, options);
}

} // namespace ghostnote::core
