// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/entry.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/lyrics.hpp>
#include <ghostnote/core/midi.hpp>
#include <ghostnote/core/transpose.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <format>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace ghostnote::core {

namespace {

const Voice& voiceAt(const Song& song, const Caret& caret) {
    return song.track(caret.track).staff(caret.staff).measure(caret.measure).voices.at(caret.voice);
}

bool isDrumStaff(const Staff& staff) {
    return staff.clef() == Clef::Percussion;
}

int stringCountOf(const Staff& staff) {
    if (staff.isFretted()) {
        return staff.tuning()->stringCount();
    }
    return isDrumStaff(staff) ? static_cast<int>(drumPieces().size()) : 1;
}

/// The General MIDI key of drum lane `lane` (1 is the top).
int laneKey(int lane) {
    return drumPieces()[static_cast<std::size_t>(lane - 1)].key;
}

/// Where a hit sits among the lanes; keys without a lane go after them.
std::size_t laneOf(const Note& note) {
    const auto pieces = drumPieces();
    const auto found = std::ranges::find(pieces, note.pitch.midiNumber(), &DrumPiece::key);
    return static_cast<std::size_t>(found - pieces.begin());
}

/// The furthest index a caret can have in its voice: the free slot of a voice
/// shorter than its measure, otherwise the last beat.
std::size_t lastIndex(const Song& song, const Caret& caret) {
    const Voice& voice = voiceAt(song, caret);
    const bool isShort =
        voice.length() < song.measureHeader(caret.measure).timeSignature.measureLength();
    return voice.beats.empty() || isShort ? voice.beats.size() : voice.beats.size() - 1;
}

/// The sign of measure `i` of a measure repeat of `measures` measures.
MeasureRepeat repeatKind(std::size_t measures, std::size_t i) {
    if (measures == 1) {
        return MeasureRepeat::One;
    }
    return i == 0 ? MeasureRepeat::TwoFirst : MeasureRepeat::TwoSecond;
}

/// The caret's measure as it is, to edit and put back.
Measure measureAt(const Song& song, const Caret& caret) {
    return song.track(caret.track).staff(caret.staff).measure(caret.measure);
}

Entry replace(const Caret& caret, Measure content, std::string name) {
    return Entry{.command = std::make_unique<ReplaceMeasure>(
                     caret.track, caret.staff, caret.measure, std::move(content), std::move(name)),
                 .caret = caret};
}

Entry unchanged(const Caret& caret) {
    return Entry{.command = nullptr, .caret = caret};
}

/// The edit is not made, for `why` (ADR-0180).
Entry refuse(const Caret& caret, Refusal why) {
    return Entry{.command = nullptr, .caret = caret, .refused = why};
}

/// Nothing changed because nothing at the caret takes the edit (ADR-0123).
Entry missed(const Caret& caret) {
    return refuse(caret, Refusal::NothingAtCaret);
}

/// Where the caret's beat (or the free slot) starts in its measure.
Fraction caretStart(const Song& song, const Caret& caret) {
    const std::vector<Beat>& beats = voiceAt(song, caret).beats;
    Fraction start;
    for (std::size_t b = 0; b < caret.beat && b < beats.size(); ++b) {
        start += beats[b].duration.length();
    }
    return start;
}

/// The loudest dynamic of the notes struck in `notes`; tied notes only sustain.
std::optional<Dynamic> struckDynamic(const std::vector<Note>& notes) {
    std::optional<Dynamic> loudest;
    for (const Note& note : notes) {
        if (!note.effects.tiedFromPrevious && (!loudest || note.effects.dynamic > *loudest)) {
            loudest = note.effects.dynamic;
        }
    }
    return loudest;
}

/// The loudest struck dynamic at each start of measure m of `staff` with struck
/// notes, over every voice, from `from` on.
std::map<Fraction, Dynamic> struckStarts(const Staff& staff, std::size_t m, const Fraction& from) {
    std::map<Fraction, Dynamic> starts;
    for (const Voice& voice : staff.measure(m).voices) {
        Fraction start;
        for (const Beat& beat : voice.beats) {
            if (const std::optional<Dynamic> struck = struckDynamic(beat.notes);
                struck && !(start < from)) {
                const auto [it, added] = starts.try_emplace(start, *struck);
                if (!added && *struck > it->second) {
                    it->second = *struck;
                }
            }
            start += beat.duration.length();
        }
    }
    return starts;
}

bool isOnString(const Note& note, int string) {
    return note.position && note.position->string == string;
}

/// Steps from C0: C4 is 28, B4 34.
int diatonicIndex(const Pitch& pitch) {
    return pitch.octave() * 7 + static_cast<int>(pitch.step());
}

int floorDiv(int value, int divisor) {
    const int quotient = value / divisor;
    return quotient * divisor > value ? quotient - 1 : quotient;
}

/// The interval from the sound to the written note of an instrument written
/// `offset` semitones above its sound: a major second for 2, an octave for 12.
Interval writtenInterval(int offset) {
    const int octaves = floorDiv(offset, kSemitonesPerOctave);
    const int chromatic = offset - kSemitonesPerOctave * octaves;
    return Interval{.steps = static_cast<int>(std::lround(chromatic * 7.0 / 12.0)) + 7 * octaves,
                    .semitones = offset};
}

Interval inverse(Interval interval) {
    return Interval{.steps = -interval.steps, .semitones = -interval.semitones};
}

/// The written note of the middle line of a staff with `clef`, as a step index.
int middleLine(Clef clef) {
    constexpr int kB4 = 34;
    constexpr int kD3 = 22;
    constexpr int kC4 = 28;
    constexpr int kA3 = 26;
    switch (clef) {
    case Clef::Bass:
    case Clef::Bass8vb:
        return kD3;
    case Clef::Alto:
        return kC4;
    case Clef::Tenor:
        return kA3;
    case Clef::Treble:
    case Clef::Treble8vb:
    case Clef::Percussion:
        break;
    }
    return kB4;
}

const Note& highest(const std::vector<Note>& notes) {
    return *std::ranges::max_element(notes, {},
                                     [](const Note& note) { return note.pitch.midiNumber(); });
}

/// The highest note of the last beat with notes before the caret's, in its
/// voice, looking back through earlier measures.
const Note* previousNote(const Song& song, const Caret& caret) {
    const Staff& staff = song.track(caret.track).staff(caret.staff);
    for (std::size_t m = caret.measure + 1; m-- > 0;) {
        const std::vector<Beat>& beats = staff.measure(m).voices.at(caret.voice).beats;
        std::size_t end = m == caret.measure ? std::min(caret.beat, beats.size()) : beats.size();
        while (end-- > 0) {
            if (!beats[end].isRest()) {
                return &highest(beats[end].notes);
            }
        }
    }
    return nullptr;
}

/// Where a note of `pitch` goes in measure `measure` of a fretted staff, under
/// the tuning in force there: the caret's string when it reaches it, otherwise
/// the nearest string that does, skipping `taken` strings; none when no string
/// can play it.
std::optional<FretPosition> placeOnString(const Staff& staff, std::size_t measure,
                                          const Pitch& pitch, int caretString,
                                          const std::vector<int>& taken) {
    std::optional<FretPosition> best;
    for (const FretPosition& position :
         staff.tuningAt(measure)->positionsFor(pitch, staff.capo())) {
        if (std::ranges::find(taken, int{position.string}) != taken.end()) {
            continue;
        }
        const int distance = std::abs(position.string - caretString);
        if (!best || distance < std::abs(best->string - caretString)) {
            best = position;
        }
    }
    return best;
}

/// The step index of a new note on `step`: above `top` within an octave for a
/// chord, otherwise at most three steps from `reference`.
int stepIndex(int wanted, int reference, bool above) {
    int delta = (((wanted - reference) % 7) + 7) % 7;
    if (above) {
        return reference + (delta == 0 ? 7 : delta);
    }
    if (delta > 3) {
        delta -= 7;
    }
    return reference + delta;
}

bool hasEffect(const NoteEffects& fx, NoteEffect effect) {
    switch (effect) {
    case NoteEffect::Tie:
        return fx.tiedFromPrevious;
    case NoteEffect::Legato:
        return fx.legatoFromPrevious;
    case NoteEffect::Slide:
        return fx.slideOut != SlideOut::None;
    case NoteEffect::Bend:
        return !fx.bend.isEmpty();
    case NoteEffect::Vibrato:
        return fx.vibrato != Vibrato::None;
    case NoteEffect::PalmMute:
        return fx.palmMute;
    case NoteEffect::DeadNote:
        return fx.deadNote;
    case NoteEffect::LetRing:
        return fx.letRing;
    case NoteEffect::Harmonic:
        return fx.harmonic.kind != HarmonicKind::None;
    case NoteEffect::Ghost:
        return fx.ghost;
    case NoteEffect::Accent:
        return fx.accent != Accent::None;
    case NoteEffect::Staccato:
        return fx.staccato;
    case NoteEffect::Tenuto:
        return fx.tenuto;
    case NoteEffect::Staccatissimo:
        return fx.staccatissimo;
    }
    return false;
}

/// The beat just before the caret's in its voice, across the barline; null at
/// the start of the song or when the previous voice does not meet the barline.
const Beat* beatBefore(const Song& song, const Caret& caret) {
    const Staff& staff = song.track(caret.track).staff(caret.staff);
    if (caret.beat > 0) {
        return &staff.measure(caret.measure).voices.at(caret.voice).beats.at(caret.beat - 1);
    }
    if (caret.measure == 0) {
        return nullptr;
    }
    const Voice& voice = staff.measure(caret.measure - 1).voices.at(caret.voice);
    if (voice.isEmpty() ||
        voice.length() != song.measureHeader(caret.measure - 1).timeSignature.measureLength()) {
        return nullptr;
    }
    return &voice.beats.back();
}

/// The note of `previous` that a tie on `note` continues.
const Note* tiedTo(const Beat* previous, const Note& note, bool fretted) {
    if (previous == nullptr) {
        return nullptr;
    }
    const auto& notes = previous->notes;
    if (fretted) {
        const auto found = std::ranges::find_if(notes, [&](const Note& candidate) {
            return candidate.position && note.position &&
                   candidate.position->string == note.position->string;
        });
        return found == notes.end() ? nullptr : &*found;
    }
    const auto same = std::ranges::find_if(
        notes, [&](const Note& candidate) { return candidate.pitch.isEnharmonicWith(note.pitch); });
    if (same != notes.end()) {
        return &*same;
    }
    return notes.size() == 1 ? &notes.front() : nullptr;
}

// Whether toggleEffect reaches `note` with the caret on `string`: the note on
// that string on a fretted staff, the lane's hit on a percussion staff, every
// note elsewhere.
bool isEffectTarget(const Note& note, const Staff& staff, int string) {
    if (staff.isFretted()) {
        return isOnString(note, string);
    }
    return !isDrumStaff(staff) || note.pitch.midiNumber() == laneKey(string);
}

} // namespace

