// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/chord_write.hpp>
#include <ghostnote/core/edit_names.hpp>
#include <ghostnote/core/fret_shape.hpp>
#include <ghostnote/core/midi.hpp>

#include "lost_ties.hpp"

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <format>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ghostnote::core {

namespace {

std::string trimOuterAscii(std::string_view text) {
    std::size_t begin = 0;
    while (begin < text.size() && std::isspace(static_cast<unsigned char>(text[begin])) != 0) {
        ++begin;
    }
    std::size_t end = text.size();
    while (end > begin && std::isspace(static_cast<unsigned char>(text[end - 1])) != 0) {
        --end;
    }
    return std::string(text.substr(begin, end - begin));
}

bool hasCollision(const std::vector<ChordWriteCollision>& collisions, std::string_view code,
                  std::optional<int> string, std::optional<std::size_t> voice) {
    return std::ranges::any_of(collisions, [&](const ChordWriteCollision& c) {
        return c.code == code && c.string == string && c.voice == voice;
    });
}

bool rangesOverlap(const Fraction& aStart, const Fraction& aEnd, const Fraction& bStart,
                   const Fraction& bEnd) noexcept {
    return aStart < bEnd && bStart < aEnd;
}

bool isSupportedWrittenDuration(const Duration& duration) noexcept {
    if (duration.dots() < 0 || duration.dots() > 2) {
        return false;
    }
    if (duration.value() < NoteValue::Whole || duration.value() > NoteValue::SixtyFourth) {
        return false;
    }
    return duration.length() > Fraction{};
}

constexpr bool isArpeggioMode(ChordPerformanceMode mode) noexcept {
    return mode == ChordPerformanceMode::ArpeggioUp || mode == ChordPerformanceMode::ArpeggioDown;
}

Strum beatStrumForMode(ChordPerformanceMode mode) noexcept {
    switch (mode) {
    case ChordPerformanceMode::StrumDown:
        return Strum::Down;
    case ChordPerformanceMode::StrumUp:
        return Strum::Up;
    case ChordPerformanceMode::Block:
    case ChordPerformanceMode::ArpeggioUp:
    case ChordPerformanceMode::ArpeggioDown:
        return Strum::None;
    }
    return Strum::None;
}

void sortNotesForPerformance(std::vector<Note>& notes, ChordPerformanceMode mode, bool fretted) {
    const bool ascending = mode == ChordPerformanceMode::Block ||
                           mode == ChordPerformanceMode::StrumDown ||
                           mode == ChordPerformanceMode::ArpeggioUp;
    if (fretted) {
        std::ranges::sort(notes, [ascending](const Note& a, const Note& b) {
            const int sa = a.position ? a.position->string : 0;
            const int sb = b.position ? b.position->string : 0;
            if (sa != sb) {
                return ascending ? (sa > sb) : (sa < sb);
            }
            const int ma = a.pitch.midiNumber();
            const int mb = b.pitch.midiNumber();
            return ascending ? (ma < mb) : (ma > mb);
        });
        return;
    }
    std::ranges::sort(notes, [ascending](const Note& a, const Note& b) {
        const int ma = a.pitch.midiNumber();
        const int mb = b.pitch.midiNumber();
        return ascending ? (ma < mb) : (ma > mb);
    });
}

void populatePerformancePreview(ChordWritePreview& preview, const ChordWriteRequest& request,
                                const Duration& stepDuration, bool fretted) {
    const ChordPerformanceMode mode = request.performance.mode;
    const bool arpeggio = isArpeggioMode(mode);
    const bool strummed =
        mode == ChordPerformanceMode::StrumDown || mode == ChordPerformanceMode::StrumUp;

    sortNotesForPerformance(preview.notes, mode, fretted);
    if (arpeggio && request.performance.holdArpeggioNotes) {
        for (Note& note : preview.notes) {
            note.effects.letRing = true;
        }
    }

    preview.performanceMode = mode;
    preview.beatStrum = beatStrumForMode(mode);
    preview.arpeggioStepDuration = arpeggio ? stepDuration : request.duration;
    preview.writtenBeatCount = arpeggio ? preview.notes.size() : 1;
    preview.totalWrittenSpan =
        arpeggio ? Fraction(static_cast<std::int64_t>(preview.notes.size())) * stepDuration.length()
                 : request.duration.length();

    preview.performanceEvents.clear();
    preview.performanceEvents.reserve(preview.notes.size());
    const Duration evDuration = arpeggio ? stepDuration : request.duration;
    for (std::size_t i = 0; i < preview.notes.size(); ++i) {
        const Fraction offset =
            arpeggio ? Fraction(static_cast<std::int64_t>(i)) * stepDuration.length() : Fraction{};
        const double strumSeconds =
            strummed ? static_cast<double>(i) * ChordPerformanceOptions::kStrumStepSeconds : 0.0;
        preview.performanceEvents.push_back(ChordPerformanceEventPreview{
            .note = preview.notes[i],
            .orderIndex = i,
            .writtenOffset = offset,
            .writtenDuration = evDuration,
            .strumOffsetSeconds = strumSeconds,
        });
    }
}

std::vector<Pitch> derivePitchesFromChord(const ChordAnalysis& analysis, int defaultOctave) {
    const int baseOctave = std::clamp(defaultOctave, 1, 7);
    const int bassRefMidi =
        Pitch(analysis.bassPitch.step, analysis.bassPitch.alter, baseOctave).midiNumber();

    std::vector<Pitch> result;
    result.reserve(analysis.tones.size());
    for (const ChordTone& tone : analysis.tones) {
        int candidateOctave = baseOctave;
        while (Pitch(tone.pitch.step, tone.pitch.alter, candidateOctave).midiNumber() <
                   bassRefMidi &&
               candidateOctave < 9) {
            ++candidateOctave;
        }
        Pitch pitched(tone.pitch.step, tone.pitch.alter, candidateOctave);
        while (pitched.midiNumber() > kMidiMax && candidateOctave > -1) {
            --candidateOctave;
            pitched = Pitch(tone.pitch.step, tone.pitch.alter, candidateOctave);
        }
        if (isMidi(pitched.midiNumber())) {
            result.push_back(pitched);
        }
    }
    return result;
}

} // namespace

ChordWritePreview previewChordNoteWrite(const Song& song, const Caret& caret,
                                        const ChordWriteRequest& request) {
    ChordWritePreview preview;
    preview.target = caret;
    preview.performanceMode = request.performance.mode;
    preview.beatStrum = beatStrumForMode(request.performance.mode);

    if (caret.track >= song.trackCount()) {
        preview.code = "invalid-target";
        preview.message = "Target track is out of range.";
        return preview;
    }
    const Track& track = song.track(caret.track);
    if (caret.staff >= track.staffCount()) {
        preview.code = "invalid-target";
        preview.message = "Target staff is out of range.";
        return preview;
    }
    const Staff& staff = track.staff(caret.staff);
    if (caret.measure >= staff.measureCount() || caret.voice >= Measure::kMaxVoices) {
        preview.code = "invalid-target";
        preview.message = "Target measure or voice is out of range.";
        return preview;
    }
    if (staff.clefAt(caret.measure) == Clef::Percussion) {
        preview.code = "unsupported-instrument";
        preview.message = "Percussion staves do not accept pitched chord note entry.";
        return preview;
    }

    const bool arpeggio = isArpeggioMode(request.performance.mode);
    const Duration stepDuration =
        request.performance.arpeggioStepDuration.value_or(Duration(NoteValue::Eighth));
    if (!isSupportedWrittenDuration(request.duration) ||
        (arpeggio && !isSupportedWrittenDuration(stepDuration))) {
        preview.code = "unsupported-duration";
        preview.message = "Requested chord or arpeggio duration is not supported.";
        return preview;
    }
    preview.arpeggioStepDuration = arpeggio ? stepDuration : request.duration;

    const Measure& measure = staff.measure(caret.measure);
    const Voice& voice = measure.voices[caret.voice];
    const bool replaceAppendEmpty =
        request.placement == ChordWritePlacement::Replace && voice.beats.empty() && caret.beat == 0;
    const bool replaceExisting =
        request.placement == ChordWritePlacement::Replace && caret.beat < voice.beats.size();
    const bool insertValid =
        request.placement == ChordWritePlacement::Insert && caret.beat <= voice.beats.size();

    if (!replaceAppendEmpty && !replaceExisting && !insertValid) {
        preview.code = "invalid-target";
        preview.message = "Target beat is out of range for the requested placement.";
        return preview;
    }

    preview.targetOffset =
        caret.beat < voice.beats.size() ? voice.startOf(caret.beat) : voice.length();

    const Fraction measureCapacity =
        song.measureHeader(caret.measure).timeSignature.measureLength();
    const Fraction currentVoiceLen = voice.length();
    if (request.placement == ChordWritePlacement::Insert) {
        preview.remainingCapacity = measureCapacity - currentVoiceLen;
    } else if (replaceExisting) {
        preview.remainingCapacity =
            measureCapacity - currentVoiceLen + voice.beats[caret.beat].duration.length();
    } else {
        preview.remainingCapacity = measureCapacity;
    }

    const Fraction minRequiredSpan = arpeggio ? stepDuration.length() : request.duration.length();
    if (!request.allowMeasureOverflow && minRequiredSpan > preview.remainingCapacity) {
        const std::string msg =
            "Requested chord duration exceeds the remaining time in the measure.";
        preview.collisions.push_back(
            ChordWriteCollision{.code = "insufficient-time", .message = msg});
        preview.code = "insufficient-time";
        preview.message = msg;
        return preview;
    }

    const std::string trimmedSymbol = trimOuterAscii(request.chordSymbol);
    if (request.outputMode != ChordWriteOutputMode::NotesOnly) {
        if (trimmedSymbol.empty()) {
            preview.code = "empty-symbol";
            preview.message = "Chord symbol name cannot be empty for symbol or diagram output.";
            return preview;
        }
        std::optional<ChordDiagram> diagram;
        if (request.outputMode == ChordWriteOutputMode::NotesWithDiagram) {
            if (!request.relativeFrets || request.relativeFrets->empty()) {
                preview.code = "missing-shape";
                preview.message = "NotesWithDiagram requires a fret shape.";
                return preview;
            }
            const auto built =
                buildChordDiagram(*request.relativeFrets, std::nullopt, request.baseFret);
            if (!built) {
                switch (built.error().issue) {
                case ChordDiagramIssue::EmptyOrTooManyStrings:
                case ChordDiagramIssue::StringCountMismatch:
                    preview.code = "shape-string-mismatch";
                    preview.message = "Chord diagram must have 1 to 12 strings.";
                    break;
                case ChordDiagramIssue::FretOutOfRange:
                    preview.code = "invalid-fingering";
                    preview.message = "Diagram fret lies outside -1..30.";
                    break;
                case ChordDiagramIssue::AllMuted:
                    preview.code = "invalid-fingering";
                    preview.message = "Diagram must contain at least one sounding string.";
                    break;
                case ChordDiagramIssue::BaseFretOutOfRange:
                    preview.code = "invalid-base-fret";
                    preview.message = "Base fret must lie in 1..30.";
                    break;
                case ChordDiagramIssue::StoppedFretBelowBaseFret:
                    preview.code = "invalid-base-fret";
                    preview.message = "Stopped fret lies below the requested base fret.";
                    break;
                }
                return preview;
            }
            diagram = *built;
        }
        preview.symbol = ChordSymbol{.name = trimmedSymbol, .diagram = std::move(diagram)};
    }

    const Tuning* tuning = staff.tuningAt(caret.measure);
    if (tuning != nullptr) {
        if (!request.relativeFrets) {
            preview.code = "missing-shape";
            preview.message =
                "A fretboard shape is required when writing notes on a fretted staff.";
            return preview;
        }
        if (request.relativeFrets->size() != static_cast<std::size_t>(tuning->stringCount())) {
            preview.code = "shape-string-mismatch";
            preview.message = std::format("Expected {}-string shape for tuning {}, got {}.",
                                          tuning->stringCount(), tuning->toString(),
                                          request.relativeFrets->size());
            return preview;
        }

        const std::vector<int> initialReserved = reservedStringsAt(
            song, caret.track, caret.staff, caret.measure, preview.targetOffset, caret.voice);
        // The chord named, when it is one, spells the notes it holds.
        const std::optional<ChordAnalysis> named = describeChordName(trimmedSymbol);
        const FingeringValidation fingering = validateChordFingering(
            *tuning, *request.relativeFrets, staff.capo(), request.handLimits, {},
            named ? &*named : nullptr, request.spelling);

        for (const StringFingering& sf : fingering.strings) {
            if (sf.fret >= 0 && sf.pitch) {
                preview.notes.push_back(Note{
                    .pitch = *sf.pitch,
                    .position = FretPosition{.string = static_cast<std::int8_t>(sf.string),
                                             .fret = static_cast<std::int8_t>(sf.fret)},
                });
            }
        }
        populatePerformancePreview(preview, request, stepDuration, true);

        // Full-span capacity check for expanded arpeggio patterns.
        if (!request.allowMeasureOverflow && preview.totalWrittenSpan > preview.remainingCapacity) {
            const std::string msg =
                "Arpeggio pattern span exceeds the remaining time in the measure.";
            preview.collisions.push_back(
                ChordWriteCollision{.code = "insufficient-time", .message = msg});
            preview.code = "insufficient-time";
            preview.message = msg;
            return preview;
        }

        const auto stringSelected = [&](int oneBasedString) -> bool {
            return oneBasedString >= 1 &&
                   oneBasedString <= static_cast<int>(request.relativeFrets->size()) &&
                   (*request.relativeFrets)[static_cast<std::size_t>(oneBasedString - 1)] >= 0;
        };

        // 1. Check held/tied notes on the target voice at `targetOffset`.
        if (caret.beat < voice.beats.size()) {
            const Beat& existingBeat = voice.beats[caret.beat];
            for (const Note& note : existingBeat.notes) {
                if (note.position && note.effects.tiedFromPrevious &&
                    stringSelected(note.position->string)) {
                    const int s = note.position->string;
                    if (!hasCollision(preview.collisions, "held-note-collision", s, caret.voice)) {
                        preview.collisions.push_back(ChordWriteCollision{
                            .code = "held-note-collision",
                            .message =
                                std::format("String {} carries a tied held note in voice {}.", s,
                                            caret.voice + 1),
                            .string = s,
                            .voice = caret.voice,
                        });
                    }
                }
            }
        }

        // 2. Check each written performance event against other voices in the same measure.
        for (const ChordPerformanceEventPreview& ev : preview.performanceEvents) {
            if (!ev.note.position) {
                continue;
            }
            const int evString = ev.note.position->string;
            const Fraction evStart = preview.targetOffset + ev.writtenOffset;
            const Fraction evEnd = evStart + ev.writtenDuration.length();

            for (std::size_t v = 0; v < Measure::kMaxVoices; ++v) {
                if (v == caret.voice) {
                    continue;
                }
                Fraction cursor(0);
                for (const Beat& otherBeat : measure.voices[v].beats) {
                    const Fraction beatEnd = cursor + otherBeat.duration.length();
                    if (rangesOverlap(evStart, evEnd, cursor, beatEnd)) {
                        for (const Note& note : otherBeat.notes) {
                            if (note.position && note.position->string == evString) {
                                if (!hasCollision(preview.collisions,
                                                  "other-voice-string-collision", evString, v)) {
                                    preview.collisions.push_back(ChordWriteCollision{
                                        .code = "other-voice-string-collision",
                                        .message = std::format("String {} is already occupied by "
                                                               "voice {} during this time.",
                                                               evString, v + 1),
                                        .string = evString,
                                        .voice = v,
                                    });
                                }
                            }
                        }
                    }
                    cursor = beatEnd;
                }
            }
        }

        for (const int s : initialReserved) {
            if (stringSelected(s) &&
                !hasCollision(preview.collisions, "other-voice-string-collision", s,
                              std::nullopt) &&
                !hasCollision(preview.collisions, "held-note-collision", s, caret.voice)) {
                const bool noneForString =
                    std::ranges::none_of(preview.collisions, [s](const ChordWriteCollision& c) {
                        return c.string == s;
                    });
                if (noneForString) {
                    preview.collisions.push_back(ChordWriteCollision{
                        .code = "held-note-collision",
                        .message = std::format("String {} is reserved at this beat.", s),
                        .string = s,
                    });
                }
            }
        }

        if (!preview.collisions.empty()) {
            preview.code = preview.collisions.front().code;
            preview.message = preview.collisions.front().message;
            return preview;
        }

        if (!fingering.playable) {
            preview.code = "invalid-fingering";
            preview.message = fingering.rejections.empty()
                                  ? std::string("Chord shape fails target fingering validation.")
                                  : fingering.rejections.front().message;
            return preview;
        }

        preview.valid = true;
        preview.code = "ok";
        preview.message = std::format("Ready to write {} fretted note(s).", preview.notes.size());
        return preview;
    }

    // Non-fretted pitched staff path (e.g. piano, strings, winds).
    std::vector<Pitch> candidatePitches = request.pitches;
    if (candidatePitches.empty() && !trimmedSymbol.empty()) {
        if (const std::optional<ChordAnalysis> analysis = describeChordName(trimmedSymbol)) {
            candidatePitches = derivePitchesFromChord(*analysis, request.defaultOctave);
        }
    }
    if (candidatePitches.empty()) {
        preview.code = "missing-pitches";
        preview.message = "Provide pitches or a recognisable chord symbol for non-fretted staves.";
        return preview;
    }

    std::set<int> seenMidi;
    for (const Pitch& pitch : candidatePitches) {
        const int midi = pitch.midiNumber();
        if (!isMidi(midi)) {
            preview.code = "invalid-pitch";
            preview.message =
                std::format("Pitch {} lies outside the MIDI range 0..127.", pitch.toString());
            return preview;
        }
        if (seenMidi.insert(midi).second) {
            preview.notes.push_back(Note{.pitch = pitch, .position = std::nullopt});
        }
    }
    populatePerformancePreview(preview, request, stepDuration, false);

    if (!request.allowMeasureOverflow && preview.totalWrittenSpan > preview.remainingCapacity) {
        const std::string msg = "Arpeggio pattern span exceeds the remaining time in the measure.";
        preview.collisions.push_back(
            ChordWriteCollision{.code = "insufficient-time", .message = msg});
        preview.code = "insufficient-time";
        preview.message = msg;
        return preview;
    }

    preview.valid = true;
    preview.code = "ok";
    preview.message = std::format("Ready to write {} pitched note(s).", preview.notes.size());
    return preview;
}

ChordWriteResult writeChordNotes(const Song& song, const Caret& caret,
                                 const ChordWriteRequest& request) {
    ChordWriteResult result;
    result.preview = previewChordNoteWrite(song, caret, request);
    result.entry.caret = result.preview.target;
    if (!result.preview.valid) {
        return result;
    }

    Measure content = song.track(caret.track).staff(caret.staff).measure(caret.measure);
    Voice& voice = content.voices[caret.voice];
    const bool arpeggio = isArpeggioMode(result.preview.performanceMode);

    if (!arpeggio) {
        if (request.placement == ChordWritePlacement::Insert) {
            Beat beat;
            beat.duration = request.duration;
            beat.notes = result.preview.notes;
            beat.effects.strum = result.preview.beatStrum;
            if (result.preview.symbol) {
                beat.chord = SharedOptional<ChordSymbol>(*result.preview.symbol);
            }
            voice.beats.insert(voice.beats.begin() + static_cast<std::ptrdiff_t>(caret.beat),
                               std::move(beat));
        } else if (voice.beats.empty()) {
            Beat beat;
            beat.duration = request.duration;
            beat.notes = result.preview.notes;
            beat.effects.strum = result.preview.beatStrum;
            if (result.preview.symbol) {
                beat.chord = SharedOptional<ChordSymbol>(*result.preview.symbol);
            }
            voice.beats.push_back(std::move(beat));
        } else {
            Beat& beat = voice.beats[caret.beat];
            beat.duration = request.duration;
            beat.notes = result.preview.notes;
            if (result.preview.performanceMode != ChordPerformanceMode::Block) {
                beat.effects.strum = result.preview.beatStrum;
            }
            if (result.preview.symbol) {
                beat.chord = SharedOptional<ChordSymbol>(*result.preview.symbol);
            }
        }
    } else {
        std::vector<Beat> patternBeats;
        patternBeats.reserve(result.preview.performanceEvents.size());
        for (std::size_t i = 0; i < result.preview.performanceEvents.size(); ++i) {
            const ChordPerformanceEventPreview& ev = result.preview.performanceEvents[i];
            Beat beat;
            beat.duration = ev.writtenDuration;
            beat.notes = {ev.note};
            beat.effects.strum = Strum::None;
            if (i == 0 && result.preview.symbol) {
                beat.chord = SharedOptional<ChordSymbol>(*result.preview.symbol);
            }
            patternBeats.push_back(std::move(beat));
        }
        if (request.placement == ChordWritePlacement::Insert) {
            voice.beats.insert(voice.beats.begin() + static_cast<std::ptrdiff_t>(caret.beat),
                               std::make_move_iterator(patternBeats.begin()),
                               std::make_move_iterator(patternBeats.end()));
        } else if (voice.beats.empty()) {
            voice.beats = std::move(patternBeats);
        } else if (!patternBeats.empty()) {
            Beat& first = voice.beats[caret.beat];
            first.duration = patternBeats.front().duration;
            first.notes = std::move(patternBeats.front().notes);
            first.effects.strum = Strum::None;
            if (result.preview.symbol) {
                first.chord = SharedOptional<ChordSymbol>(*result.preview.symbol);
            }
            if (patternBeats.size() > 1) {
                voice.beats.insert(voice.beats.begin() + static_cast<std::ptrdiff_t>(caret.beat) +
                                       1,
                                   std::make_move_iterator(patternBeats.begin() + 1),
                                   std::make_move_iterator(patternBeats.end()));
            }
        }
    }

    const std::string_view cmdName = request.placement == ChordWritePlacement::Insert
                                         ? edit_names::kInsertNote
                                         : edit_names::kEnterNote;
    // The beat after what was written: in this measure, or the next one's first.
    const std::vector<Beat>& old =
        song.track(caret.track).staff(caret.staff).measure(caret.measure).voices[caret.voice].beats;
    const std::size_t left =
        old.size() - std::min(old.size(), request.placement == ChordWritePlacement::Insert
                                              ? caret.beat
                                              : caret.beat + 1);
    detail::Seam seam{.track = caret.track, .staff = caret.staff, .voice = caret.voice};
    if (left > 0) {
        seam.after = {.measure = caret.measure, .beat = voice.beats.size() - left};
        seam.before = {.measure = caret.measure, .beat = old.size() - left};
    } else {
        seam.after = {.measure = caret.measure + 1};
        seam.before = seam.after;
    }
    result.entry.command = detail::strikeLostTies(
        song,
        std::make_unique<ReplaceMeasure>(caret.track, caret.staff, caret.measure,
                                         std::move(content), std::string(cmdName)),
        {seam});
    return result;
}

} // namespace ghostnote::core
