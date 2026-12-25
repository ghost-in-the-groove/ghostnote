// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/ascii.hpp>
#include <ghostnote/core/chord_insert.hpp>
#include <ghostnote/core/edit_names.hpp>
#include <ghostnote/core/fret_shape.hpp>
#include <ghostnote/core/tuning.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ghostnote::core {

namespace {

bool isDrumStaffAt(const Staff& staff, std::size_t measure) {
    return staff.clefAt(measure) == Clef::Percussion;
}

std::optional<ChordDiagram> deriveDiagramFromBeat(const Staff& staff, std::size_t measure,
                                                  const Beat& beat) {
    const Tuning* tuning = staff.tuningAt(measure);
    if (tuning == nullptr || isDrumStaffAt(staff, measure)) {
        return std::nullopt;
    }
    const int stringCount = tuning->stringCount();
    std::vector<std::int8_t> frets(static_cast<std::size_t>(stringCount), ChordDiagram::kMuted);
    int frettedNotes = 0;
    for (const Note& note : beat.notes) {
        if (!note.position || note.position->string < 1 || note.position->string > stringCount) {
            continue;
        }
        frets[static_cast<std::size_t>(note.position->string - 1)] = note.position->fret;
        ++frettedNotes;
    }
    if (frettedNotes < 2) {
        return std::nullopt;
    }
    return ChordDiagram::ofFrets(std::move(frets));
}

} // namespace