bool hasCaret(const Song& song) noexcept {
    return song.trackCount() > 0 && song.measureCount() > 0;
}

Caret clampCaret(const Song& song, Caret caret) {
    if (!hasCaret(song)) {
        throw std::invalid_argument("clampCaret: a song without tracks or measures has no caret");
    }
    caret.track = std::min(caret.track, song.trackCount() - 1);
    const Track& track = song.track(caret.track);
    caret.staff = std::min(caret.staff, track.staffCount() - 1);
    caret.measure = std::min(caret.measure, song.measureCount() - 1);
    caret.voice = std::min(caret.voice, Measure::kMaxVoices - 1);
    caret.beat = std::min(caret.beat, lastIndex(song, caret));
    caret.string = std::clamp(caret.string, 1, stringCountOf(track.staff(caret.staff)));
    return caret;
}

bool onFreeSlot(const Song& song, const Caret& caret) {
    return caret.beat >= voiceAt(song, caret).beats.size();
}

Caret moveCaret(const Song& song, const Caret& from, CaretMove move) {
    Caret caret = clampCaret(song, from);
    const bool hasNextMeasure = caret.measure + 1 < song.measureCount();
    switch (move) {
    case CaretMove::NextBeat:
        if (caret.beat < lastIndex(song, caret)) {
            ++caret.beat;
        } else if (hasNextMeasure) {
            ++caret.measure;
            caret.beat = 0;
        }
        break;
    case CaretMove::PreviousBeat:
        if (caret.beat > 0) {
            --caret.beat;
        } else if (caret.measure > 0) {
            --caret.measure;
            caret.beat = lastIndex(song, caret);
        }
        break;
    case CaretMove::NextMeasure:
        if (hasNextMeasure) {
            ++caret.measure;
            caret.beat = 0;
        }
        break;
    case CaretMove::PreviousMeasure:
        if (caret.beat == 0 && caret.measure > 0) {
            --caret.measure;
        }
        caret.beat = 0;
        break;
    case CaretMove::StringUp:
        caret.string = std::max(1, caret.string - 1);
        break;
    case CaretMove::StringDown:
        caret.string =
            std::min(stringCountOf(song.track(caret.track).staff(caret.staff)), caret.string + 1);
        break;
    }
    return caret;
}

Entry enterFret(const Song& song, const Caret& at, int fret, Duration duration, TypingMode typing) {
    const Caret caret = clampCaret(song, at);
    const Staff& staff = song.track(caret.track).staff(caret.staff);
    if (!staff.isFretted()) {
        return refuse(caret, Refusal::NeedsStrings);
    }
    if (fret < 0 || staff.capo() + fret > Tuning::kMaxFret) {
        return refuse(caret, Refusal::OffTheNeck);
    }
    Note note = staff.frettedNoteAt(caret.measure, caret.string, fret);
    note.pitch = song.measureHeader(caret.measure).keySignature.spell(note.pitch.midiNumber());
    note.effects.dynamic = dynamicAt(song, caret);

    Measure content = measureAt(song, caret);
    std::vector<Beat>& beats = content.voices.at(caret.voice).beats;
    if (caret.beat == beats.size()) {
        beats.push_back(Beat{.duration = duration, .notes = {std::move(note)}});
        return replace(caret, std::move(content), "Enter note");
    }
    if (typing == TypingMode::Insert) {
        beats.insert(beats.begin() + static_cast<std::ptrdiff_t>(caret.beat),
                     Beat{.duration = duration, .notes = {std::move(note)}});
        return replace(caret, std::move(content), "Insert note");
    }
    std::vector<Note>& notes = beats[caret.beat].notes;
    const auto same = std::ranges::find_if(
        notes, [&](const Note& existing) { return isOnString(existing, caret.string); });
    if (same != notes.end()) {
        note.effects = same->effects;
        if (*same == note) {
            return unchanged(caret);
        }
        *same = std::move(note);
    } else {
        // Chords keep their notes from the highest string down.
        const auto lower = std::ranges::find_if(notes, [&](const Note& existing) {
            return existing.position && existing.position->string > caret.string;
        });
        notes.insert(lower, std::move(note));
    }
    return replace(caret, std::move(content), "Enter note");
}

namespace {

bool pitchedStaff(const Song& song, const Caret& caret) {
    const Track& track = song.track(caret.track);
    return track.staff(caret.staff).clef() != Clef::Percussion &&
           track.instrument().kind != InstrumentKind::Percussion;
}

/// Whether a note on the caret's beat joins its chord: asked for, on a beat
/// with notes.
bool joinsChord(const Song& song, const Caret& caret, PitchMode mode) {
    const std::vector<Beat>& beats = song.track(caret.track)
                                         .staff(caret.staff)
                                         .measure(caret.measure)
                                         .voices.at(caret.voice)
                                         .beats;
    return mode == PitchMode::AddToChord && caret.beat < beats.size() &&
           !beats[caret.beat].isRest();
}

/// The note written `index` steps from C0 on the caret's pitched staff, with
/// the accidental of the measure's key, sounding `octaves` octaves above where
/// it is written (under an octave line): on the caret's beat as enterPitch()
/// puts it, joining the beat's chord when `chord`. A note the chord already has
/// changes nothing.
Entry enterStepIndex(const Song& song, Caret caret, int index, int octaves, Duration duration,
                     bool chord, TypingMode typing) {
    const Track& track = song.track(caret.track);
    const Staff& staff = track.staff(caret.staff);
    const Interval toWritten = writtenInterval(track.instrument().writtenOffset);
    const KeySignature writtenKey =
        transposed(song.measureHeader(caret.measure).keySignature, toWritten);

    const int octave = floorDiv(index, 7) + octaves;
    const auto step = static_cast<Step>(index - 7 * floorDiv(index, 7));
    const int alter = writtenKey.alterFor(step);
    const int midi =
        (octave + 1) * kSemitonesPerOctave + Pitch(step, 0, 4).midiNumber() - 60 + alter;
    if (!isMidi(midi)) {
        return refuse(caret, Refusal::OutOfRange);
    }
    const std::optional<Pitch> sounding =
        transposed(Pitch(step, alter, octave), inverse(toWritten));
    if (!sounding) {
        return refuse(caret, Refusal::OutOfRange);
    }

    Measure content = measureAt(song, caret);
    std::vector<Beat>& beats = content.voices.at(caret.voice).beats;
    const bool onBeat = caret.beat < beats.size();
    if (chord && std::ranges::any_of(beats[caret.beat].notes, [&](const Note& existing) {
            return existing.pitch.midiNumber() == sounding->midiNumber();
        })) {
        return unchanged(caret);
    }

    Note note{.pitch = *sounding};
    note.effects.dynamic = dynamicAt(song, caret);
    if (staff.isFretted()) {
        std::vector<int> taken;
        if (chord) {
            for (const Note& existing : beats[caret.beat].notes) {
                if (existing.position) {
                    taken.push_back(existing.position->string);
                }
            }
        }
        note.position = placeOnString(staff, caret.measure, note.pitch, caret.string, taken);
        if (!note.position) {
            return refuse(caret, Refusal::NoString);
        }
        caret.string = note.position->string;
    }

    if (!onBeat) {
        beats.push_back(Beat{.duration = duration, .notes = {std::move(note)}});
        return replace(caret, std::move(content), "Enter note");
    }
    if (!chord && typing == TypingMode::Insert) {
        beats.insert(beats.begin() + static_cast<std::ptrdiff_t>(caret.beat),
                     Beat{.duration = duration, .notes = {std::move(note)}});
        return replace(caret, std::move(content), "Insert note");
    }
    std::vector<Note>& notes = beats[caret.beat].notes;
    if (!chord) {
        if (notes.size() == 1 && notes.front() == note) {
            return unchanged(caret);
        }
        notes = {std::move(note)};
    } else if (note.position) {
        // Chords keep their notes from the highest string down.
        const int string = note.position->string;
        const auto lower = std::ranges::find_if(notes, [&](const Note& existing) {
            return existing.position && existing.position->string > string;
        });
        notes.insert(lower, std::move(note));
    } else {
        // The highest note first.
        const int pitch = note.pitch.midiNumber();
        const auto lower = std::ranges::find_if(
            notes, [&](const Note& existing) { return existing.pitch.midiNumber() < pitch; });
        notes.insert(lower, std::move(note));
    }
    return replace(caret, std::move(content), "Enter note");
}

} // namespace

