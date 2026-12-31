// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/edit_names.hpp>
#include <ghostnote/core/edit_places.hpp>
#include <ghostnote/core/entry.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/lyrics.hpp>
#include <ghostnote/core/midi.hpp>
#include <ghostnote/core/percussion_edit.hpp>
#include <ghostnote/core/piano_roll.hpp>
#include <ghostnote/core/string_choice.hpp>
#include <ghostnote/core/tie_chain.hpp>
#include <ghostnote/core/transpose.hpp>
#include <ghostnote/core/voice_dynamic.hpp>

#include "beat_parts.hpp"
#include "lost_ties.hpp"
#include "note_edits.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <format>
#include <functional>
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

using detail::floorDiv;
using detail::inverse;
using detail::makeRest;
using detail::refuse;
using detail::restEffects;
using detail::struckDynamic;
using detail::unchanged;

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

/// The measures of the caret's voice an edit changes, each copied from the
/// song the first time a note or a beat of it is asked for.
class EditedMeasures {
public:
    EditedMeasures(const Song& song, const Caret& caret)
        : staff_(&song.track(caret.track).staff(caret.staff)), caret_(caret) {}

    [[nodiscard]] std::vector<Beat>& beats(std::size_t measure) {
        auto found = measures_.find(measure);
        if (found == measures_.end()) {
            found = measures_.emplace(measure, staff_->measure(measure)).first;
        }
        return found->second.voices.at(caret_.voice).beats;
    }

    [[nodiscard]] Note& note(const TiePlace& at) {
        return beats(at.measure).at(at.beat).notes.at(at.note);
    }

    /// The measures that came out different, put back as one undo step named
    /// `name`, with the caret at `caret`.
    [[nodiscard]] Entry entry(const Caret& caret, std::string_view name) && {
        std::vector<std::unique_ptr<Command>> commands;
        for (auto& [measure, content] : measures_) {
            if (content != staff_->measure(measure)) {
                commands.push_back(std::make_unique<ReplaceMeasure>(
                    caret_.track, caret_.staff, measure, std::move(content), std::string(name)));
            }
        }
        return detail::entryOf(std::move(commands), name, caret);
    }

private:
    const Staff* staff_;
    Caret caret_;
    std::map<std::size_t, Measure> measures_;
};

/// Strikes the note tied on to the one at `place`, which the edit takes away
/// or changes: it takes up the sound of the note its chain was struck with, as
/// loud and as the same harmonic. Nothing when the chain ends at `place`.
void handOnTheAttack(EditedMeasures& edited, const TieChains& chains, const TiePlace& place) {
    const std::optional<TiePlace> next = chains.next(place);
    const Note* const head = chains.noteAt(chains.head(place));
    if (!next || head == nullptr) {
        return;
    }
    NoteEffects& effects = edited.note(*next).effects;
    effects.tiedFromPrevious = false;
    effects.dynamic = head->effects.dynamic;
    effects.velocity = head->effects.velocity;
    effects.harmonic = head->effects.harmonic;
}

/// Puts `beat` before the caret's, or in the free slot after the last. What was
/// held into the caret's beat is struck there, unless `beat` goes on in it.
Entry insertBeat(const Song& song, const Caret& caret, Beat beat, std::string_view name) {
    const TieChains chains(song, song.track(caret.track).staff(caret.staff), caret.voice);
    EditedMeasures edited(song, caret);
    std::vector<Beat>& beats = edited.beats(caret.measure);
    if (caret.beat < beats.size()) {
        const std::vector<Note>& held = beats[caret.beat].notes;
        for (std::size_t n = 0; n < held.size(); ++n) {
            const auto before =
                chains.previous({.measure = caret.measure, .beat = caret.beat, .note = n});
            if (before && !tiedNoteIn(beat, held[n])) {
                handOnTheAttack(edited, chains, *before);
            }
        }
    }
    beats.insert(beats.begin() + static_cast<std::ptrdiff_t>(caret.beat), std::move(beat));
    return std::move(edited).entry(caret, name);
}

/// Takes the notes of the caret's beat `goes` names, asked about each as it is
/// in the song, out of it, a rest being left when none stays. A note tied on
/// to one of them is struck.
template <typename Goes>
Entry takeNotesOut(const Song& song, const Caret& caret, const Goes& goes, std::string_view name) {
    const TieChains chains(song, song.track(caret.track).staff(caret.staff), caret.voice);
    EditedMeasures edited(song, caret);
    const std::vector<Note>& notes = voiceAt(song, caret).beats.at(caret.beat).notes;
    std::vector<Note> kept;
    for (std::size_t n = 0; n < notes.size(); ++n) {
        if (goes(notes[n])) {
            handOnTheAttack(edited, chains,
                            {.measure = caret.measure, .beat = caret.beat, .note = n});
        } else {
            kept.push_back(notes[n]);
        }
    }
    if (kept.size() == notes.size()) {
        return unchanged(caret);
    }
    Beat& beat = edited.beats(caret.measure).at(caret.beat);
    beat.notes = std::move(kept);
    if (beat.notes.empty()) {
        makeRest(beat);
    }
    return std::move(edited).entry(caret, name);
}

/// Every note of the chains the notes of the caret's beat `named` names are in,
/// in the order played, each once.
template <typename Named>
std::vector<TiePlace> heldNotes(const Song& song, const Caret& caret, const Named& named) {
    const TieChains chains(song, song.track(caret.track).staff(caret.staff), caret.voice);
    const std::vector<Note>& notes = voiceAt(song, caret).beats.at(caret.beat).notes;
    std::vector<TiePlace> held;
    for (std::size_t n = 0; n < notes.size(); ++n) {
        if (named(notes[n])) {
            const std::vector<TiePlace> chain =
                chains.from(chains.head({.measure = caret.measure, .beat = caret.beat, .note = n}));
            held.insert(held.end(), chain.begin(), chain.end());
        }
    }
    std::ranges::sort(held);
    const auto twice = std::ranges::unique(held);
    held.erase(twice.begin(), twice.end());
    return held;
}