ChordSymbolInsertPreview previewChordSymbolInsert(const Song& song, const Caret& caret,
                                                  const ChordSymbolInsertRequest& request) {
    ChordSymbolInsertPreview preview;
    preview.target = caret;

    if (caret.track >= song.trackCount()) {
        preview.code = "no-target-beat";
        preview.message = "Target track is out of range.";
        return preview;
    }
    const Track& track = song.track(caret.track);
    if (caret.staff >= track.staffCount()) {
        preview.code = "no-target-beat";
        preview.message = "Target staff is out of range.";
        return preview;
    }
    const Staff& staff = track.staff(caret.staff);
    if (caret.measure >= staff.measureCount() || caret.voice >= Measure::kMaxVoices) {
        preview.code = "no-target-beat";
        preview.message = "Target measure or voice is out of range.";
        return preview;
    }

    const Measure& measure = staff.measure(caret.measure);
    const Voice& voice = measure.voices[caret.voice];
    const Beat* beatPtr = nullptr;
    if (voice.beats.empty()) {
        if (caret.beat != 0) {
            preview.code = "no-target-beat";
            preview.message = "Target beat does not exist in empty voice.";
            return preview;
        }
        // A rest to hold the symbol would silence the music the sign repeats (ADR-0102).
        if (measure.repeat != MeasureRepeat::None && measure.isEmpty()) {
            preview.code = "measure-repeat";
            preview.message =
                "This measure repeats the music before it. Write out the repeat to add a symbol.";
            return preview;
        }
        preview.targetExists = true;
        preview.isEmptyBeat = true;
        preview.createsRestBeat = true;
    } else if (caret.beat < voice.beats.size()) {
        beatPtr = &voice.beats[caret.beat];
        preview.targetExists = true;
        preview.isEmptyBeat = beatPtr->notes.empty();
    } else {
        preview.code = "no-target-beat";
        preview.message = "Target beat is past the end of the voice.";
        return preview;
    }

    if (beatPtr != nullptr && beatPtr->chord.hasValue()) {
        preview.hasExistingSymbol = true;
        preview.existingLabel = beatPtr->chord->name;
        preview.hasExistingDiagram = beatPtr->chord->diagram.has_value();
    }

    // Preserve user/imported spelling after outer whitespace trim.
    const std::string trimmedName{trimAscii(request.name)};
    if (trimmedName.empty()) {
        preview.code = "empty-symbol";
        preview.message = "Chord symbol name cannot be empty.";
        return preview;
    }

    std::optional<ChordDiagram> diagram;
    if (request.mode == ChordSymbolInsertMode::SymbolWithDiagram) {
        if (isDrumStaffAt(staff, caret.measure)) {
            preview.code = "drum-staff-no-diagram";
            preview.message = "Percussion staves support chord symbol names only (ADR-0080).";
            return preview;
        }

        if (request.relativeFrets) {
            const Tuning* tuning = staff.tuningAt(caret.measure);
            const std::optional<int> expectedStrings =
                tuning != nullptr ? std::optional<int>(tuning->stringCount()) : std::nullopt;
            const auto built =
                buildChordDiagram(*request.relativeFrets, expectedStrings, request.baseFret);
            if (!built) {
                const ChordDiagramError& err = built.error();
                switch (err.issue) {
                case ChordDiagramIssue::EmptyOrTooManyStrings:
                    preview.code = "shape-string-mismatch";
                    preview.message = "Chord diagram must have 1 to 12 strings.";
                    break;
                case ChordDiagramIssue::StringCountMismatch:
                    preview.code = "shape-string-mismatch";
                    preview.message = std::format(
                        "Chord diagram has {} strings, expected {} for the target staff.",
                        err.value, err.expected);
                    break;
                case ChordDiagramIssue::FretOutOfRange:
                    preview.code = "invalid-fret";
                    preview.message = "Diagram frets must lie in -1..30.";
                    break;
                case ChordDiagramIssue::AllMuted:
                    preview.code = "invalid-fret";
                    preview.message = "Chord diagram must include at least one non-muted string.";
                    break;
                case ChordDiagramIssue::BaseFretOutOfRange:
                    preview.code = "invalid-base-fret";
                    preview.message = "Diagram base fret must lie in 1..30.";
                    break;
                case ChordDiagramIssue::StoppedFretBelowBaseFret:
                    preview.code = "invalid-base-fret";
                    preview.message =
                        std::format("Stopped fret {} sits below requested base fret {}.", err.value,
                                    err.expected);
                    break;
                }
                return preview;
            }
            diagram = *built;
        } else {
            if (beatPtr == nullptr) {
                preview.code = "missing-shape";
                preview.message = "No fretted shape provided for symbol with diagram.";
                return preview;
            }
            diagram = deriveDiagramFromBeat(staff, caret.measure, *beatPtr);
            if (!diagram) {
                preview.code = "missing-shape";
                preview.message =
                    "Provide a fret shape to attach a diagram to an empty or unfretted beat.";
                return preview;
            }
            if (request.baseFret) {
                if (const auto err = validateDiagramBaseFret(diagram->frets, *request.baseFret)) {
                    preview.code = "invalid-base-fret";
                    preview.message =
                        err->issue == ChordDiagramIssue::BaseFretOutOfRange
                            ? "Diagram base fret must lie in 1..30."
                            : std::format("Stopped fret {} sits below requested base fret {}.",
                                          err->value, err->expected);
                    return preview;
                }
                diagram->firstFret = static_cast<std::uint8_t>(*request.baseFret);
            }
        }
    }

    preview.resultingSymbol = ChordSymbol{.name = trimmedName, .diagram = std::move(diagram)};

    if (preview.hasExistingSymbol && !request.allowReplaceExisting) {
        preview.valid = false;
        preview.requiresReplaceConfirmation = true;
        preview.code = "existing-symbol-requires-confirmation";
        preview.message =
            std::format("Target beat already has chord symbol '{}'; confirm replacement.",
                        preview.existingLabel);
        return preview;
    }

    if (beatPtr != nullptr && beatPtr->chord.hasValue() &&
        *beatPtr->chord == *preview.resultingSymbol) {
        preview.valid = true;
        preview.code = "unchanged";
        preview.message = "Target beat already holds the requested chord symbol and diagram.";
        return preview;
    }

    preview.valid = true;
    preview.code = "ok";
    preview.message = preview.resultingSymbol->diagram
                          ? std::format("Insert '{}' with diagram at base fret {}.", trimmedName,
                                        preview.resultingSymbol->diagram->firstFret)
                          : std::format("Insert '{}' symbol.", trimmedName);
    return preview;
}

ChordSymbolInsertResult insertChordSymbol(const Song& song, const Caret& caret,
                                          const ChordSymbolInsertRequest& request) {
    ChordSymbolInsertResult result;
    result.preview = previewChordSymbolInsert(song, caret, request);
    result.entry.caret = result.preview.target;
    if (!result.preview.valid || !result.preview.resultingSymbol ||
        result.preview.code == "unchanged") {
        return result;
    }

    Measure content = song.track(caret.track).staff(caret.staff).measure(caret.measure);
    Voice& voice = content.voices[caret.voice];
    if (result.preview.createsRestBeat) {
        Beat restBeat;
        restBeat.chord = SharedOptional<ChordSymbol>(*result.preview.resultingSymbol);
        voice.beats.push_back(std::move(restBeat));
    } else {
        voice.beats[caret.beat].chord =
            SharedOptional<ChordSymbol>(*result.preview.resultingSymbol);
    }

    result.entry.command = std::make_unique<ReplaceMeasure>(
        caret.track, caret.staff, caret.measure, std::move(content),
        std::string(edit_names::kSetChordSymbol));
    return result;
}

} // namespace ghostnote::core