Entry enterPitch(const Song& song, const Caret& at, Step step, Duration duration, PitchMode mode,
                 TypingMode typing) {
    const Caret caret = clampCaret(song, at);
    if (!pitchedStaff(song, caret)) {
        return refuse(caret, Refusal::NoNoteNames);
    }
    const Track& track = song.track(caret.track);
    const Staff& staff = track.staff(caret.staff);
    const Interval toWritten = writtenInterval(track.instrument().writtenOffset);
    const auto written = [&](const Note& note) {
        const std::optional<Pitch> pitch = transposed(note.pitch, toWritten);
        return diatonicIndex(pitch ? *pitch : note.pitch);
    };
    const bool chord = joinsChord(song, caret, mode);
    int index = 0;
    if (chord) {
        const Beat& beat = staff.measure(caret.measure).voices.at(caret.voice).beats[caret.beat];
        index = stepIndex(static_cast<int>(step), written(highest(beat.notes)), true);
    } else {
        const Note* previous = previousNote(song, caret);
        index = stepIndex(static_cast<int>(step),
                          previous ? written(*previous) : middleLine(staff.clefAt(caret.measure)),
                          false);
    }
    return enterStepIndex(song, caret, index, 0, duration, chord, typing);
}

Entry enterWritten(const Song& song, const Caret& at, int written, Duration duration,
                   PitchMode mode, TypingMode typing) {
    const Caret caret = clampCaret(song, at);
    if (!pitchedStaff(song, caret)) {
        return refuse(caret, Refusal::NoNoteNames);
    }
    const bool chord = joinsChord(song, caret, mode);
    // On the caret's beat the note sounds where the beat's octave line puts it.
    const std::vector<Beat>& beats = song.track(caret.track)
                                         .staff(caret.staff)
                                         .measure(caret.measure)
                                         .voices.at(caret.voice)
                                         .beats;
    const bool onTheBeat = caret.beat < beats.size() && (chord || typing == TypingMode::Overwrite);
    const int octaves = onTheBeat ? ottavaOctaves(beats[caret.beat].effects.ottava) : 0;
    return enterStepIndex(song, caret, written, octaves, duration, chord, typing);
}

Entry shiftPitch(const Song& song, const Caret& at, int semitones) {
    const Caret caret = clampCaret(song, at);
    if (semitones == 0 || onFreeSlot(song, caret)) {
        return unchanged(caret);
    }
    const Staff& staff = song.track(caret.track).staff(caret.staff);
    const KeySignature& key = song.measureHeader(caret.measure).keySignature;
    Measure content = measureAt(song, caret);
    std::vector<Note>& notes = content.voices.at(caret.voice).beats[caret.beat].notes;
    bool changed = false;
    for (Note& note : notes) {
        if (staff.isFretted()) {
            if (!isOnString(note, caret.string)) {
                continue;
            }
            const int fret = note.position->fret + semitones;
            if (fret < 0 || staff.capo() + fret > Tuning::kMaxFret) {
                return refuse(caret, Refusal::OffTheNeck);
            }
            const Note moved = staff.frettedNoteAt(caret.measure, caret.string, fret);
            note.pitch = key.spell(moved.pitch.midiNumber());
            note.position = moved.position;
        } else {
            const int midi = note.pitch.midiNumber() + semitones;
            if (!isMidi(midi)) {
                return refuse(caret, Refusal::OutOfRange);
            }
            note.pitch = key.spell(midi);
        }
        changed = true;
    }
    if (!changed) {
        return unchanged(caret);
    }
    return replace(caret, std::move(content), "Change pitch");
}

namespace {

// A beat of a staff's voice, by measure and index.
struct BeatAt {
    std::size_t measure = 0;
    std::size_t beat = 0;
};

const Note* noteOnString(const Beat& beat, int string) {
    const auto found = std::ranges::find_if(
        beat.notes, [string](const Note& note) { return isOnString(note, string); });
    return found == beat.notes.end() ? nullptr : &*found;
}

// The beats of the note on `string` at `from` and of the notes of its pitch
// tied to it, in the order they are played. On a fretted staff a tie
// continues the note on its string of the beat before, across the barline.
std::vector<BeatAt> tiedBeats(const Staff& staff, std::size_t voice, BeatAt from, int string) {
    const auto beats = [&staff, voice](std::size_t measure) -> const std::vector<Beat>& {
        return staff.measure(measure).voices.at(voice).beats;
    };
    const auto noteAt = [&](BeatAt at) {
        return noteOnString(beats(at.measure)[at.beat], string);
    };
    const int midi = noteAt(from)->pitch.midiNumber();
    const auto joins = [midi](const Note* note) {
        return note != nullptr && note->pitch.midiNumber() == midi;
    };
    std::vector<BeatAt> out;
    for (BeatAt at = from; noteAt(at)->effects.tiedFromPrevious;) {
        if (at.beat > 0) {
            --at.beat;
        } else if (at.measure > 0 && !beats(at.measure - 1).empty()) {
            --at.measure;
            at.beat = beats(at.measure).size() - 1;
        } else {
            break;
        }
        if (!joins(noteAt(at))) {
            break;
        }
        out.push_back(at);
    }
    std::ranges::reverse(out);
    out.push_back(from);
    for (BeatAt at = from;;) {
        if (at.beat + 1 < beats(at.measure).size()) {
            ++at.beat;
        } else if (at.measure + 1 < staff.measureCount() && !beats(at.measure + 1).empty()) {
            ++at.measure;
            at.beat = 0;
        } else {
            break;
        }
        const Note* next = noteAt(at);
        if (!joins(next) || !next->effects.tiedFromPrevious) {
            break;
        }
        out.push_back(at);
    }
    return out;
}

} // namespace

Entry moveToString(const Song& song, const Caret& at, CaretMove side) {
    if (side != CaretMove::StringUp && side != CaretMove::StringDown) {
        throw std::invalid_argument("moveToString: side must be StringUp or StringDown");
    }
    const Caret caret = clampCaret(song, at);
    const Staff& staff = song.track(caret.track).staff(caret.staff);
    if (!staff.isFretted()) {
        return refuse(caret, Refusal::NeedsStrings);
    }
    if (onFreeSlot(song, caret)) {
        return missed(caret);
    }
    const Note* note = noteOnString(voiceAt(song, caret).beats[caret.beat], caret.string);
    if (note == nullptr) {
        return missed(caret);
    }
    const std::vector<BeatAt> beats =
        tiedBeats(staff, caret.voice, BeatAt{caret.measure, caret.beat}, caret.string);
    const Tuning& tuning = *staff.tuningAt(caret.measure);
    // A tie into a measure under another tuning (ADR-0201) holds no string
    // the note could move to on every beat.
    if (std::ranges::any_of(
            beats, [&](const BeatAt& b) { return *staff.tuningAt(b.measure) != tuning; })) {
        return refuse(caret, Refusal::NoString);
    }
    const int midi = note->pitch.midiNumber();
    const int step = side == CaretMove::StringUp ? -1 : 1;
    // The nearest string that way that reaches the note and is free on every
    // beat the tie holds; a re-entrant tuning may skip one that does not.
    int string = 0;
    int fret = 0;
    for (int s = caret.string + step; s >= 1 && s <= tuning.stringCount(); s += step) {
        const int f = midi - tuning.openString(s).midiNumber() - staff.capo();
        const bool free = std::ranges::none_of(beats, [&](const BeatAt& b) {
            return noteOnString(staff.measure(b.measure).voices.at(caret.voice).beats[b.beat], s) !=
                   nullptr;
        });
        if (f >= 0 && staff.capo() + f <= Tuning::kMaxFret && free) {
            string = s;
            fret = f;
            break;
        }
    }
    if (string == 0) {
        return refuse(caret, Refusal::NoString);
    }
    constexpr int kTenths = 10;
    const int frets = fret - note->position->fret;
    Harmonic harmonic = note->effects.harmonic;
    if (harmonic.kind == HarmonicKind::Natural) {
        harmonic.fretTenths = static_cast<std::int16_t>(harmonic.fretTenths + frets * kTenths);
        if (!naturalHarmonicSemitones(harmonic.fretTenths / static_cast<double>(kTenths))) {
            return refuse(caret, Refusal::NoNaturalHarmonic);
        }
    }
    const FretPosition place{.string = static_cast<std::int8_t>(string),
                             .fret = static_cast<std::int8_t>(fret)};
    std::vector<std::unique_ptr<Command>> commands;
    for (std::size_t first = 0; first < beats.size();) {
        const std::size_t measure = beats[first].measure;
        Measure content = staff.measure(measure);
        std::size_t next = first;
        for (; next < beats.size() && beats[next].measure == measure; ++next) {
            Beat& beat = content.voices.at(caret.voice).beats[beats[next].beat];
            for (Note& moved : beat.notes) {
                if (isOnString(moved, caret.string)) {
                    moved.position = place;
                    if (moved.effects.harmonic.kind == HarmonicKind::Natural) {
                        moved.effects.harmonic.fretTenths = harmonic.fretTenths;
                    }
                }
            }
        }
        commands.push_back(std::make_unique<ReplaceMeasure>(caret.track, caret.staff, measure,
                                                            std::move(content), "Change string"));
        first = next;
    }
    Caret moved = caret;
    moved.string = string;
    if (commands.size() == 1) {
        return Entry{.command = std::move(commands.front()), .caret = moved};
    }
    return Entry{.command = std::make_unique<CommandGroup>("Change string", std::move(commands)),
                 .caret = moved};
}

Entry setBeatDuration(const Song& song, const Caret& at, Duration duration) {
    const Caret caret = clampCaret(song, at);
    if (onFreeSlot(song, caret)) {
        return unchanged(caret);
    }
    Measure content = measureAt(song, caret);
    Beat& beat = content.voices.at(caret.voice).beats[caret.beat];
    if (beat.duration == duration) {
        return unchanged(caret);
    }
    beat.duration = duration;
    return replace(caret, std::move(content), "Change duration");
}

Entry deleteAtCaret(const Song& song, const Caret& at) {
    const Caret caret = clampCaret(song, at);
    if (onFreeSlot(song, caret)) {
        return unchanged(caret);
    }
    Measure content = measureAt(song, caret);
    std::vector<Beat>& beats = content.voices.at(caret.voice).beats;
    const auto beat = beats.begin() + static_cast<std::ptrdiff_t>(caret.beat);
    if (beat->isRest()) {
        beats.erase(beat);
        return replace(caret, std::move(content), "Delete");
    }
    const Staff& staff = song.track(caret.track).staff(caret.staff);
    const bool drums = isDrumStaff(staff);
    const bool fretted = staff.isFretted();
    const auto removed = std::ranges::remove_if(beat->notes, [&](const Note& note) {
        if (drums) {
            return note.pitch.midiNumber() == laneKey(caret.string);
        }
        return !fretted || isOnString(note, caret.string);
    });
    if (removed.empty()) {
        return unchanged(caret);
    }
    beat->notes.erase(removed.begin(), removed.end());
    return replace(caret, std::move(content), "Delete");
}