/// Moves the notes at `held`, whole tie chains, by `semitones`: one with a
/// fret along its string, each spelled in the key of its measure and keeping
/// its effects. A natural harmonic is written and heard at the fret it
/// touches, so it follows a new fret and goes where that fret has no node.
Entry shiftHeld(const Song& song, const Caret& caret, const std::vector<TiePlace>& held,
                int semitones, std::string_view name) {
    const Staff& staff = song.track(caret.track).staff(caret.staff);
    EditedMeasures edited(song, caret);
    for (const TiePlace& place : held) {
        Note& note = edited.note(place);
        const KeySignature& key = song.measureHeader(place.measure).keySignature;
        if (!staff.isFretted() || !note.position) {
            const int midi = note.pitch.midiNumber() + semitones;
            if (!isMidi(midi)) {
                return refuse(caret, Refusal::OutOfRange);
            }
            note.pitch = key.spell(midi);
            continue;
        }
        const int fret = note.position->fret + semitones;
        if (fret < 0 || staff.capo() + fret > Tuning::kMaxFret) {
            return refuse(caret, Refusal::OffTheNeck);
        }
        const Note moved = staff.frettedNoteAt(place.measure, note.position->string, fret);
        note.pitch = key.spell(moved.pitch.midiNumber());
        note.position = moved.position;
        if (semitones != 0 && note.effects.harmonic.kind == HarmonicKind::Natural) {
            note.effects.harmonic = harmonicAt(HarmonicKind::Natural, fret).value_or(Harmonic{});
        }
    }
    return std::move(edited).entry(caret, name);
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

/// The loudest struck dynamic at each start of measure m of `staff` with struck
/// notes, over every voice, from `from` on.
std::map<Fraction, Dynamic> struckStarts(const Staff& staff, std::size_t m, const Fraction& from,
                                         std::optional<std::size_t> only) {
    std::map<Fraction, Dynamic> starts;
    const auto& voices = staff.measure(m).voices;
    for (std::size_t v = 0; v < voices.size(); ++v) {
        if (only && *only != v) {
            continue;
        }
        const Voice& voice = voices[v];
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

/// Puts `note` among `notes`: by its string, from the highest one down, or by
/// its pitch, the highest first.
void joinChord(std::vector<Note>& notes, Note note) {
    const auto after = std::ranges::find_if(notes, [&](const Note& existing) {
        return note.position
                   ? existing.position && existing.position->string > note.position->string
                   : existing.pitch.midiNumber() < note.pitch.midiNumber();
    });
    notes.insert(after, std::move(note));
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

// Takes `effect` off a note, in whatever form it has it.
void takeOff(NoteEffects& fx, NoteEffect effect) {
    switch (effect) {
    case NoteEffect::Tie:
        fx.tiedFromPrevious = false;
        break;
    case NoteEffect::Legato:
        fx.legatoFromPrevious = false;
        break;
    case NoteEffect::Slide:
        fx.slideOut = SlideOut::None;
        break;
    case NoteEffect::Bend:
        fx.bend = {};
        break;
    case NoteEffect::Vibrato:
        fx.vibrato = Vibrato::None;
        break;
    case NoteEffect::PalmMute:
        fx.palmMute = false;
        break;
    case NoteEffect::DeadNote:
        fx.deadNote = false;
        break;
    case NoteEffect::LetRing:
        fx.letRing = false;
        break;
    case NoteEffect::Harmonic:
        fx.harmonic = {};
        break;
    case NoteEffect::Ghost:
        fx.ghost = false;
        break;
    case NoteEffect::Accent:
        fx.accent = Accent::None;
        break;
    case NoteEffect::Staccato:
        fx.staccato = false;
        break;
    case NoteEffect::Tenuto:
        fx.tenuto = false;
        break;
    case NoteEffect::Staccatissimo:
        fx.staccatissimo = false;
        break;
    }
}

/// Whether a note of voice `voice` on `string` leads into beat `beat` of
/// measure `measure` or comes before it: what a hammer-on or pull-off there
/// joins.
bool stringPlayedBefore(const Staff& staff, std::size_t voice, std::size_t measure,
                        std::size_t beat, int string) {
    const auto onString = [string](const auto& chord) {
        return std::ranges::any_of(chord.notes,
                                   [string](const Note& note) { return isOnString(note, string); });
    };
    const std::vector<Beat>& own = staff.measure(measure).voices.at(voice).beats;
    if (beat < own.size() && std::ranges::any_of(own[beat].graces, onString)) {
        return true;
    }
    for (std::size_t m = measure + 1; m-- > 0;) {
        const std::vector<Beat>& beats = staff.measure(m).voices.at(voice).beats;
        for (std::size_t b = m == measure ? std::min(beat, beats.size()) : beats.size(); b-- > 0;) {
            if (onString(beats[b]) || std::ranges::any_of(beats[b].graces, onString)) {
                return true;
            }
        }
    }
    return false;
}

/// The note of `previous` that a new tie on `note` continues, `note` taking
/// its pitch: the note on its string, on a fretted staff; elsewhere the one
/// of the same pitch, or the previous beat's sole note for a single pitched note.
const Note* tieTarget(const Beat* previous, const Note& note, bool fretted,
                      bool allowSingleNoteFallback) {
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
    if (const std::optional<std::size_t> same = tiedNoteIn(*previous, note)) {
        return &notes[*same];
    }
    return allowSingleNoteFallback && notes.size() == 1 ? &notes.front() : nullptr;
}

/// Ties each note of the caret's beat it reaches to the beat before, whose
/// pitch it takes. The notes tied on to it are one held note with it, so they
/// take that pitch too, each at the fret its measure's tuning gives it.
Entry tieToBeatBefore(const Song& song, const Caret& caret) {
    const Staff& staff = song.track(caret.track).staff(caret.staff);
    const TieChains chains(song, staff, caret.voice);
    const Beat* const before = chains.beatBefore(caret.measure, caret.beat);
    const std::vector<Note>& notes = voiceAt(song, caret).beats.at(caret.beat).notes;
    const auto reached = [&](const Note& note) {
        return caretReaches(staff, caret.string, note);
    };
    const bool sole = std::ranges::count_if(notes, reached) == 1 && !isDrumStaff(staff);
    EditedMeasures edited(song, caret);
    for (std::size_t n = 0; n < notes.size(); ++n) {
        if (!reached(notes[n])) {
            continue;
        }
        const Note* const from = tieTarget(before, notes[n], staff.isFretted(), sole);
        if (from == nullptr) {
            return refuse(caret, Refusal::NoNoteToTie);
        }
        const TiePlace tied{.measure = caret.measure, .beat = caret.beat, .note = n};
        for (const TiePlace& place : chains.from(tied)) {
            Note& note = edited.note(place);
            const std::optional<FretPosition> was = note.position;
            note.pitch = from->pitch;
            note.position = from->position;
            if (!staff.isFretted()) {
                continue;
            }
            const std::optional<int> fret =
                staff.tuningAt(place.measure)
                    ->fretFor(from->position->string, note.pitch.midiNumber(), staff.capo());
            if (!fret) {
                return refuse(caret, Refusal::NoString);
            }
            note.position->fret = static_cast<std::int8_t>(*fret);
            if (note.position != was && note.effects.harmonic.kind == HarmonicKind::Natural) {
                note.effects.harmonic =
                    harmonicAt(HarmonicKind::Natural, *fret).value_or(Harmonic{});
            }
        }
        edited.note(tied).effects.tiedFromPrevious = true;
    }
    return std::move(edited).entry(caret, edit_names::kChangeEffect);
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
    if (typing == TypingMode::Overwrite && !onFreeSlot(song, caret)) {
        const Note* const same =
            detail::noteOnString(voiceAt(song, caret).beats.at(caret.beat), caret.string);
        if (same != nullptr) {
            // A note held on over ties is one: all of it moves.
            return shiftHeld(
                song, caret,
                heldNotes(song, caret,
                          [&](const Note& note) { return isOnString(note, caret.string); }),
                fret - same->position->fret, edit_names::kEnterNote);
        }
    }
    Note note = staff.frettedNoteAt(caret.measure, caret.string, fret);
    note.pitch = song.measureHeader(caret.measure).keySignature.spell(note.pitch.midiNumber());
    note.effects.dynamic = dynamicAt(song, caret);

    Measure content = measureAt(song, caret);
    std::vector<Beat>& beats = content.voices.at(caret.voice).beats;
    if (caret.beat == beats.size()) {
        beats.push_back(Beat{.duration = duration, .notes = {std::move(note)}});
        return replace(caret, std::move(content), std::string(edit_names::kEnterNote));
    }
    if (typing == TypingMode::Insert) {
        return insertBeat(song, caret, Beat{.duration = duration, .notes = {std::move(note)}},
                          edit_names::kInsertNote);
    }
    joinChord(beats[caret.beat].notes, std::move(note));
    return replace(caret, std::move(content), std::string(edit_names::kEnterNote));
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

/// Puts `note` in the place of the notes of the caret's beat. A sole note held
/// on over ties is one: all of it moves, while its string has the new pitch.
/// Otherwise the notes tied on to those replaced are struck, unless `note`
/// goes on in them.
Entry replaceNotes(const Song& song, const Caret& caret, Note note) {
    const std::vector<Note>& before = voiceAt(song, caret).beats.at(caret.beat).notes;
    if (before.size() == 1) {
        const Note& sole = before.front();
        if (sole == note) {
            return unchanged(caret);
        }
        const int semitones = note.pitch.midiNumber() - sole.pitch.midiNumber();
        const bool sameString =
            !note.position || (sole.position && sole.position->string == note.position->string);
        if (semitones != 0 && sameString) {
            const std::vector<TiePlace> held =
                heldNotes(song, caret, [](const Note& /*each*/) { return true; });
            if (held.size() > 1) {
                return shiftHeld(song, caret, held, semitones, edit_names::kEnterNote);
            }
        }
    }
    const TieChains chains(song, song.track(caret.track).staff(caret.staff), caret.voice);
    EditedMeasures edited(song, caret);
    for (std::size_t n = 0; n < before.size(); ++n) {
        const TiePlace place{.measure = caret.measure, .beat = caret.beat, .note = n};
        const std::optional<TiePlace> next = chains.next(place);
        if (next && !continuesTie(note, *chains.noteAt(*next))) {
            handOnTheAttack(edited, chains, place);
        }
    }
    edited.beats(caret.measure).at(caret.beat).notes = {std::move(note)};
    return std::move(edited).entry(caret, edit_names::kEnterNote);
}

/// What the note written `index` steps from C0 on the caret's pitched staff
/// sounds, with the accidental of the measure's key and `octaves` octaves above
/// where it is written (under an octave line); none outside MIDI 0..127.
std::optional<Pitch> soundingPitch(const Song& song, const Caret& caret, int index, int octaves) {
    const Interval toWritten = writtenInterval(song.track(caret.track).instrument().writtenOffset);
    const KeySignature writtenKey =
        transposed(song.measureHeader(caret.measure).keySignature, toWritten);

    const int octave = floorDiv(index, 7) + octaves;
    const auto step = static_cast<Step>(index - 7 * floorDiv(index, 7));
    const int alter = writtenKey.alterFor(step);
    const int midi =
        (octave + 1) * kSemitonesPerOctave + Pitch(step, 0, 4).midiNumber() - 60 + alter;
    return isMidi(midi) ? transposed(Pitch(step, alter, octave), inverse(toWritten)) : std::nullopt;
}

/// The octave line's octaves over the caret's beat, for a note put on it.
int octavesOnBeat(const Song& song, const Caret& caret, bool chord, TypingMode typing) {
    const std::vector<Beat>& beats = voiceAt(song, caret).beats;
    return caret.beat < beats.size() && (chord || typing == TypingMode::Overwrite)
               ? ottavaOctaves(beats[caret.beat].effects.ottava)
               : 0;
}

/// Puts the note soundingPitch() gives for `index` and `octaves` on the caret's
/// beat as enterPitch() does, joining the beat's chord when `chord`. A note the
/// chord already has changes nothing.
Entry enterStepIndex(const Song& song, Caret caret, int index, int octaves, Duration duration,
                     bool chord, TypingMode typing, const StringRules& strings) {
    const Staff& staff = song.track(caret.track).staff(caret.staff);
    const std::optional<Pitch> sounding = soundingPitch(song, caret, index, octaves);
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
        const StringPlan plan = planString(song, caret, note.pitch, chord, strings);
        if (!plan.possible()) {
            return refuse(caret, Refusal::NoString);
        }
        note.position = plan.position;
        caret.string = plan.position.string;
        if (plan.fit == StringFit::Replaces) {
            // As a fret typed over it: a note held on over ties changes whole.
            return enterFret(song, caret, plan.position.fret, duration, TypingMode::Overwrite);
        }
        if (plan.fit == StringFit::Regrouped) {
            std::vector<Note>& notes = beats[caret.beat].notes;
            for (std::size_t n = 0; n < notes.size(); ++n) {
                notes[n].position = plan.others[n];
            }
            std::ranges::stable_sort(notes, {},
                                     [](const Note& each) { return int{each.position->string}; });
        }
    }

    if (!onBeat) {
        beats.push_back(Beat{.duration = duration, .notes = {std::move(note)}});
        return replace(caret, std::move(content), std::string(edit_names::kEnterNote));
    }
    if (!chord && typing == TypingMode::Insert) {
        return insertBeat(song, caret, Beat{.duration = duration, .notes = {std::move(note)}},
                          edit_names::kInsertNote);
    }
    std::vector<Note>& notes = beats[caret.beat].notes;
    if (!chord) {
        return replaceNotes(song, caret, std::move(note));
    }
    joinChord(notes, std::move(note));
    return replace(caret, std::move(content), std::string(edit_names::kEnterNote));
}

} // namespace

Entry enterPitch(const Song& song, const Caret& at, Step step, Duration duration, PitchMode mode,
                 TypingMode typing, const StringRules& strings) {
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
    return enterStepIndex(song, caret, index, 0, duration, chord, typing, strings);
}

Entry enterWritten(const Song& song, const Caret& at, int written, Duration duration,
                   PitchMode mode, TypingMode typing, const StringRules& strings) {
    const Caret caret = clampCaret(song, at);
    if (!pitchedStaff(song, caret)) {
        return refuse(caret, Refusal::NoNoteNames);
    }
    const bool chord = joinsChord(song, caret, mode);
    // On the caret's beat the note sounds where the beat's octave line puts it.
    return enterStepIndex(song, caret, written, octavesOnBeat(song, caret, chord, typing), duration,
                          chord, typing, strings);
}

std::optional<Pitch> pitchWritten(const Song& song, const Caret& at, int written) {
    const Caret caret = clampCaret(song, at);
    return pitchedStaff(song, caret)
               ? soundingPitch(song, caret, written,
                               octavesOnBeat(song, caret, true, TypingMode::Overwrite))
               : std::nullopt;
}

StringPlan planWritten(const Song& song, const Caret& at, int written, PitchMode mode,
                       TypingMode typing, const StringRules& rules) {
    const Caret caret = clampCaret(song, at);
    const bool chord = joinsChord(song, caret, mode);
    const std::optional<Pitch> pitch =
        pitchedStaff(song, caret)
            ? soundingPitch(song, caret, written, octavesOnBeat(song, caret, chord, typing))
            : std::nullopt;
    return pitch ? planString(song, caret, *pitch, chord, rules) : StringPlan{};
}

Entry shiftPitch(const Song& song, const Caret& at, int semitones) {
    const Caret caret = clampCaret(song, at);
    if (semitones == 0 || onFreeSlot(song, caret)) {
        return unchanged(caret);
    }
    const Staff& staff = song.track(caret.track).staff(caret.staff);
    if (isDrumStaff(staff)) {
        return unchanged(caret); // its keys are drums, not pitches (ADR-0026)
    }
    // A note held on over ties is one: all of it moves.
    return shiftHeld(song, caret,
                     heldNotes(song, caret,
                               [&](const Note& note) {
                                   return !staff.isFretted() || isOnString(note, caret.string);
                               }),
                     semitones, edit_names::kChangePitch);
}

Entry moveToString(const Song& song, const Caret& at, CaretMove side) {
    if (side != CaretMove::StringUp && side != CaretMove::StringDown) {
        throw std::invalid_argument("moveToString: side must be StringUp or StringDown");
    }
    return detail::moveChainToString(song, clampCaret(song, at),
                                     side == CaretMove::StringUp ? -1 : 1,
                                     edit_names::kChangeString);
}

Entry moveToString(const Song& song, const Caret& at, int string) {
    return detail::moveChainOnString(song, clampCaret(song, at), string, edit_names::kChangeString);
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
    return replace(caret, std::move(content), std::string(edit_names::kChangeDuration));
}

Entry deleteAtCaret(const Song& song, const Caret& at) {
    const Caret caret = clampCaret(song, at);
    if (onFreeSlot(song, caret)) {
        return unchanged(caret);
    }
    if (voiceAt(song, caret).beats[caret.beat].isRest()) {
        Measure content = measureAt(song, caret);
        std::vector<Beat>& beats = content.voices.at(caret.voice).beats;
        beats.erase(beats.begin() + static_cast<std::ptrdiff_t>(caret.beat));
        return replace(caret, std::move(content), std::string(edit_names::kDelete));
    }
    const Staff& staff = song.track(caret.track).staff(caret.staff);
    return takeNotesOut(
        song, caret, [&](const Note& note) { return caretReaches(staff, caret.string, note); },
        edit_names::kDelete);
}

Entry deleteNote(const Song& song, const Caret& at, std::size_t note) {
    const Caret caret = clampCaret(song, at);
    if (onFreeSlot(song, caret) || note >= voiceAt(song, caret).beats[caret.beat].notes.size()) {
        return missed(caret);
    }
    const Note* const taken = &voiceAt(song, caret).beats[caret.beat].notes[note];
    return takeNotesOut(
        song, caret, [taken](const Note& each) { return &each == taken; }, edit_names::kDeleteNote);
}

Entry deleteBeat(const Song& song, const Caret& at) {
    const Caret caret = clampCaret(song, at);
    if (onFreeSlot(song, caret)) {
        return unchanged(caret);
    }
    const TieChains chains(song, song.track(caret.track).staff(caret.staff), caret.voice);
    EditedMeasures edited(song, caret);
    std::vector<Beat>& beats = edited.beats(caret.measure);
    for (std::size_t n = 0; n < beats[caret.beat].notes.size(); ++n) {
        const TiePlace place{.measure = caret.measure, .beat = caret.beat, .note = n};
        const std::optional<TiePlace> next = chains.next(place);
        // Within the measure the notes close up, and a tie from before the beat
        // reaches the note after it; the measure ends short of the next one.
        if (next && (next->measure != caret.measure || !chains.previous(place))) {
            handOnTheAttack(edited, chains, place);
        }
    }
    beats.erase(beats.begin() + static_cast<std::ptrdiff_t>(caret.beat));
    return std::move(edited).entry(caret, edit_names::kDeleteBeat);
}

Entry insertRest(const Song& song, const Caret& at, Duration duration) {
    return insertBeat(song, clampCaret(song, at), Beat{.duration = duration},
                      edit_names::kInsertRest);
}

Entry enterDrum(const Song& song, const Caret& at, Duration duration, int id, bool toggle) {
    Caret caret = clampCaret(song, at);
    if (!isDrumStaff(song.track(caret.track).staff(caret.staff))) {
        return refuse(caret, Refusal::NeedsDrums);
    }
    if (!isMidi(id)) {
        throw std::invalid_argument("Invalid percussion sound");
    }
    Note hit = drumNote(id);
    if (const int lane = drumLane(hit); lane > 0) {
        caret.string = lane;
    }
    if (!onFreeSlot(song, caret)) {
        const std::vector<Note>& before = voiceAt(song, caret).beats[caret.beat].notes;
        const auto sounds = [id](const Note& n) {
            return drumId(n) == id;
        };
        if (std::ranges::any_of(before, sounds)) {
            return toggle ? takeNotesOut(song, caret, sounds, edit_names::kDelete)
                          : unchanged(caret);
        }
        const auto found = std::ranges::find_if(before, [&](const Note& n) {
            return drumSound(drumId(n)).piece == drumSound(id).piece;
        });
        if (found != before.end()) {
            // Another stroke of the piece, on each note the hit is held over.
            EditedMeasures edited(song, caret);
            for (const TiePlace& place :
                 heldNotes(song, caret, [&](const Note& n) { return &n == &*found; })) {
                Note& struck = edited.note(place);
                hit.effects = struck.effects;
                hit.effects.hatPedal = {};
                if (struck.effects.hatPedal.isSet() && drumOnPedal(id)) {
                    // The sign chosen puts the pedal where it is; the place struck stays.
                    hit.pitch = struck.pitch;
                    hit.drumArticulation = static_cast<std::uint8_t>(id);
                    setHatPedal(hit, {static_cast<std::int8_t>(hatPedalOf(id)),
                                      struck.effects.hatPedal.to});
                }
                struck = hit;
            }
            return std::move(edited).entry(caret, edit_names::kEnterNote);
        }
    }
    Measure content = measureAt(song, caret);
    auto& beats = content.voices.at(caret.voice).beats;
    if (caret.beat == beats.size()) {
        beats.push_back(Beat{.duration = duration});
    }
    auto& notes = beats[caret.beat].notes;
    hit.effects.dynamic = dynamicAt(song, caret);
    const auto below = std::ranges::find_if(
        notes, [lane = drumLaneOrder(hit)](const Note& n) { return drumLaneOrder(n) > lane; });
    notes.insert(below, std::move(hit));
    return replace(caret, std::move(content), std::string(edit_names::kEnterNote));
}

Entry toggleDrum(const Song& song, const Caret& at, Duration duration) {
    const Caret caret = clampCaret(song, at);
    if (!isDrumStaff(song.track(caret.track).staff(caret.staff))) {
        return refuse(caret, Refusal::NeedsDrums);
    }
    const Note* hit = noteAtCaret(song, caret);
    return enterDrum(song, caret, duration, hit ? drumId(*hit) : drumLaneKeyAt(caret.string), true);
}

Entry toggleEffect(const Song& song, const Caret& at, NoteEffect effect) {
    constexpr int kFullStep = 200; // cents
    const Caret caret = clampCaret(song, at);
    if (onFreeSlot(song, caret)) {
        return missed(caret);
    }
    const Staff& staff = song.track(caret.track).staff(caret.staff);
    Measure content = measureAt(song, caret);
    std::vector<Note*> targets;
    for (Note& note : content.voices.at(caret.voice).beats[caret.beat].notes) {
        if (caretReaches(staff, caret.string, note)) {
            targets.push_back(&note);
        }
    }
    if (targets.empty()) {
        return missed(caret);
    }
    const bool on = std::ranges::any_of(
        targets, [effect](const Note* note) { return !hasEffect(note->effects, effect); });
    if (on && !staff.isFretted() && needsStrings(effect)) {
        return refuse(caret, Refusal::NeedsStrings);
    }
    if (on && effect == NoteEffect::Tie) {
        return tieToBeatBefore(song, caret);
    }
    for (Note* note : targets) {
        NoteEffects& fx = note->effects;
        switch (effect) {
        case NoteEffect::Tie:
            fx.tiedFromPrevious = false;
            break;
        case NoteEffect::Legato:
            if (on && !stringPlayedBefore(staff, caret.voice, caret.measure, caret.beat,
                                          note->position->string)) {
                return refuse(caret, Refusal::NoNoteBefore);
            }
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
                const auto natural = harmonicAt(HarmonicKind::Natural, note->position->fret);
                if (!natural) {
                    return refuse(caret, Refusal::NoNaturalHarmonic);
                }
                fx.harmonic = *natural;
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
    return replace(caret, std::move(content), std::string(edit_names::kChangeEffect));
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
        if (caretReaches(staff, caret.string, note)) {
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

// The undo step of `commands`, one for each measure whose effects change.
Entry changedEffects(const Caret& caret, std::vector<std::unique_ptr<Command>> commands) {
    if (commands.size() == 1) {
        return Entry{.command = std::move(commands.front()), .caret = caret};
    }
    return Entry{.command = std::make_unique<CommandGroup>(std::string(edit_names::kChangeEffect),
                                                           std::move(commands)),
                 .caret = caret};
}

} // namespace

Entry changeEffectsAt(const Song& song, const Caret& at, std::string_view name,
                      const std::function<void(NoteEffects&, BeatEffects&)>& change) {
    const Caret caret = clampCaret(song, at);
    if (onFreeSlot(song, caret)) {
        return missed(caret);
    }
    const Staff& staff = song.track(caret.track).staff(caret.staff);
    Measure content = measureAt(song, caret);
    Beat& beat = content.voices.at(caret.voice).beats[caret.beat];
    const BeatEffects beatBefore = beat.effects;
    bool found = beat.notes.empty();
    bool changed = false;
    if (found) {
        NoteEffects none; // a rest has a beat's marks only
        change(none, beat.effects);
    }
    for (Note& note : beat.notes) {
        if (caretReaches(staff, caret.string, note)) {
            const NoteEffects before = note.effects;
            change(note.effects, beat.effects);
            found = true;
            changed = changed || note.effects != before;
        }
    }
    if (!changed && beat.effects == beatBefore) {
        return found ? unchanged(caret) : missed(caret);
    }
    return replace(caret, std::move(content), std::string(name));
}

EffectRun effectRun(const Song& song, const Caret& at, NoteEffect effect) {
    const Caret caret = clampCaret(song, at);
    const Staff& staff = song.track(caret.track).staff(caret.staff);
    const auto beatsOf = [&](std::size_t measure) -> const std::vector<Beat>& {
        return staff.measure(measure).voices.at(caret.voice).beats;
    };
    const auto has = [effect](const Beat& beat) {
        return std::ranges::any_of(
            beat.notes, [effect](const Note& note) { return hasEffect(note.effects, effect); });
    };
    if (onFreeSlot(song, caret) || !has(beatsOf(caret.measure)[caret.beat])) {
        return {};
    }
    EffectRun run{.measure = caret.measure, .beat = caret.beat, .beats = 1};
    while (true) { // back to where it starts
        if (run.beat == 0) {
            if (run.measure == 0 || beatsOf(run.measure - 1).empty() ||
                !has(beatsOf(run.measure - 1).back())) {
                break;
            }
            --run.measure;
            run.beat = beatsOf(run.measure).size();
        }
        if (!has(beatsOf(run.measure)[run.beat - 1])) {
            break;
        }
        --run.beat;
        ++run.beats;
    }
    std::size_t measure = caret.measure;
    std::size_t beat = caret.beat + 1;
    while (true) { // and on to where it ends
        if (beat == beatsOf(measure).size()) {
            if (++measure == staff.measureCount()) {
                break;
            }
            beat = 0;
        }
        if (beat >= beatsOf(measure).size() || !has(beatsOf(measure)[beat])) {
            break;
        }
        ++beat;
        ++run.beats;
    }
    return run;
}

Entry removeEffectRun(const Song& song, const Caret& at, NoteEffect effect) {
    const Caret caret = clampCaret(song, at);
    const EffectRun run = effectRun(song, caret, effect);
    if (run.beats == 0) {
        return missed(caret);
    }
    const Staff& staff = song.track(caret.track).staff(caret.staff);
    std::vector<std::unique_ptr<Command>> commands;
    std::size_t left = run.beats;
    std::size_t beat = run.beat;
    for (std::size_t measure = run.measure; left > 0; ++measure, beat = 0) {
        Measure content = staff.measure(measure);
        std::vector<Beat>& beats = content.voices.at(caret.voice).beats;
        for (; beat < beats.size() && left > 0; ++beat, --left) {
            for (Note& note : beats[beat].notes) {
                takeOff(note.effects, effect);
            }
        }
        commands.push_back(
            std::make_unique<ReplaceMeasure>(caret.track, caret.staff, measure, std::move(content),
                                             std::string(edit_names::kChangeEffect)));
    }
    return changedEffects(caret, std::move(commands));
}

Entry stretchEffectRun(const Song& song, const Caret& at, NoteEffect effect, const Caret& to) {
    if (effect != NoteEffect::PalmMute && effect != NoteEffect::LetRing) {
        throw std::invalid_argument("only palm mute and let ring are written for a passage");
    }
    const Caret caret = clampCaret(song, at);
    const EffectRun run = effectRun(song, caret, effect);
    if (run.beats == 0) {
        return missed(caret);
    }
    const auto place = [](std::size_t measure, std::size_t beat) {
        return std::pair(measure, beat);
    };
    const auto last = std::max(place(run.measure, run.beat), place(to.measure, to.beat));
    const Staff& staff = song.track(caret.track).staff(caret.staff);
    std::vector<std::unique_ptr<Command>> commands;
    std::size_t left = run.beats; // of the passage as it was
    std::size_t beat = run.beat;
    for (std::size_t measure = run.measure;
         measure < staff.measureCount() && (left > 0 || measure <= last.first);
         ++measure, beat = 0) {
        Measure content = staff.measure(measure);
        std::vector<Beat>& beats = content.voices.at(caret.voice).beats;
        bool changed = false;
        for (; beat < beats.size() && (left > 0 || place(measure, beat) <= last); ++beat) {
            const bool on = place(measure, beat) <= last;
            for (Note& note : beats[beat].notes) {
                changed = changed || hasEffect(note.effects, effect) != on;
                if (effect == NoteEffect::PalmMute) {
                    note.effects.palmMute = on;
                } else {
                    note.effects.letRing = on;
                }
            }
            left -= left > 0 ? 1 : 0;
        }
        if (changed) {
            commands.push_back(std::make_unique<ReplaceMeasure>(
                caret.track, caret.staff, measure, std::move(content),
                std::string(edit_names::kChangeEffect)));
        }
    }
    return commands.empty() ? unchanged(caret) : changedEffects(caret, std::move(commands));
}

Entry setBend(const Song& song, const Caret& at, const BendCurve& curve) {
    return changeEffects(song, at, std::string(edit_names::kChangeBend),
                         [&curve](Note& note) { note.effects.bend = curve; });
}

BendCurve bendAtCaret(const Song& song, const Caret& at) {
    return noteEffectsAt(song, at).bend;
}

NoteEffects noteEffectsAt(const Song& song, const Caret& at) {
    const Note* note = noteAtCaret(song, at);
    return note != nullptr ? note->effects : NoteEffects{};
}

Entry setSlides(const Song& song, const Caret& at, SlideIn in, SlideOut out) {
    return changeEffects(song, at, std::string(edit_names::kChangeSlide), [in, out](Note& note) {
        note.effects.slideIn = in;
        note.effects.slideOut = out;
    });
}

Entry setSlideIn(const Song& song, const Caret& at, SlideIn in) {
    return changeEffects(song, at, std::string(edit_names::kChangeSlide),
                         [in](Note& note) { note.effects.slideIn = in; });
}

Entry setSlideOut(const Song& song, const Caret& at, SlideOut out) {
    return changeEffects(song, at, std::string(edit_names::kChangeSlide),
                         [out](Note& note) { note.effects.slideOut = out; });
}

Entry setVibrato(const Song& song, const Caret& at, Vibrato vibrato) {
    return changeEffects(song, at, std::string(edit_names::kChangeVibrato),
                         [vibrato](Note& note) { note.effects.vibrato = vibrato; });
}

Entry setAccent(const Song& song, const Caret& at, Accent accent) {
    return changeEffects(song, at, std::string(edit_names::kChangeAccent),
                         [accent](Note& note) { note.effects.accent = accent; });
}

Entry setTrill(const Song& song, const Caret& at, Trill trill) {
    if (!Trill::inRange(trill.semitones)) {
        return refuse(clampCaret(song, at), Refusal::TrillTooWide);
    }
    return changeEffects(song, at, std::string(edit_names::kChangeTrill),
                         [trill](Note& note) { note.effects.trill = trill; });
}

Entry setTrillToNextStep(const Song& song, const Caret& at, NoteValue speed) {
    const Caret caret = clampCaret(song, at);
    const KeySignature& key = song.measureHeader(caret.measure).keySignature;
    return changeEffects(
        song, caret, std::string(edit_names::kChangeTrill), [&key, speed](Note& note) {
            note.effects.trill =
                Trill{.semitones = static_cast<std::int8_t>(semitonesToNextStep(note.pitch, key)),
                      .speed = speed};
        });
}

Entry setOrnament(const Song& song, const Caret& at, Ornament ornament) {
    return changeEffects(song, at, std::string(edit_names::kChangeOrnament),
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
        if (caretReaches(staff, caret.string, note)) {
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
    return replace(caret, std::move(content), std::string(edit_names::kChangeFingering));
}

Entry setPluck(const Song& song, const Caret& at, Finger finger) {
    const Caret caret = clampCaret(song, at);
    if (!song.track(caret.track).staff(caret.staff).isFretted()) {
        return refuse(caret, Refusal::NeedsStrings);
    }
    return changeEffects(song, caret, std::string(edit_names::kChangePluckingFinger),
                         [finger](Note& note) { note.effects.pluck = finger; });
}

Entry setSticking(const Song& song, const Caret& at, Sticking sticking) {
    const Caret caret = clampCaret(song, at);
    if (!isDrumStaff(song.track(caret.track).staff(caret.staff))) {
        return refuse(caret, Refusal::NeedsDrums);
    }
    return changeEffects(song, caret, std::string(edit_names::kChangeSticking),
                         [sticking](Note& note) { note.effects.sticking = sticking; });
}

Entry setHarmonic(const Song& song, const Caret& at, HarmonicKind kind) {
    const Caret caret = clampCaret(song, at);
    const Staff& staff = song.track(caret.track).staff(caret.staff);
    if (kind != HarmonicKind::None && !staff.isFretted()) {
        return refuse(caret, Refusal::NeedsStrings);
    }
    const auto fretOf = [](const Note& note) {
        return note.position ? note.position->fret : -1;
    };
    if (!onFreeSlot(song, caret)) {
        for (const Note& note : voiceAt(song, caret).beats[caret.beat].notes) {
            if (caretReaches(staff, caret.string, note) && !harmonicAt(kind, fretOf(note))) {
                return refuse(caret, Refusal::NoNaturalHarmonic);
            }
        }
    }
    return changeEffects(
        song, caret, std::string(edit_names::kChangeHarmonic), [kind, &fretOf](Note& note) {
            note.effects.harmonic = harmonicAt(kind, fretOf(note)).value_or(Harmonic{});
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
        changed = beat.effects;
        detail::take(changed, effects, detail::kOfPlace);
    }
    if (changed.strum == Strum::None) {
        // How a strum goes means nothing without one.
        changed.strumStyle = StrumStyle::Brush;
        changed.strumTiming = {};
    }
    if (beat.effects == changed) {
        return rest && restEffects(effects) != effects ? missed(caret) : unchanged(caret);
    }
    beat.effects = changed;
    return replace(caret, std::move(content), std::string(edit_names::kChangeBeatEffects));
}

Entry setStrum(const Song& song, const Caret& caret, Strum way, StrumStyle style,
               StrumTiming timing) {
    BeatEffects effects = beatEffectsAt(song, caret);
    effects.strum = way;
    effects.strumStyle = style;
    effects.strumTiming = timing;
    return setBeatEffects(song, caret, effects);
}

BeatEffects beatEffectsAt(const Song& song, const Caret& at) {
    const Caret caret = clampCaret(song, at);
    if (onFreeSlot(song, caret)) {
        return {};
    }
    const Beat& beat = voiceAt(song, caret).beats[caret.beat];
    return beat.notes.empty() ? restEffects(beat.effects) : beat.effects;
}

namespace {

// Puts `count` grace notes before the caret's beat, after those it has when `keep`
// or in their place.
Entry graceNotes(const Song& song, const Caret& at, int semitones, Duration duration, bool onBeat,
                 std::size_t count, bool keep) {
    const Caret caret = clampCaret(song, at);
    if (onFreeSlot(song, caret)) {
        return missed(caret);
    }
    const Staff& staff = song.track(caret.track).staff(caret.staff);
    const KeySignature& key = song.measureHeader(caret.measure).keySignature;
    Measure content = measureAt(song, caret);
    Beat& beat = content.voices.at(caret.voice).beats[caret.beat];
    const auto target = std::ranges::find_if(
        beat.notes, [&](const Note& note) { return caretReaches(staff, caret.string, note); });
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
    if (!keep) {
        beat.graces.clear();
    }
    beat.graces.insert(beat.graces.end(), count,
                       Grace{.duration = duration, .notes = {std::move(grace)}, .onBeat = onBeat});
    if (!keep && beat.graces == voiceAt(song, caret).beats[caret.beat].graces) {
        return unchanged(caret);
    }
    return replace(caret, std::move(content), std::string(edit_names::kAddGraceNote));
}

} // namespace

Entry addGraceNote(const Song& song, const Caret& at, int semitones, Duration duration,
                   bool onBeat) {
    return graceNotes(song, at, semitones, duration, onBeat, 1, true);
}

Entry setGraceNotes(const Song& song, const Caret& at, std::size_t count, int semitones,
                    Duration duration, bool onBeat) {
    return graceNotes(song, at, semitones, duration, onBeat, count, false);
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
    return replace(caret, std::move(content), std::string(edit_names::kRemoveGraceNotes));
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
        return replace(caret, std::move(content), std::string(edit_names::kRemoveChordSymbol));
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
    return replace(caret, std::move(content), std::string(edit_names::kSetChordSymbol));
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
        return replace(caret, std::move(content), std::string(edit_names::kRemoveBeatText));
    }
    if (beat.text && *beat.text == text) {
        return unchanged(caret);
    }
    beat.text = SharedOptional(std::string(text));
    return replace(caret, std::move(content), std::string(edit_names::kSetBeatText));
}

Entry setRoom(const Song& song, const Caret& at, int quarters) {
    if (!Beat::roomInRange(quarters)) {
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
    return replace(caret, std::move(content),
                   std::string(quarters == 0 ? edit_names::kRemoveRoom : edit_names::kSetRoom));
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
    if (!Beat::roomInRange(quarters)) {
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
    const std::string name(quarters == 0 ? edit_names::kRemoveRoom : edit_names::kSetRoom);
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
    clef = writtenClef(staff.clef(), clef); // the staff's octave stays (ADR-0008)
    const Clef before = caret.measure == 0 ? staff.clef() : staff.clefAt(caret.measure - 1);
    const std::optional<Clef> wanted = clef == before ? std::nullopt : std::optional(clef);
    Measure content = measureAt(song, caret);
    if (content.clef == wanted) {
        return unchanged(caret);
    }
    content.clef = wanted;
    return replace(caret, std::move(content), std::string(edit_names::kChangeClef));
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
        name = edit_names::kWriteOutMeasureRepeat;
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
        name = measures == 1 ? edit_names::kRepeatMeasure : edit_names::kRepeatTwoMeasures;
    }
    std::vector<std::unique_ptr<Command>> commands;
    // What was held from the music that goes. A measure written out may need
    // other strings, on both its sides.
    std::vector<detail::Seam> seams{detail::seamAt(m + measures, caret.track, caret.staff)};
    for (const std::size_t measure : writeOut) {
        seams.push_back(detail::seamAt(measure, caret.track, caret.staff));
        seams.push_back(detail::seamAt(measure + 1, caret.track, caret.staff));
        Measure content;
        try {
            content =
                expandMeasureRepeat(song, staff, measure, RepeatFretPolicy::RequirePlayable, true)
                    .measure;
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
    return Entry{
        .command = detail::strikeLostTies(
            song, std::make_unique<CommandGroup>(name, std::move(commands)), std::move(seams)),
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
            steps.push_back(std::make_unique<ReplaceMeasure>(
                caret.track, caret.staff, m, now, std::string(edit_names::kSetLyrics),
                ReplaceMeasure::SoundChange::Unchanged));
        }
    }
    if (steps.empty()) {
        return {.entry = unchanged(caret), .leftover = leftover};
    }
    return {.entry =
                Entry{.command = std::make_unique<CommandGroup>(
                          std::string(sung ? edit_names::kSetLyrics : edit_names::kRemoveLyrics),
                          std::move(steps)),
                      .caret = caret},
            .leftover = leftover};
}

Dynamic dynamicAt(const Song& song, const Caret& at) {
    const Caret caret = clampCaret(song, at);
    return detail::dynamicInForce(song.track(caret.track).staff(caret.staff), caret.measure,
                                  caretStart(song, caret));
}

VoiceDynamic voiceDynamicAt(const Song& song, const Caret& at) {
    const auto caret = clampCaret(song, at);
    const auto& staff = song.track(caret.track).staff(caret.staff);
    const auto& here = staff.measure(caret.measure).voices[caret.voice].beats;
    const auto current =
        caret.beat < here.size() ? struckDynamic(here[caret.beat].notes) : std::nullopt;
    auto previous = Dynamic::MF;
    for (std::size_t m = caret.measure + 1; m > 0; --m) {
        const auto& beats = staff.measure(m - 1).voices[caret.voice].beats;
        for (std::size_t b = m - 1 == caret.measure ? std::min(caret.beat, beats.size())
                                                    : beats.size();
             b > 0; --b) {
            if (const auto level = struckDynamic(beats[b - 1].notes)) {
                previous = *level;
                return {current.value_or(previous), previous, current && *current != previous};
            }
        }
    }
    return {current.value_or(previous), previous, current && *current != previous};
}

namespace {
Entry changeDynamic(const Song& song, const Caret& at, Dynamic dynamic, bool singleVoice) {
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
             struckStarts(staff, m, m == caret.measure ? from : Fraction{},
                          singleVoice ? std::optional{caret.voice} : std::nullopt)) {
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

    // Struck notes in the passage change; tied notes follow the note their
    // tie continues (ADR-0394) when it changed.
    std::array<std::vector<TiePlace>, Measure::kMaxVoices> changed{}; // per voice, in order
    std::vector<std::unique_ptr<Command>> commands;
    for (std::size_t m = caret.measure; m < staff.measureCount(); ++m) {
        if (m > endMeasure && std::ranges::all_of(changed, &std::vector<TiePlace>::empty)) {
            break;
        }
        Measure content = staff.measure(m);
        for (std::size_t v = 0; v < Measure::kMaxVoices; ++v) {
            if (singleVoice && v != caret.voice) {
                continue;
            }
            const TieChains chains(song, staff, v);
            std::vector<TiePlace> next;
            Fraction start;
            for (std::size_t b = 0; b < content.voices[v].beats.size(); ++b) {
                Beat& beat = content.voices[v].beats[b];
                const bool inside = inPassage(m, start);
                for (std::size_t n = 0; n < beat.notes.size(); ++n) {
                    const TiePlace here{.measure = m, .beat = b, .note = n};
                    const bool follows = beat.notes[n].effects.tiedFromPrevious;
                    const std::optional<TiePlace> continued =
                        follows ? chains.previous(here) : std::nullopt;
                    // The beat before is in this measure or ends the one before.
                    const auto changedBefore = [&] {
                        return std::ranges::binary_search(
                            continued->measure == m ? next : changed[v], *continued);
                    };
                    if (follows ? continued && changedBefore() : inside) {
                        beat.notes[n].effects.dynamic = dynamic;
                        next.push_back(here);
                    }
                }
                start += beat.duration.length();
            }
            changed[v] = std::move(next);
        }
        if (content != staff.measure(m)) {
            commands.push_back(
                std::make_unique<ReplaceMeasure>(caret.track, caret.staff, m, std::move(content),
                                                 std::string(edit_names::kChangeDynamic)));
        }
    }
    if (commands.empty()) {
        return unchanged(caret);
    }
    if (commands.size() == 1) {
        return Entry{.command = std::move(commands.front()), .caret = caret};
    }
    return Entry{.command = std::make_unique<CommandGroup>(std::string(edit_names::kChangeDynamic),
                                                           std::move(commands)),
                 .caret = caret};
}

} // namespace

Entry setDynamic(const Song& song, const Caret& at, Dynamic dynamic) {
    return changeDynamic(song, at, dynamic, false);
}
Entry setVoiceDynamic(const Song& song, const Caret& at, Dynamic dynamic) {
    return changeDynamic(song, at, dynamic, true);
}

namespace {

// `value` for each note the caret is on, for the edits of a group of notes.
template <typename Value>
std::vector<std::pair<RollNoteRef, Value>> valuesAtCaret(const Song& song, const Caret& caret,
                                                         const Value& value) {
    std::vector<std::pair<RollNoteRef, Value>> values;
    for (const RollNoteRef& note : notesAtCaret(song, caret)) {
        values.emplace_back(note, value);
    }
    return values;
}

} // namespace

Entry setNoteVelocity(const Song& song, const Caret& at, NoteVelocity velocity) {
    if (!velocity.isValid()) {
        throw std::invalid_argument("setNoteVelocity: velocity out of range");
    }
    const Caret caret = clampCaret(song, at);
    Entry entry = setRollNoteVelocities(song, valuesAtCaret(song, caret, velocity));
    entry.caret = caret;
    return entry;
}

Entry setHatPedal(const Song& song, const Caret& at, HatPedal pedal) {
    const Caret caret = clampCaret(song, at);
    if (!isDrumStaff(song.track(caret.track).staff(caret.staff))) {
        return refuse(caret, Refusal::NeedsDrums);
    }
    Entry entry = setRollHatPedals(song, valuesAtCaret(song, caret, pedal));
    const int lane = entry.refused ? caret.string : entry.caret.string;
    entry.caret = caret;
    entry.caret.string = lane;
    return entry;
}

Entry setPalmMute(const Song& song, const Caret& at, PalmMute palm) {
    if (!palm.isValid()) {
        throw std::invalid_argument("setPalmMute: percent out of range");
    }
    const Caret caret = clampCaret(song, at);
    if (palm && !song.track(caret.track).staff(caret.staff).isFretted()) {
        return refuse(caret, Refusal::NeedsStrings);
    }
    return changeEffects(song, at, std::string(edit_names::kChangeEffect),
                         [palm](Note& note) { note.effects.palmMute = palm; });
}

Entry setNoteTiming(const Song& song, const Caret& at, NoteTiming timing) {
    if (!timing.isValid()) {
        throw std::invalid_argument("setNoteTiming: timing out of range");
    }
    const Caret caret = clampCaret(song, at);
    Entry entry = setRollNoteTimings(song, valuesAtCaret(song, caret, timing));
    entry.caret = caret;
    return entry;
}

NoteTiming noteTimingAt(const Song& song, const Caret& at) {
    const Caret caret = clampCaret(song, at);
    const std::vector<RollNoteRef> notes = notesAtCaret(song, caret);
    if (notes.empty()) {
        return {};
    }
    const RollNoteRef& first = notes.front();
    const TieChains chains(song, song.track(caret.track).staff(caret.staff), caret.voice);
    return chains
        .noteAt(chains.head({.measure = first.measure, .beat = first.beat, .note = first.note}))
        ->effects.timing;
}

bool hasEffectAtCaret(const Song& song, const Caret& at, NoteEffect effect) {
    const Caret caret = clampCaret(song, at);
    if (onFreeSlot(song, caret)) {
        return false;
    }
    const Staff& staff = song.track(caret.track).staff(caret.staff);
    bool any = false;
    for (const Note& note : voiceAt(song, caret).beats[caret.beat].notes) {
        if (caretReaches(staff, caret.string, note)) {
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
    return replace(next, std::move(content), std::string(edit_names::kSwapVoices));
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
    // A chord name, a text or a fermata on a rest is written there too.
    const auto bareRest = [](const Beat& beat) {
        return beat == Beat{.duration = beat.duration};
    };
    if (!std::ranges::all_of(content.voices[toVoice].beats, bareRest)) {
        return refuse(caret, Refusal::VoiceTaken);
    }
    content.voices[toVoice] = std::move(content.voices[fromVoice]);
    content.voices[fromVoice].beats.clear();
    Caret next = caret;
    if (next.voice == fromVoice) {
        next.voice = toVoice;
    } else if (next.voice == toVoice) {
        next.beat = std::min(next.beat, content.voices[toVoice].beats.size());
    }
    return replace(next, std::move(content), std::string(edit_names::kMoveVoice));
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
    Entry entry = replace(next, std::move(content), std::string(edit_names::kClearVoice));
    entry.command = detail::strikeLostTies(
        song, std::move(entry.command),
        {detail::seamAt(caret.measure + 1, caret.track, caret.staff, caret.voice)});
    return entry;
}

} // namespace ghostnote::core