Entry deleteBeat(const Song& song, const Caret& at) {
    const Caret caret = clampCaret(song, at);
    if (onFreeSlot(song, caret)) {
        return unchanged(caret);
    }
    Measure content = measureAt(song, caret);
    std::vector<Beat>& beats = content.voices.at(caret.voice).beats;
    beats.erase(beats.begin() + static_cast<std::ptrdiff_t>(caret.beat));
    return replace(caret, std::move(content), "Delete beat");
}

Entry insertRest(const Song& song, const Caret& at, Duration duration) {
    const Caret caret = clampCaret(song, at);
    Measure content = measureAt(song, caret);
    std::vector<Beat>& beats = content.voices.at(caret.voice).beats;
    beats.insert(beats.begin() + static_cast<std::ptrdiff_t>(caret.beat),
                 Beat{.duration = duration});
    return replace(caret, std::move(content), "Insert rest");
}

Entry toggleDrum(const Song& song, const Caret& at, Duration duration) {
    const Caret caret = clampCaret(song, at);
    if (!isDrumStaff(song.track(caret.track).staff(caret.staff))) {
        return refuse(caret, Refusal::NeedsDrums);
    }
    const int key = laneKey(caret.string);
    Note hit{.pitch = Pitch::fromMidi(key)};
    hit.effects.dynamic = dynamicAt(song, caret);
    Measure content = measureAt(song, caret);
    std::vector<Beat>& beats = content.voices.at(caret.voice).beats;
    if (caret.beat == beats.size()) {
        beats.push_back(Beat{.duration = duration, .notes = {std::move(hit)}});
        return replace(caret, std::move(content), "Enter note");
    }
    std::vector<Note>& notes = beats[caret.beat].notes;
    const auto same = std::ranges::find_if(
        notes, [key](const Note& note) { return note.pitch.midiNumber() == key; });
    if (same != notes.end()) {
        notes.erase(same);
        return replace(caret, std::move(content), "Delete");
    }
    const std::size_t lane = laneOf(hit);
    const auto below =
        std::ranges::find_if(notes, [lane](const Note& note) { return laneOf(note) > lane; });
    notes.insert(below, std::move(hit));
    return replace(caret, std::move(content), "Enter note");
}

Entry toggleEffect(const Song& song, const Caret& at, NoteEffect effect) {
    constexpr int kFullStep = 200; // cents
    constexpr int kTenths = 10;
    const Caret caret = clampCaret(song, at);
    if (onFreeSlot(song, caret)) {
        return missed(caret);
    }
    const Staff& staff = song.track(caret.track).staff(caret.staff);
    const bool fretted = staff.isFretted();
    Measure content = measureAt(song, caret);
    std::vector<Note*> targets;
    for (Note& note : content.voices.at(caret.voice).beats[caret.beat].notes) {
        if (isEffectTarget(note, staff, caret.string)) {
            targets.push_back(&note);
        }
    }
    if (targets.empty()) {
        return missed(caret);
    }
    const bool on = std::ranges::any_of(
        targets, [effect](const Note* note) { return !hasEffect(note->effects, effect); });
    if (on && !fretted && needsStrings(effect)) {
        return refuse(caret, Refusal::NeedsStrings);
    }
    const Beat* previous = effect == NoteEffect::Tie && on ? beatBefore(song, caret) : nullptr;
    for (Note* note : targets) {
        NoteEffects& fx = note->effects;
        switch (effect) {
        case NoteEffect::Tie:
            if (on) {
                const Note* from = tiedTo(previous, *note, fretted);
                if (from == nullptr) {
                    return refuse(caret, Refusal::NoNoteToTie);
                }
                note->pitch = from->pitch;
                note->position = from->position;
                if (fretted) {
                    const Tuning& tuning = *staff.tuningAt(caret.measure);
                    const int string = from->position->string;
                    if (string < 1 || string > tuning.stringCount()) {
                        return refuse(caret, Refusal::NoString);
                    }
                    const int fret = note->pitch.midiNumber() -
                                     tuning.openString(string).midiNumber() - staff.capo();
                    if (fret < 0 || fret + staff.capo() > Tuning::kMaxFret) {
                        return refuse(caret, Refusal::NoString);
                    }
                    note->position->fret = static_cast<std::int8_t>(fret);
                }
            }
            fx.tiedFromPrevious = on;
            break;
        case NoteEffect::Legato:
            fx.legatoFromPrevious = on;
            break;
        case NoteEffect::Slide:
            fx.slideOut = on ? SlideOut::Shift : SlideOut::None;
            break;
        case NoteEffect::Bend:
            fx.bend = on ? BendCurve::bend(kFullStep) : BendCurve{};
            break;
        case NoteEffect::Vibrato:
            fx.vibrato = on ? Vibrato::Slight : Vibrato::None;
            break;
        case NoteEffect::PalmMute:
            fx.palmMute = on;
            break;
        case NoteEffect::DeadNote:
            fx.deadNote = on;
            break;
        case NoteEffect::LetRing:
            fx.letRing = on;
            break;
        case NoteEffect::Harmonic:
            fx.harmonic = Harmonic{};
            if (on) {
                const int fret = note->position->fret;
                if (!naturalHarmonicSemitones(fret)) {
                    return refuse(caret, Refusal::NoNaturalHarmonic);
                }
                fx.harmonic = Harmonic{.kind = HarmonicKind::Natural,
                                       .fretTenths = static_cast<std::int16_t>(fret * kTenths)};
            }
            break;
        case NoteEffect::Ghost:
            fx.ghost = on;
            break;
        case NoteEffect::Accent:
            fx.accent = on ? Accent::Accent : Accent::None;
            break;
        case NoteEffect::Staccato:
            fx.staccato = on;
            fx.staccatissimo = fx.staccatissimo && !on; // one takes the other's place
            break;
        case NoteEffect::Tenuto:
            fx.tenuto = on;
            break;
        case NoteEffect::Staccatissimo:
            fx.staccatissimo = on;
            fx.staccato = fx.staccato && !on;
            break;
        }
    }
    return replace(caret, std::move(content), "Change effect");
}

namespace {

// Changes the effects of the notes the caret is on (as for toggleEffect) with
// `change`, as one undo step named `name`; unchanged when no note changes,
// missed when there is none.
template <typename Change>
Entry changeEffects(const Song& song, const Caret& at, std::string name, Change change) {
    const Caret caret = clampCaret(song, at);
    if (onFreeSlot(song, caret)) {
        return missed(caret);
    }
    const Staff& staff = song.track(caret.track).staff(caret.staff);
    Measure content = measureAt(song, caret);
    bool found = false;
    bool changed = false;
    for (Note& note : content.voices.at(caret.voice).beats[caret.beat].notes) {
        if (isEffectTarget(note, staff, caret.string)) {
            const NoteEffects before = note.effects;
            change(note);
            found = true;
            changed = changed || note.effects != before;
        }
    }
    if (!changed) {
        return found ? unchanged(caret) : missed(caret);
    }
    return replace(caret, std::move(content), std::move(name));
}

// What a rest keeps of `effects`: a hairpin, a fermata, a slur, an octave line
// and the pedal going on over it (ADR-0078, ADR-0085, ADR-0086, ADR-0089,
// ADR-0092).
BeatEffects restEffects(const BeatEffects& effects) {
    return BeatEffects{.hairpin = effects.hairpin,
                       .fermata = effects.fermata,
                       .slur = effects.slur,
                       .ottava = effects.ottava,
                       .pedal = effects.pedal};
}

} // namespace

Entry setBend(const Song& song, const Caret& at, const BendCurve& curve) {
    return changeEffects(song, at, "Change bend",
                         [&curve](Note& note) { note.effects.bend = curve; });
}

BendCurve bendAtCaret(const Song& song, const Caret& at) {
    return noteEffectsAt(song, at).bend;
}

NoteEffects noteEffectsAt(const Song& song, const Caret& at) {
    const Caret caret = clampCaret(song, at);
    if (onFreeSlot(song, caret)) {
        return {};
    }
    const Staff& staff = song.track(caret.track).staff(caret.staff);
    for (const Note& note : voiceAt(song, caret).beats[caret.beat].notes) {
        if (isEffectTarget(note, staff, caret.string)) {
            return note.effects;
        }
    }
    return {};
}

Entry setSlides(const Song& song, const Caret& at, SlideIn in, SlideOut out) {
    return changeEffects(song, at, "Change slide", [in, out](Note& note) {
        note.effects.slideIn = in;
        note.effects.slideOut = out;
    });
}

Entry setSlideIn(const Song& song, const Caret& at, SlideIn in) {
    return changeEffects(song, at, "Change slide", [in](Note& note) { note.effects.slideIn = in; });
}

Entry setSlideOut(const Song& song, const Caret& at, SlideOut out) {
    return changeEffects(song, at, "Change slide",
                         [out](Note& note) { note.effects.slideOut = out; });
}

Entry setVibrato(const Song& song, const Caret& at, Vibrato vibrato) {
    return changeEffects(song, at, "Change vibrato",
                         [vibrato](Note& note) { note.effects.vibrato = vibrato; });
}

Entry setAccent(const Song& song, const Caret& at, Accent accent) {
    return changeEffects(song, at, "Change accent",
                         [accent](Note& note) { note.effects.accent = accent; });
}

Entry setTrill(const Song& song, const Caret& at, Trill trill) {
    if (std::abs(trill.semitones) > Trill::kMaxSemitones) {
        return refuse(clampCaret(song, at), Refusal::TrillTooWide);
    }
    return changeEffects(song, at, "Change trill",
                         [trill](Note& note) { note.effects.trill = trill; });
}

Entry setTrillToNextStep(const Song& song, const Caret& at, NoteValue speed) {
    const Caret caret = clampCaret(song, at);
    const KeySignature& key = song.measureHeader(caret.measure).keySignature;
    return changeEffects(song, caret, "Change trill", [&key, speed](Note& note) {
        note.effects.trill =
            Trill{.semitones = static_cast<std::int8_t>(semitonesToNextStep(note.pitch, key)),
                  .speed = speed};
    });
}

Entry setOrnament(const Song& song, const Caret& at, Ornament ornament) {
    return changeEffects(song, at, "Change ornament",
                         [ornament](Note& note) { note.effects.ornament = ornament; });
}

Entry setFingering(const Song& song, const Caret& at, std::span<const Finger> fingers) {
    const Caret caret = clampCaret(song, at);
    if (onFreeSlot(song, caret)) {
        return missed(caret);
    }
    const Staff& staff = song.track(caret.track).staff(caret.staff);
    Measure content = measureAt(song, caret);
    std::vector<Note*> targets;
    for (Note& note : content.voices.at(caret.voice).beats[caret.beat].notes) {
        if (isEffectTarget(note, staff, caret.string)) {
            targets.push_back(&note);
        }
    }
    if (fingers.empty() || (fingers.size() != 1 && fingers.size() != targets.size())) {
        throw std::invalid_argument("setFingering: one finger for each note, or one for all");
    }
    std::ranges::stable_sort(targets, {},
                             [](const Note* note) { return note->pitch.midiNumber(); });
    bool changed = false;
    for (std::size_t i = 0; i < targets.size(); ++i) {
        const Finger finger = fingers[fingers.size() == 1 ? 0 : i];
        changed = changed || targets[i]->effects.fingering != finger;
        targets[i]->effects.fingering = finger;
    }
    if (!changed) {
        return targets.empty() ? missed(caret) : unchanged(caret);
    }
    return replace(caret, std::move(content), "Change fingering");
}

Entry setPluck(const Song& song, const Caret& at, Finger finger) {
    const Caret caret = clampCaret(song, at);
    if (!song.track(caret.track).staff(caret.staff).isFretted()) {
        return refuse(caret, Refusal::NeedsStrings);
    }
    return changeEffects(song, caret, "Change plucking finger",
                         [finger](Note& note) { note.effects.pluck = finger; });
}

Entry setHarmonic(const Song& song, const Caret& at, HarmonicKind kind) {
    constexpr std::int16_t kOctave = 120; // tenths of a fret above the fretted note
    constexpr int kTenths = 10;
    const Caret caret = clampCaret(song, at);
    const Staff& staff = song.track(caret.track).staff(caret.staff);
    if (kind != HarmonicKind::None && !staff.isFretted()) {
        return refuse(caret, Refusal::NeedsStrings);
    }
    const auto fretOf = [](const Note& note) {
        return note.position ? note.position->fret : -1;
    };
    if (kind == HarmonicKind::Natural && !onFreeSlot(song, caret)) {
        for (const Note& note : voiceAt(song, caret).beats[caret.beat].notes) {
            if (isEffectTarget(note, staff, caret.string) &&
                !naturalHarmonicSemitones(fretOf(note))) {
                return refuse(caret, Refusal::NoNaturalHarmonic);
            }
        }
    }
    return changeEffects(song, caret, "Change harmonic", [kind, &fretOf](Note& note) {
        Harmonic harmonic{.kind = kind,
                          .fretTenths =
                              static_cast<std::int16_t>(kind == HarmonicKind::None ? 0 : kOctave)};
        if (kind == HarmonicKind::Natural) {
            harmonic.fretTenths = static_cast<std::int16_t>(fretOf(note) * kTenths);
        }
        note.effects.harmonic = harmonic;
    });
}

Entry setBeatEffects(const Song& song, const Caret& at, const BeatEffects& effects) {
    const Caret caret = clampCaret(song, at);
    if (onFreeSlot(song, caret)) {
        return missed(caret);
    }
    Measure content = measureAt(song, caret);
    Beat& beat = content.voices.at(caret.voice).beats[caret.beat];
    const bool rest = beat.notes.empty();
    BeatEffects changed = effects;
    if (rest) {
        // A rest keeps only what restEffects() does, its other effects as they
        // were.
        const BeatEffects kept = restEffects(effects);
        changed = beat.effects;
        changed.hairpin = kept.hairpin;
        changed.fermata = kept.fermata;
        changed.slur = kept.slur;
        changed.ottava = kept.ottava;
        changed.pedal = kept.pedal;
    }
    if (beat.effects == changed) {
        return rest && restEffects(effects) != effects ? missed(caret) : unchanged(caret);
    }
    beat.effects = changed;
    return replace(caret, std::move(content), "Change beat effects");
}

BeatEffects beatEffectsAt(const Song& song, const Caret& at) {
    const Caret caret = clampCaret(song, at);
    if (onFreeSlot(song, caret)) {
        return {};
    }
    const Beat& beat = voiceAt(song, caret).beats[caret.beat];
    return beat.notes.empty() ? restEffects(beat.effects) : beat.effects;
}

Entry addGraceNote(const Song& song, const Caret& at, int semitones, Duration duration,
                   bool onBeat) {
    const Caret caret = clampCaret(song, at);
    if (onFreeSlot(song, caret)) {
        return missed(caret);
    }
    const Staff& staff = song.track(caret.track).staff(caret.staff);
    const KeySignature& key = song.measureHeader(caret.measure).keySignature;
    Measure content = measureAt(song, caret);
    Beat& beat = content.voices.at(caret.voice).beats[caret.beat];
    const auto target = std::ranges::find_if(
        beat.notes, [&](const Note& note) { return isEffectTarget(note, staff, caret.string); });
    if (target == beat.notes.end()) {
        return missed(caret);
    }
    Note grace;
    if (isDrumStaff(staff)) {
        grace.pitch = target->pitch; // a flam
        grace.effects.dynamic = target->effects.dynamic;
    } else if (staff.isFretted()) {
        const int fret = target->position->fret + semitones;
        if (fret < 0 || staff.capo() + fret > Tuning::kMaxFret) {
            return refuse(caret, Refusal::OffTheNeck);
        }
        grace = staff.frettedNoteAt(caret.measure, caret.string, fret);
        grace.pitch = key.spell(grace.pitch.midiNumber());
        grace.effects.dynamic = target->effects.dynamic;
    } else {
        const Note& top = highest(beat.notes);
        const int midi = top.pitch.midiNumber() + semitones;
        if (!isMidi(midi)) {
            return refuse(caret, Refusal::OutOfRange);
        }
        grace.pitch = key.spell(midi);
        grace.effects.dynamic = top.effects.dynamic;
    }
    beat.graces.push_back(
        Grace{.duration = duration, .notes = {std::move(grace)}, .onBeat = onBeat});
    return replace(caret, std::move(content), "Add grace note");
}

Entry removeGraceNotes(const Song& song, const Caret& at) {
    const Caret caret = clampCaret(song, at);
    if (onFreeSlot(song, caret)) {
        return unchanged(caret);
    }
    Measure content = measureAt(song, caret);
    Beat& beat = content.voices.at(caret.voice).beats[caret.beat];
    if (beat.graces.empty()) {
        return unchanged(caret);
    }
    beat.graces.clear();
    return replace(caret, std::move(content), "Remove grace notes");
}

std::size_t graceNotesAt(const Song& song, const Caret& at) {
    const Caret caret = clampCaret(song, at);
    return onFreeSlot(song, caret) ? 0 : voiceAt(song, caret).beats[caret.beat].graces.size();
}

namespace {

// The diagram the frets of `beat` make on `staff` (ADR-0080): none unless two
// or more of its notes have a fret.
std::optional<ChordDiagram> diagramOf(const Staff& staff, const Beat& beat) {
    if (!staff.isFretted() || isDrumStaff(staff)) {
        return std::nullopt;
    }
    const int strings = staff.tuning()->stringCount();
    std::vector<std::int8_t> frets(static_cast<std::size_t>(strings), ChordDiagram::kMuted);
    int fretted = 0;
    for (const Note& note : beat.notes) {
        if (!note.position || note.position->string < 1 || note.position->string > strings) {
            continue;
        }
        frets[static_cast<std::size_t>(note.position->string - 1)] = note.position->fret;
        ++fretted;
    }
    if (fretted < 2) {
        return std::nullopt;
    }
    return ChordDiagram::ofFrets(std::move(frets));
}

std::string_view trimmed(std::string_view text) {
    const auto space = [](char c) {
        return c == ' ' || c == '\t' || c == '\n' || c == '\r';
    };
    while (!text.empty() && space(text.front())) {
        text.remove_prefix(1);
    }
    while (!text.empty() && space(text.back())) {
        text.remove_suffix(1);
    }
    return text;
}

} // namespace

Entry setChordSymbol(const Song& song, const Caret& at, std::string_view name) {
    const Caret caret = clampCaret(song, at);
    if (onFreeSlot(song, caret)) {
        return unchanged(caret);
    }
    name = trimmed(name);
    Measure content = measureAt(song, caret);
    Beat& beat = content.voices.at(caret.voice).beats[caret.beat];
    if (name.empty()) {
        if (!beat.chord) {
            return unchanged(caret);
        }
        beat.chord.reset();
        return replace(caret, std::move(content), "Remove chord symbol");
    }
    std::optional<ChordDiagram> diagram =
        diagramOf(song.track(caret.track).staff(caret.staff), beat);
    if (!diagram && beat.chord) {
        diagram = beat.chord->diagram;
    }
    SharedOptional symbol(ChordSymbol{.name = std::string(name), .diagram = std::move(diagram)});
    if (beat.chord == symbol) {
        return unchanged(caret);
    }
    beat.chord = std::move(symbol);
    return replace(caret, std::move(content), "Set chord symbol");
}

std::string chordNameAt(const Song& song, const Caret& at) {
    const Caret caret = clampCaret(song, at);
    if (onFreeSlot(song, caret)) {
        return {};
    }
    const Beat& beat = voiceAt(song, caret).beats[caret.beat];
    return beat.chord ? beat.chord->name : std::string();
}

Entry setBeatText(const Song& song, const Caret& at, std::string_view text) {
    const Caret caret = clampCaret(song, at);
    if (onFreeSlot(song, caret)) {
        return unchanged(caret);
    }
    text = trimmed(text);
    Measure content = measureAt(song, caret);
    Beat& beat = content.voices.at(caret.voice).beats[caret.beat];
    if (text.empty()) {
        if (!beat.text) {
            return unchanged(caret);
        }
        beat.text.reset();
        return replace(caret, std::move(content), "Remove beat text");
    }
    if (beat.text && *beat.text == text) {
        return unchanged(caret);
    }
    beat.text = SharedOptional(std::string(text));
    return replace(caret, std::move(content), "Set beat text");
}

Entry setRoom(const Song& song, const Caret& at, int quarters) {
    if (quarters < Beat::kMinRoom || quarters > Beat::kMaxRoom) {
        throw std::out_of_range(
            std::format("setRoom: room from {} to {} quarter staff spaces, not {}", Beat::kMinRoom,
                        Beat::kMaxRoom, quarters));
    }
    const Caret caret = clampCaret(song, at);
    if (onFreeSlot(song, caret) || roomAt(song, caret) == quarters) {
        return unchanged(caret);
    }
    Measure content = measureAt(song, caret);
    content.voices.at(caret.voice).beats[caret.beat].room = static_cast<std::int8_t>(quarters);
    return replace(caret, std::move(content), quarters == 0 ? "Remove room" : "Set room");
}

int roomAt(const Song& song, const Caret& at) {
    const Caret caret = clampCaret(song, at);
    if (onFreeSlot(song, caret)) {
        return 0;
    }
    return voiceAt(song, caret).beats[caret.beat].room;
}

namespace {

// A beat of the column a caret is in, and its room.
struct ColumnBeat {
    std::size_t track = 0;
    std::size_t staff = 0;
    std::size_t voice = 0;
    std::size_t beat = 0;
    int room = 0;
};

// The beats of the column starting `start` into the caret's measure among the
// staves of `tracks`, the caret's staff first, then the staves of `tracks` in
// order, voices in order in each.
std::vector<ColumnBeat> columnBeats(const Song& song, const Caret& caret, const Fraction& start,
                                    std::span<const std::size_t> tracks) {
    for (const std::size_t track : tracks) {
        if (track >= song.trackCount()) {
            throw std::out_of_range(std::format("column room: no track {}", track));
        }
    }
    std::vector<ColumnBeat> column;
    const auto search = [&](std::size_t track, std::size_t staff) {
        const Measure& measure = song.track(track).staff(staff).measure(caret.measure);
        for (std::size_t v = 0; v < measure.voices.size(); ++v) {
            const std::vector<Beat>& beats = measure.voices[v].beats;
            Fraction at;
            for (std::size_t b = 0; b < beats.size() && at <= start; ++b) {
                if (at == start) {
                    column.push_back(ColumnBeat{.track = track,
                                                .staff = staff,
                                                .voice = v,
                                                .beat = b,
                                                .room = beats[b].room});
                    break;
                }
                at += beats[b].duration.length();
            }
        }
    };
    search(caret.track, caret.staff);
    for (const std::size_t track : tracks) {
        for (std::size_t staff = 0; staff < song.track(track).staffCount(); ++staff) {
            if (track != caret.track || staff != caret.staff) {
                search(track, staff);
            }
        }
    }
    return column;
}

} // namespace

Entry setColumnRoom(const Song& song, const Caret& at, std::span<const std::size_t> tracks,
                    int quarters) {
    const Caret caret = clampCaret(song, at);
    return setColumnRoom(song, caret, caretStart(song, caret), tracks, quarters);
}

Entry setColumnRoom(const Song& song, const Caret& at, const Fraction& start,
                    std::span<const std::size_t> tracks, int quarters) {
    if (quarters < Beat::kMinRoom || quarters > Beat::kMaxRoom) {
        throw std::out_of_range(
            std::format("setColumnRoom: room from {} to {} quarter staff spaces, not {}",
                        Beat::kMinRoom, Beat::kMaxRoom, quarters));
    }
    const Caret caret = clampCaret(song, at);
    const std::vector<ColumnBeat> column = columnBeats(song, caret, start, tracks);
    if (column.empty()) {
        return unchanged(caret);
    }
    // The caret's beat holds it when it starts the column.
    ColumnBeat chosen = column.front();
    if (!onFreeSlot(song, caret) && caretStart(song, caret) == start) {
        chosen = ColumnBeat{
            .track = caret.track, .staff = caret.staff, .voice = caret.voice, .beat = caret.beat};
    }
    const auto wanted = [&](const ColumnBeat& beat) {
        const bool isChosen = beat.track == chosen.track && beat.staff == chosen.staff &&
                              beat.voice == chosen.voice && beat.beat == chosen.beat;
        return isChosen ? quarters : 0;
    };
    // A measure for each staff whose beats change, in the column's order.
    std::vector<std::unique_ptr<Command>> commands;
    const std::string name = quarters == 0 ? "Remove room" : "Set room";
    for (std::size_t i = 0; i < column.size(); ++i) {
        const ColumnBeat& first = column[i];
        const bool seen = std::ranges::any_of(std::span(column).first(i), [&](const ColumnBeat& b) {
            return b.track == first.track && b.staff == first.staff;
        });
        if (seen) {
            continue;
        }
        std::optional<Measure> content;
        for (std::size_t j = i; j < column.size(); ++j) {
            const ColumnBeat& beat = column[j];
            if (beat.track != first.track || beat.staff != first.staff ||
                beat.room == wanted(beat)) {
                continue;
            }
            if (!content) {
                content = song.track(beat.track).staff(beat.staff).measure(caret.measure);
            }
            content->voices[beat.voice].beats[beat.beat].room =
                static_cast<std::int8_t>(wanted(beat));
        }
        if (content) {
            commands.push_back(std::make_unique<ReplaceMeasure>(
                first.track, first.staff, caret.measure, std::move(*content), name));
        }
    }
    if (commands.empty()) {
        return unchanged(caret);
    }
    if (commands.size() == 1) {
        return Entry{.command = std::move(commands.front()), .caret = caret};
    }
    return Entry{.command = std::make_unique<CommandGroup>(name, std::move(commands)),
                 .caret = caret};
}

int columnRoomAt(const Song& song, const Caret& at, std::span<const std::size_t> tracks) {
    const Caret caret = clampCaret(song, at);
    return columnRoomAt(song, caret, caretStart(song, caret), tracks);
}

int columnRoomAt(const Song& song, const Caret& at, const Fraction& start,
                 std::span<const std::size_t> tracks) {
    const Caret caret = clampCaret(song, at);
    int most = 0;
    int least = 0;
    for (const ColumnBeat& beat : columnBeats(song, caret, start, tracks)) {
        most = std::max(most, beat.room);
        least = std::min(least, beat.room);
    }
    return most > 0 ? most : least;
}

Entry setClef(const Song& song, const Caret& at, Clef clef) {
    if (clef == Clef::Percussion) {
        throw std::invalid_argument("a staff changes to a pitched clef only");
    }
    const Caret caret = clampCaret(song, at);
    const Staff& staff = song.track(caret.track).staff(caret.staff);
    if (isDrumStaff(staff)) {
        return unchanged(caret);
    }
    // The staff's octave stays (ADR-0008): a guitar reads the treble clef an
    // octave down whatever its clef.
    const bool octave = staff.clef() == Clef::Treble8vb || staff.clef() == Clef::Bass8vb;
    if (clef == Clef::Treble || clef == Clef::Treble8vb) {
        clef = octave ? Clef::Treble8vb : Clef::Treble;
    } else if (clef == Clef::Bass || clef == Clef::Bass8vb) {
        clef = octave ? Clef::Bass8vb : Clef::Bass;
    }
    const Clef before = caret.measure == 0 ? staff.clef() : staff.clefAt(caret.measure - 1);
    const std::optional<Clef> wanted = clef == before ? std::nullopt : std::optional(clef);
    Measure content = measureAt(song, caret);
    if (content.clef == wanted) {
        return unchanged(caret);
    }
    content.clef = wanted;
    return replace(caret, std::move(content), "Change clef");
}

namespace {

/// The other measure of the two-measure repeat measure m is part of, if any.
std::optional<std::size_t> repeatPartner(const Staff& staff, std::size_t m) {
    const MeasureRepeat repeat = staff.measure(m).repeat;
    if (repeat == MeasureRepeat::TwoFirst && m + 1 < staff.measureCount() &&
        staff.measure(m + 1).repeat == MeasureRepeat::TwoSecond) {
        return m + 1;
    }
    if (repeat == MeasureRepeat::TwoSecond && m > 0 &&
        staff.measure(m - 1).repeat == MeasureRepeat::TwoFirst) {
        return m - 1;
    }
    return std::nullopt;
}

/// Measure m without its sign, holding the music the sign played. Under
/// another tuning than that music's (ADR-0201) its notes find strings again;
/// std::invalid_argument when one finds none.
Measure writtenOut(const Song& song, const Staff& staff, std::size_t m) {
    Measure content = staff.measure(m);
    const std::size_t source = repeatSource(song, staff, m);
    content.voices = staff.measure(source).voices;
    content.repeat = MeasureRepeat::None;
    if (const Tuning* tuning = staff.tuningAt(m);
        tuning != nullptr && *tuning != *staff.tuningAt(source)) {
        placeWrittenFrets(content, *tuning, staff.capo(), m);
    }
    return content;
}

} // namespace

Entry setMeasureRepeat(const Song& song, const Caret& at, std::size_t measures) {
    if (measures > 2) {
        throw std::invalid_argument("a measure repeat repeats one or two measures");
    }
    Caret caret = clampCaret(song, at);
    caret.beat = 0;
    const Staff& staff = song.track(caret.track).staff(caret.staff);
    const std::size_t m = caret.measure;
    std::vector<std::size_t> writeOut; // measures whose sign goes, music written out
    std::string name;
    if (measures == 0) {
        if (staff.measure(m).repeat == MeasureRepeat::None) {
            return unchanged(caret);
        }
        name = "Write out measure repeat";
        writeOut.push_back(m);
        if (const std::optional<std::size_t> partner = repeatPartner(staff, m)) {
            writeOut.push_back(*partner);
        }
    } else {
        if (m < measures || m + measures > staff.measureCount()) {
            return unchanged(caret);
        }
        const auto length = [&song](std::size_t measure) {
            return song.measureHeader(measure).timeSignature.measureLength();
        };
        bool there = true;
        for (std::size_t i = 0; i < measures; ++i) {
            if (length(m + i) != length(m + i - measures)) {
                return unchanged(caret);
            }
            const Measure& measure = staff.measure(m + i);
            there = there && measure.isEmpty() && measure.repeat == repeatKind(measures, i);
            if (const std::optional<std::size_t> partner = repeatPartner(staff, m + i);
                partner && (*partner < m || *partner >= m + measures)) {
                writeOut.push_back(*partner);
            }
        }
        if (there) {
            return unchanged(caret);
        }
        name = measures == 1 ? "Repeat measure" : "Repeat two measures";
    }
    std::vector<std::unique_ptr<Command>> commands;
    for (const std::size_t measure : writeOut) {
        Measure content;
        try {
            content = writtenOut(song, staff, measure);
        } catch (const std::invalid_argument&) {
            return refuse(caret, Refusal::NoString);
        }
        commands.push_back(std::make_unique<ReplaceMeasure>(caret.track, caret.staff, measure,
                                                            std::move(content), name));
    }
    for (std::size_t i = 0; i < measures; ++i) {
        Measure content = staff.measure(m + i);
        content.voices = {};
        content.repeat = repeatKind(measures, i);
        commands.push_back(std::make_unique<ReplaceMeasure>(caret.track, caret.staff, m + i,
                                                            std::move(content), name));
    }
    if (commands.size() == 1) {
        return Entry{.command = std::move(commands.front()), .caret = caret};
    }
    return Entry{.command = std::make_unique<CommandGroup>(name, std::move(commands)),
                 .caret = caret};
}

std::size_t measureRepeatAt(const Song& song, const Caret& at) {
    const Caret caret = clampCaret(song, at);
    switch (song.track(caret.track).staff(caret.staff).measure(caret.measure).repeat) {
    case MeasureRepeat::None:
        return 0;
    case MeasureRepeat::One:
        return 1;
    case MeasureRepeat::TwoFirst:
    case MeasureRepeat::TwoSecond:
        return 2;
    }
    return 0;
}

std::string beatTextAt(const Song& song, const Caret& at) {
    const Caret caret = clampCaret(song, at);
    if (onFreeSlot(song, caret)) {
        return {};
    }
    const Beat& beat = voiceAt(song, caret).beats[caret.beat];
    return beat.text ? *beat.text : std::string();
}

VerseText verseAt(const Song& song, const Caret& at, std::size_t verse) {
    const Caret caret = clampCaret(song, at);
    return verseText(song.track(caret.track).staff(caret.staff), verse);
}

VerseEntry setVerse(const Song& song, const Caret& at, std::size_t verse, std::size_t first,
                    std::string_view text) {
    const Caret caret = clampCaret(song, at);
    if (first >= song.measureCount()) {
        throw std::out_of_range("setVerse: no such measure");
    }
    const Staff& staff = song.track(caret.track).staff(caret.staff);
    // Measures are shared between copies (ADR-0051): the copy writes only
    // those the verse changes.
    Staff typed = staff;
    placeVerse(typed, verse, 0, "");
    const std::size_t leftover = placeVerse(typed, verse, first, text);
    bool sung = false;
    std::vector<std::unique_ptr<Command>> steps;
    for (std::size_t m = 0; m < staff.measureCount(); ++m) {
        const Measure& now = std::as_const(typed).measure(m);
        sung = sung || std::ranges::any_of(now.voices[0].beats, [verse](const Beat& beat) {
                   return beat.lyrics && verse < beat.lyrics->size() &&
                          !(*beat.lyrics)[verse].text.empty();
               });
        if (now != staff.measure(m)) {
            steps.push_back(
                std::make_unique<ReplaceMeasure>(caret.track, caret.staff, m, now, "Set lyrics"));
        }
    }
    if (steps.empty()) {
        return {.entry = unchanged(caret), .leftover = leftover};
    }
    return {.entry = Entry{.command = std::make_unique<CommandGroup>(
                               sung ? "Set lyrics" : "Remove lyrics", std::move(steps)),
                           .caret = caret},
            .leftover = leftover};
}

Dynamic dynamicAt(const Song& song, const Caret& at) {
    const Caret caret = clampCaret(song, at);
    const Staff& staff = song.track(caret.track).staff(caret.staff);
    const Fraction until = caretStart(song, caret);
    for (std::size_t m = caret.measure + 1; m-- > 0;) {
        std::optional<Fraction> latest;
        std::optional<Dynamic> loudest;
        for (const Voice& voice : staff.measure(m).voices) {
            Fraction start;
            for (const Beat& beat : voice.beats) {
                if (m == caret.measure && until < start) {
                    break;
                }
                if (const std::optional<Dynamic> struck = struckDynamic(beat.notes)) {
                    if (!latest || *latest < start) {
                        latest = start;
                        loudest = struck;
                    } else if (*latest == start && *struck > *loudest) {
                        loudest = struck;
                    }
                }
                start += beat.duration.length();
            }
        }
        if (loudest) {
            return *loudest;
        }
    }
    return Dynamic::MF;
}

Entry setDynamic(const Song& song, const Caret& at, Dynamic dynamic) {
    const Caret caret = clampCaret(song, at);
    const Staff& staff = song.track(caret.track).staff(caret.staff);
    const Fraction from = caretStart(song, caret);

    // The passage ends at the first start whose struck notes leave its dynamic.
    std::optional<Dynamic> passage;
    std::size_t endMeasure = staff.measureCount();
    Fraction endStart;
    for (std::size_t m = caret.measure;
         m < staff.measureCount() && endMeasure == staff.measureCount(); ++m) {
        for (const auto& [start, loudest] :
             struckStarts(staff, m, m == caret.measure ? from : Fraction{})) {
            if (!passage) {
                passage = loudest;
            } else if (loudest != *passage) {
                endMeasure = m;
                endStart = start;
                break;
            }
        }
    }
    if (!passage) {
        return missed(caret); // no note from the caret on
    }
    const auto inPassage = [&](std::size_t m, const Fraction& start) {
        if (m == caret.measure && start < from) {
            return false;
        }
        return m < endMeasure || (m == endMeasure && start < endStart);
    };

    // Struck notes in the passage change; tied notes follow the note they
    // continue, the same pitch in the voice's beat before.
    std::array<std::vector<int>, Measure::kMaxVoices> changed{}; // per voice: MIDI numbers
    std::vector<std::unique_ptr<Command>> commands;
    for (std::size_t m = caret.measure; m < staff.measureCount(); ++m) {
        if (m > endMeasure && std::ranges::all_of(changed, &std::vector<int>::empty)) {
            break;
        }
        Measure content = staff.measure(m);
        for (std::size_t v = 0; v < Measure::kMaxVoices; ++v) {
            Fraction start;
            for (Beat& beat : content.voices[v].beats) {
                std::vector<int> next;
                const bool inside = inPassage(m, start);
                for (Note& note : beat.notes) {
                    const int midi = note.pitch.midiNumber();
                    const bool tied = note.effects.tiedFromPrevious;
                    if (tied ? std::ranges::find(changed[v], midi) != changed[v].end() : inside) {
                        note.effects.dynamic = dynamic;
                        next.push_back(midi);
                    }
                }
                changed[v] = std::move(next);
                start += beat.duration.length();
            }
        }
        if (content != staff.measure(m)) {
            commands.push_back(std::make_unique<ReplaceMeasure>(
                caret.track, caret.staff, m, std::move(content), "Change dynamic"));
        }
    }
    if (commands.empty()) {
        return unchanged(caret);
    }
    if (commands.size() == 1) {
        return Entry{.command = std::move(commands.front()), .caret = caret};
    }
    return Entry{.command = std::make_unique<CommandGroup>("Change dynamic", std::move(commands)),
                 .caret = caret};
}

namespace {

struct TiedNoteItem {
    std::size_t measure = 0;
    std::size_t beat = 0;
    std::size_t note = 0;
    bool isAttack = false;
};

bool sameTiedIdentity(const Note& cand, const Note& ref, bool fretted) {
    if (cand.pitch.midiNumber() != ref.pitch.midiNumber()) {
        return false;
    }
    if (fretted) {
        return cand.position && ref.position && cand.position->string == ref.position->string;
    }
    return !cand.position && !ref.position;
}

bool voiceMeetsBarline(const Song& song, const Staff& staff, std::size_t measure,
                       std::size_t voice) {
    const Voice& v = staff.measure(measure).voices.at(voice);
    return !v.isEmpty() && v.length() == song.measureHeader(measure).timeSignature.measureLength();
}

std::vector<std::size_t> effectTargetNotes(const Song& song, const Caret& caret) {
    if (onFreeSlot(song, caret)) {
        return {};
    }
    const Staff& staff = song.track(caret.track).staff(caret.staff);
    const std::vector<Note>& notes = voiceAt(song, caret).beats[caret.beat].notes;
    std::vector<std::size_t> targets;
    for (std::size_t n = 0; n < notes.size(); ++n) {
        if (isEffectTarget(notes[n], staff, caret.string)) {
            targets.push_back(n);
        }
    }
    return targets;
}

TiedNoteItem findTiedChainHead(const Song& song, const Caret& caret, std::size_t targetNote) {
    const Staff& staff = song.track(caret.track).staff(caret.staff);
    const bool fretted = staff.isFretted();
    TiedNoteItem head{
        .measure = caret.measure, .beat = caret.beat, .note = targetNote, .isAttack = true};
    for (;;) {
        const Note& cur =
            staff.measure(head.measure).voices.at(caret.voice).beats[head.beat].notes[head.note];
        if (!cur.effects.tiedFromPrevious) {
            break;
        }
        std::size_t pm = head.measure;
        std::size_t pb = 0;
        if (head.beat > 0) {
            pb = head.beat - 1;
        } else if (pm > 0 && voiceMeetsBarline(song, staff, pm - 1, caret.voice)) {
            --pm;
            pb = staff.measure(pm).voices.at(caret.voice).beats.size() - 1;
        } else {
            break;
        }
        const auto& prevNotes = staff.measure(pm).voices.at(caret.voice).beats[pb].notes;
        bool matched = false;
        for (std::size_t ni = 0; ni < prevNotes.size(); ++ni) {
            if (sameTiedIdentity(prevNotes[ni], cur, fretted)) {
                head.measure = pm;
                head.beat = pb;
                head.note = ni;
                matched = true;
                break;
            }
        }
        if (!matched) {
            break;
        }
    }
    return head;
}

std::vector<TiedNoteItem> collectTiedChains(const Song& song, const Caret& caret,
                                            const std::vector<std::size_t>& targets) {
    const Staff& staff = song.track(caret.track).staff(caret.staff);
    const bool fretted = staff.isFretted();
    std::vector<TiedNoteItem> allNotes;
    for (const std::size_t origin : targets) {
        const TiedNoteItem head = findTiedChainHead(song, caret, origin);
        allNotes.push_back(head);
        for (TiedNoteItem curAt = head;;) {
            const Note& cur = staff.measure(curAt.measure)
                                  .voices.at(caret.voice)
                                  .beats[curAt.beat]
                                  .notes[curAt.note];
            const auto& curBeats = staff.measure(curAt.measure).voices.at(caret.voice).beats;
            std::size_t nm = curAt.measure;
            std::size_t nb = 0;
            if (curAt.beat + 1 < curBeats.size()) {
                nb = curAt.beat + 1;
            } else if (nm + 1 < staff.measureCount() &&
                       voiceMeetsBarline(song, staff, nm, caret.voice) &&
                       !staff.measure(nm + 1).voices.at(caret.voice).beats.empty()) {
                ++nm;
                nb = 0;
            } else {
                break;
            }
            const auto& nextNotes = staff.measure(nm).voices.at(caret.voice).beats[nb].notes;
            bool matched = false;
            for (std::size_t ni = 0; ni < nextNotes.size(); ++ni) {
                const Note& cand = nextNotes[ni];
                if (cand.effects.tiedFromPrevious && sameTiedIdentity(cand, cur, fretted)) {
                    curAt = {.measure = nm, .beat = nb, .note = ni, .isAttack = false};
                    allNotes.push_back(curAt);
                    matched = true;
                    break;
                }
            }
            if (!matched) {
                break;
            }
        }
    }
    std::ranges::sort(allNotes, [](const TiedNoteItem& a, const TiedNoteItem& b) {
        return std::tie(a.measure, a.beat, a.note, b.isAttack) <
               std::tie(b.measure, b.beat, b.note, a.isAttack);
    });
    const auto dup =
        std::ranges::unique(allNotes, [](const TiedNoteItem& a, const TiedNoteItem& b) {
            return std::tie(a.measure, a.beat, a.note) == std::tie(b.measure, b.beat, b.note);
        });
    allNotes.erase(dup.begin(), dup.end());
    return allNotes;
}

template <typename Differs, typename Apply>
Entry editTiedChains(const Song& song, const Caret& at, std::string_view undoName, Differs differs,
                     Apply apply) {
    const Caret caret = clampCaret(song, at);
    const std::vector<std::size_t> targets = effectTargetNotes(song, caret);
    if (targets.empty()) {
        return missed(caret);
    }
    const Staff& staff = song.track(caret.track).staff(caret.staff);
    const std::vector<TiedNoteItem> allNotes = collectTiedChains(song, caret, targets);

    std::vector<std::unique_ptr<Command>> commands;
    for (std::size_t i = 0; i < allNotes.size();) {
        const std::size_t m = allNotes[i].measure;
        std::size_t end = i;
        bool measureChanged = false;
        while (end < allNotes.size() && allNotes[end].measure == m) {
            const TiedNoteItem& item = allNotes[end];
            const Note& orig =
                staff.measure(m).voices.at(caret.voice).beats[item.beat].notes[item.note];
            if (differs(orig, item.isAttack)) {
                measureChanged = true;
            }
            ++end;
        }
        if (measureChanged) {
            Measure content = staff.measure(m);
            for (std::size_t j = i; j < end; ++j) {
                const TiedNoteItem& item = allNotes[j];
                apply(content.voices[caret.voice].beats[item.beat].notes[item.note], item.isAttack);
            }
            commands.push_back(std::make_unique<ReplaceMeasure>(
                caret.track, caret.staff, m, std::move(content), std::string(undoName)));
        }
        i = end;
    }

    if (commands.empty()) {
        return unchanged(caret);
    }
    if (commands.size() == 1) {
        return Entry{.command = std::move(commands.front()), .caret = caret};
    }
    return Entry{.command =
                     std::make_unique<CommandGroup>(std::string(undoName), std::move(commands)),
                 .caret = caret};
}

} // namespace

Entry setNoteVelocity(const Song& song, const Caret& at, NoteVelocity velocity) {
    if (!velocity.isValid()) {
        throw std::invalid_argument("setNoteVelocity: velocity out of range");
    }
    return editTiedChains(
        song, at, "Change note velocity",
        [velocity](const Note& note, bool) { return note.effects.velocity != velocity; },
        [velocity](Note& note, bool) { note.effects.velocity = velocity; });
}

Entry setNoteTiming(const Song& song, const Caret& at, NoteTiming timing) {
    if (!timing.isValid()) {
        throw std::invalid_argument("setNoteTiming: timing out of range");
    }
    return editTiedChains(
        song, at, "Change note timing",
        [timing](const Note& note, bool isAttack) {
            return note.effects.timing != (isAttack ? timing : NoteTiming{});
        },
        [timing](Note& note, bool isAttack) {
            note.effects.timing = isAttack ? timing : NoteTiming{};
        });
}

NoteTiming noteTimingAt(const Song& song, const Caret& at) {
    const Caret caret = clampCaret(song, at);
    const std::vector<std::size_t> targets = effectTargetNotes(song, caret);
    if (targets.empty()) {
        return {};
    }
    const TiedNoteItem head = findTiedChainHead(song, caret, targets.front());
    return song.track(caret.track)
        .staff(caret.staff)
        .measure(head.measure)
        .voices.at(caret.voice)
        .beats[head.beat]
        .notes[head.note]
        .effects.timing;
}

bool hasEffectAtCaret(const Song& song, const Caret& at, NoteEffect effect) {
    const Caret caret = clampCaret(song, at);
    if (onFreeSlot(song, caret)) {
        return false;
    }
    const Staff& staff = song.track(caret.track).staff(caret.staff);
    bool any = false;
    for (const Note& note : voiceAt(song, caret).beats[caret.beat].notes) {
        if (isEffectTarget(note, staff, caret.string)) {
            if (!hasEffect(note.effects, effect)) {
                return false;
            }
            any = true;
        }
    }
    return any;
}

Entry swapVoices(const Song& song, const Caret& at, std::size_t voiceA, std::size_t voiceB) {
    if (voiceA >= Measure::kMaxVoices || voiceB >= Measure::kMaxVoices) {
        throw std::out_of_range("Voice index out of range");
    }
    const Caret caret = clampCaret(song, at);
    if (voiceA == voiceB) {
        return unchanged(caret);
    }
    Measure content = measureAt(song, caret);
    if (content.voices[voiceA] == content.voices[voiceB]) {
        return unchanged(caret);
    }
    std::swap(content.voices[voiceA], content.voices[voiceB]);
    Caret next = caret;
    if (next.voice == voiceA || next.voice == voiceB) {
        next.beat = std::min(next.beat, content.voices[next.voice].beats.size());
    }
    return replace(next, std::move(content),
                   std::format("Swap voices {} and {}", voiceA + 1, voiceB + 1));
}

Entry moveVoice(const Song& song, const Caret& at, std::size_t fromVoice, std::size_t toVoice) {
    if (fromVoice >= Measure::kMaxVoices || toVoice >= Measure::kMaxVoices) {
        throw std::out_of_range("Voice index out of range");
    }
    const Caret caret = clampCaret(song, at);
    if (fromVoice == toVoice) {
        return unchanged(caret);
    }
    Measure content = measureAt(song, caret);
    if (content.voices[fromVoice].isEmpty()) {
        return unchanged(caret);
    }
    content.voices[toVoice] = std::move(content.voices[fromVoice]);
    content.voices[fromVoice].beats.clear();
    Caret next = caret;
    if (next.voice == fromVoice) {
        next.voice = toVoice;
    } else if (next.voice == toVoice) {
        next.beat = std::min(next.beat, content.voices[toVoice].beats.size());
    }
    return replace(next, std::move(content),
                   std::format("Move voice {} to voice {}", fromVoice + 1, toVoice + 1));
}

Entry clearVoice(const Song& song, const Caret& at) {
    const Caret caret = clampCaret(song, at);
    Measure content = measureAt(song, caret);
    if (content.voices[caret.voice].isEmpty()) {
        return unchanged(caret);
    }
    content.voices[caret.voice].beats.clear();
    Caret next = caret;
    next.beat = 0;
    return replace(next, std::move(content), std::format("Clear voice {}", caret.voice + 1));
}

} // namespace ghostnote::core
