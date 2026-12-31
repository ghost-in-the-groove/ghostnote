// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <ghostnote/core/document.hpp>
#include <ghostnote/core/duration.hpp>
#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/lyrics.hpp>
#include <ghostnote/core/names.hpp>
#include <ghostnote/core/pitch.hpp>
#include <ghostnote/core/refusal.hpp>
#include <ghostnote/core/song.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

/// Keyboard entry (ADR-0021): a caret on a beat and a string, the moves of the
/// arrow keys, and the edits that typing frets, durations and deletes makes.
/// Edits come back as commands, so they go through the undo history (ADR-0005).
namespace ghostnote::core {

/// Where keyboard entry happens: a beat of one voice and, on a fretted staff, a
/// string (1 is the highest); on a percussion staff `string` is a lane, one per
/// drumPieces() entry (1 is the top). `beat` may be one past the last beat of a voice
/// shorter than its measure (an empty voice included): the free slot, where
/// typing adds a beat.
struct Caret {
    std::size_t track = 0;
    std::size_t staff = 0;
    std::size_t measure = 0;
    std::size_t voice = 0;
    std::size_t beat = 0;
    int string = 1;

    friend bool operator==(const Caret&, const Caret&) = default;
};

/// Whether the song has a place for a caret: a track and a measure.
[[nodiscard]] bool hasCaret(const Song& song) noexcept;

/// The nearest caret the song has: every index clamped (so a caret whose beat
/// or measure went away moves back), the beat to the free slot or else the last
/// beat, the string to the staff's strings or drum lanes (1 on any other staff).
/// Throws std::invalid_argument for a song without tracks or measures.
[[nodiscard]] Caret clampCaret(const Song& song, Caret caret);

/// True when the caret is on the free slot after the last beat of its voice.
[[nodiscard]] bool onFreeSlot(const Song& song, const Caret& caret);

enum class CaretMove : std::uint8_t {
    NextBeat,        ///< the next beat, then the free slot, then the next measure
    PreviousBeat,    ///< the reverse of NextBeat
    NextMeasure,     ///< the first beat of the next measure
    PreviousMeasure, ///< the first beat of the measure, then of the previous one
    StringUp,        ///< the next higher string
    StringDown,      ///< the next lower string
};

/// Where `move` takes a caret (clamped first). Moves stop at the ends of the
/// song and of the strings; moving between measures keeps the voice and string.
[[nodiscard]] Caret moveCaret(const Song& song, const Caret& caret, CaretMove move);

/// An edit to execute and where the caret goes after it.
///
/// An edit the song cannot take comes back refused, with no command, and says
/// why (ADR-0180); an edit that changes nothing because what it asks is so
/// already has neither a command nor a refusal. The edits below throw only for
/// arguments no caller should pass (std::invalid_argument, or
/// std::out_of_range for a measure past the song).
struct Entry {
    std::unique_ptr<Command> command; ///< nullptr when nothing changes
    Caret caret;
    std::optional<Refusal> refused{}; ///< why the edit was not made
};

/// What typing a note does on a beat.
enum class TypingMode : std::uint8_t {
    Overwrite, ///< the note goes on the caret's beat
    /// A new beat of the input duration holding the note goes before the
    /// caret's beat, pushing it and what follows on (a voice may run long,
    /// ADR-0021); the caret stays on the new beat. Named "Insert note".
    Insert,
};

/// Typing a fret: the note at `fret` (from the capo) on the caret's string,
/// spelled in the measure's key. On a beat it replaces the note on that string,
/// keeping its effects (a natural harmonic is touched at the new fret, and
/// goes when that fret has no node), or joins the chord (a rest becomes a note
/// of the same duration), or in `TypingMode::Insert` goes on a new beat before
/// it; on the free slot it adds a beat of `duration`. The notes tied with the
/// one replaced move with it. The caret stays. A new note takes the dynamic in
/// force at the caret (see dynamicAt()). Refused on a staff without a tuning
/// (NeedsStrings) and for a fret off the neck (OffTheNeck).
[[nodiscard]] Entry enterFret(const Song& song, const Caret& caret, int fret, Duration duration,
                              TypingMode typing = TypingMode::Overwrite);

/// What a note name does to the caret's beat.
enum class PitchMode : std::uint8_t {
    Replace,    ///< the note becomes the beat's only note
    AddToChord, ///< the note joins the beat's notes, above the highest
};

/// How a note written by its pitch looks for a string (ADR-0503).
enum class StringProposal : std::uint8_t {
    Hand,  ///< the easiest one from where the hand is
    Caret, ///< the caret's, or else the nearest to it that reaches the note
};

/// What a note does when the strings that suit it have a note of its chord.
enum class TakenString : std::uint8_t {
    Avoid,   ///< another string within reach; far from the hand when none is
    Regroup, ///< notes of the chord go to other strings, as few as do
    Replace, ///< the note there gives way
};

/// How a note finds its string on a staff that has them (planString()).
struct StringRules {
    StringProposal proposal = StringProposal::Hand;
    TakenString taken = TakenString::Avoid;
    int string = 0;   ///< the string asked for; 0 for none
    int handFret = 0; ///< the fret the hand was asked to be at; 0 for where the music leaves it

    friend bool operator==(const StringRules&, const StringRules&) = default;
};

/// Typing a note name (ADR-0034): the note on `step`, as the staff writes it,
/// with the accidental of the measure's key (the written key on a transposing
/// instrument). `Replace` picks the octave nearest the highest note of the
/// previous beat with notes in the voice (or the staff's middle line when there
/// is none): at most three steps away, as on the staff. It replaces the notes
/// of the caret's beat (a rest becomes a note of the same duration); on the free
/// slot it adds a beat of `duration`. `AddToChord` puts the note above the
/// highest note of the beat, within an octave (on a rest or the free slot it
/// works as `Replace`). In `TypingMode::Insert`, `Replace` on a beat puts the
/// note on a new beat of `duration` before it, its octave from the beat before
/// as overwriting picks it; `AddToChord` still joins the caret's beat. On a
/// fretted staff `strings` says which string it goes on (planString()), and the
/// caret follows it. The note takes the
/// dynamic in force at the caret (see dynamicAt()). Refused on a percussion
/// staff (NoNoteNames), when the note leaves MIDI 0..127 (OutOfRange) and when
/// no string can play it (NoString).
[[nodiscard]] Entry enterPitch(const Song& song, const Caret& caret, Step step, Duration duration,
                               PitchMode mode = PitchMode::Replace,
                               TypingMode typing = TypingMode::Overwrite,
                               const StringRules& strings = {});

/// A note put where it is written (ADR-0200), as a click on a standard staff
/// puts it: `written` steps from C0 (C4 is 28, B4 34), the place on the staff,
/// with the accidental of the measure's key (the written key on a transposing
/// instrument). On the caret's beat it sounds where the beat's octave line puts
/// it. `Replace` and `AddToChord` work as for enterPitch() but keep the octave
/// written: a note joins the chord in its place among the notes, and a note
/// the chord already has changes nothing. Refused as enterPitch() is.
[[nodiscard]] Entry enterWritten(const Song& song, const Caret& caret, int written,
                                 Duration duration, PitchMode mode = PitchMode::Replace,
                                 TypingMode typing = TypingMode::Overwrite,
                                 const StringRules& strings = {});

/// Moves the caret's note by `semitones`, with the notes tied to it, spelled in
/// the measure's key and keeping its effects (a natural harmonic as
/// enterFret() does). On a fretted staff that is the note on the caret's
/// string, which keeps its string; elsewhere every note of the beat. Nothing
/// changes on a rest, the free slot or a string without a note. Refused when a
/// note would leave MIDI 0..127 (OutOfRange) or the neck (OffTheNeck).
[[nodiscard]] Entry shiftPitch(const Song& song, const Caret& caret, int semitones);

/// Moves the note on the caret's string to another string, keeping its pitch:
/// `side` is CaretMove::StringUp for the higher strings, StringDown for the
/// lower. It goes to the nearest string that way that reaches the note on the
/// neck and holds no other note on its beat, nor on the beats of the notes tied
/// to it, before and after it across barlines, which move with it. A natural
/// harmonic keeps the key it sounds: it goes to the node of the other string
/// that rings it (fret 5 of a string is fret 7 of the next higher one), or else
/// becomes an artificial one over the note its old string gave open. The caret
/// follows it. Named "Change string". Refused on a staff without a tuning
/// (NeedsStrings), on a rest, the free slot or a string without a note
/// (NothingAtCaret), when no string that way can take it (NoString) and when a
/// note tied on to a plain one is marked as a natural harmonic that the new fret
/// has no node for (NoNaturalHarmonic). Throws std::invalid_argument for another
/// `side`.
[[nodiscard]] Entry moveToString(const Song& song, const Caret& caret, CaretMove side);

/// The same to `string` itself: refused NoString when it does not reach the
/// note, and Occupied when a beat of the note has another one there. Unchanged
/// on the string the note is on.
[[nodiscard]] Entry moveToString(const Song& song, const Caret& caret, int string);

/// The caret's beat gets `duration`; nothing changes on the free slot.
[[nodiscard]] Entry setBeatDuration(const Song& song, const Caret& caret, Duration duration);

/// Delete: removes the note on the caret's string (on a percussion staff, the
/// lane's kit piece; on another staff without a tuning, every note of the beat),
/// leaving a rest when it was the last one. On a rest it
/// removes the beat, and the caret stays at its index (now the next beat or the
/// free slot). A note tied on to one removed is struck in its turn, as loud as
/// the note it held. Nothing changes on the free slot or on a string without a
/// note.
[[nodiscard]] Entry deleteAtCaret(const Song& song, const Caret& caret);

/// Removes note `note` of the caret's beat as deleteAtCaret() does ("Delete
/// note"); refused NothingAtCaret when the beat has none there.
[[nodiscard]] Entry deleteNote(const Song& song, const Caret& caret, std::size_t note);

/// Removes the caret's beat with all its notes; the caret stays at its index.
/// The notes tied on to it that no note before continues are struck.
[[nodiscard]] Entry deleteBeat(const Song& song, const Caret& caret);

/// Insert: a rest of `duration` before the caret's beat (or on the free slot);
/// the caret goes to it. A note held into that beat is struck after the rest.
[[nodiscard]] Entry insertRest(const Song& song, const Caret& caret, Duration duration);

/// Drum entry (ADR-0035): toggles the kit piece of the caret's lane on its beat.
/// Absent, it joins the beat's hits in lane order (a rest becomes a hit of the
/// same duration; the free slot gets a beat of `duration`) at the dynamic in
/// force there (see dynamicAt()); present, it goes, leaving a rest when it was
/// the last. The caret stays. Refused (NeedsDrums) on a staff that is not a
/// percussion staff.
[[nodiscard]] Entry toggleDrum(const Song& song, const Caret& caret, Duration duration);

/// A note effect that typing toggles (ADR-0037), in the form it is usually
/// written.
enum class NoteEffect : std::uint8_t {
    Tie,           ///< tied from the previous note
    Legato,        ///< hammer-on or pull-off from the previous note
    Slide,         ///< a shift slide to the next note
    Bend,          ///< a full-step bend
    Vibrato,       ///< slight vibrato
    PalmMute,      ///< palm mute
    DeadNote,      ///< a muted, percussive note
    LetRing,       ///< let ring
    Harmonic,      ///< a natural harmonic at the note's fret
    Ghost,         ///< a soft note, written in parentheses
    Accent,        ///< an accent
    Staccato,      ///< staccato
    Tenuto,        ///< tenuto; with staccato, portato (ADR-0088)
    Staccatissimo, ///< staccatissimo, which takes the place of a staccato (ADR-0094)
};
template <>
struct EnumNames<NoteEffect> {
    static constexpr auto kNames = std::to_array<std::string_view>(
        {"tie", "legato", "slide", "bend", "vibrato", "palm-mute", "dead-note", "let-ring",
         "harmonic", "ghost", "accent", "staccato", "tenuto", "staccatissimo"});
};
static_assert(namesEnd(NoteEffect::Staccatissimo));

/// Whether `effect` is a technique of strings (hammer-on or pull-off, palm
/// mute, dead note, natural harmonic), which toggleEffect() puts only on a
/// fretted staff.
[[nodiscard]] constexpr bool needsStrings(NoteEffect effect) noexcept {
    return effect == NoteEffect::Legato || effect == NoteEffect::PalmMute ||
           effect == NoteEffect::DeadNote || effect == NoteEffect::Harmonic;
}

/// Toggles `effect` on the notes the caret is on: the note on its string on a
/// fretted staff, the lane's hit on a percussion staff, every note of the beat
/// elsewhere. It goes on when any of them lacks it and off when all have it,
/// as one undo step ("Change effect"); any slide off the note counts as a
/// slide, any bend as a bend. A tie takes the pitch (and fret) of the note it
/// continues, in the beat just before: on a fretted staff its note on the same
/// string, elsewhere its note of the same pitch or its only note; the notes tied
/// on to it take that pitch too, up to a measure repeat, over which the edits of
/// single notes do not look (ADR-0394). Refused on a rest, the free slot or
/// a string without a note (NothingAtCaret), for a tie with nothing to continue
/// (NoNoteToTie) or to a pitch the string does not reach under the tuning there
/// (NoString), for a hammer-on or pull-off with no
/// earlier note of the voice on its string (NoNoteBefore), for a technique of
/// strings (needsStrings()) going on a staff without them (NeedsStrings) and for a
/// natural harmonic at a fret without a node (NoNaturalHarmonic).
[[nodiscard]] Entry toggleEffect(const Song& song, const Caret& caret, NoteEffect effect);

/// Sets the bend of the notes the caret is on (as for toggleEffect) to `curve`,
/// any form or an empty curve to remove it (ADR-0055), as one undo step
/// ("Change bend"). Nothing changes when they all have it already; refused
/// (NothingAtCaret) on a rest, the free slot or a string without a note.
[[nodiscard]] Entry setBend(const Song& song, const Caret& caret, const BendCurve& curve);

/// The bend of the first note the caret is on (as for toggleEffect); empty on
/// a rest, the free slot or a string without a note.
[[nodiscard]] BendCurve bendAtCaret(const Song& song, const Caret& caret);

/// The effects of the first note the caret is on (as for toggleEffect); the
/// defaults on a rest, the free slot or a string without a note.
[[nodiscard]] NoteEffects noteEffectsAt(const Song& song, const Caret& caret);

/// Each of these sets one effect of the notes the caret is on (as for
/// toggleEffect) to any of its kinds, as one undo step (ADR-0058). Nothing
/// changes when they all have it already; refused (NothingAtCaret, ADR-0123) on
/// a rest, the free slot or a string without a note.
///
/// setSlides() sets how the notes slide in and out ("Change slide").
[[nodiscard]] Entry setSlides(const Song& song, const Caret& caret, SlideIn in, SlideOut out);
/// How the notes slide in, each keeping how it slides out ("Change slide").
[[nodiscard]] Entry setSlideIn(const Song& song, const Caret& caret, SlideIn in);
/// How the notes slide out, each keeping how it slides in ("Change slide").
[[nodiscard]] Entry setSlideOut(const Song& song, const Caret& caret, SlideOut out);
/// Slight, wide or no vibrato ("Change vibrato").
[[nodiscard]] Entry setVibrato(const Song& song, const Caret& caret, Vibrato vibrato);
/// An accent, a marcato or neither ("Change accent").
[[nodiscard]] Entry setAccent(const Song& song, const Caret& caret, Accent accent);
/// A trill, or none with `Trill{}` ("Change trill", ADR-0090). Refused
/// (TrillTooWide) for a trill more than an octave away.
[[nodiscard]] Entry setTrill(const Song& song, const Caret& caret, Trill trill);
/// Trills each of the caret's notes to the next step up in the key of its
/// measure, at `speed` ("Change trill", ADR-0090).
[[nodiscard]] Entry setTrillToNextStep(const Song& song, const Caret& caret, NoteValue speed);
/// A mordent, an upper mordent, a turn, an inverted turn or none
/// ("Change ornament", ADR-0091).
[[nodiscard]] Entry setOrnament(const Song& song, const Caret& caret, Ornament ornament);
/// The fingers that play the caret's notes ("Change fingering", ADR-0093): one
/// for each, from the lowest note up, or one for all of them. Throws
/// std::invalid_argument for another number of fingers.
[[nodiscard]] Entry setFingering(const Song& song, const Caret& caret,
                                 std::span<const Finger> fingers);
/// The finger that plucks the caret's notes ("Change plucking finger",
/// ADR-0093). Refused (NeedsStrings) on a staff without strings.
[[nodiscard]] Entry setPluck(const Song& song, const Caret& caret, Finger finger);
/// The hand that strikes the caret's notes ("Change sticking", ADR-0478).
/// Refused (NeedsDrums) on a staff that is not of drums.
[[nodiscard]] Entry setSticking(const Song& song, const Caret& caret, Sticking sticking);
/// Where the pedal is under the caret's hi-hats ("Change hi-hat opening",
/// ADR-0508), by the rules of setRollHatPedals(). Refused (NeedsDrums) on a
/// staff that is not of drums.
[[nodiscard]] Entry setHatPedal(const Song& song, const Caret& caret, HatPedal pedal);
/// How much of the palm is on the strings of the caret's notes ("Change effect", ADR-0523),
/// or none of it. Refused (NeedsStrings) on a staff without strings.
[[nodiscard]] Entry setPalmMute(const Song& song, const Caret& caret, PalmMute palm);
/// A harmonic of `kind`, or none ("Change harmonic"): a natural harmonic at the
/// note's fret, the others an octave above the fretted note. Refused for a
/// harmonic on a staff without strings (NeedsStrings) and for a natural one at
/// a fret near no node (NoNaturalHarmonic).
[[nodiscard]] Entry setHarmonic(const Song& song, const Caret& caret, HarmonicKind kind);

/// Sets the effects of the caret's beat (ADR-0056): strum, pick stroke,
/// tremolo picking, whammy bar and bass technique, which apply to all its
/// notes, as one undo step ("Change beat effects"). Nothing changes when the
/// beat has them already or on the free slot; a rest takes only a hairpin, a
/// fermata, a slur, an octave line and the pedal (ADR-0089, ADR-0092). It is
/// refused (NothingAtCaret, ADR-0123) on the free slot, and on a rest asked for
/// more.
[[nodiscard]] Entry setBeatEffects(const Song& song, const Caret& caret,
                                   const BeatEffects& effects);

/// The effects of the caret's beat; on a rest only those a rest takes, none on
/// the free slot.
[[nodiscard]] BeatEffects beatEffectsAt(const Song& song, const Caret& caret);

/// Sets one effect of the caret's beat, `field` of its BeatEffects, to
/// `value`, its others staying as they are: setBeatEffects() with
/// beatEffectsAt() changed in that field (ADR-0123).
template <typename Value>
[[nodiscard]] Entry setBeatEffect(const Song& song, const Caret& caret, Value BeatEffects::* field,
                                  std::type_identity_t<Value> value) {
    BeatEffects effects = beatEffectsAt(song, caret);
    effects.*field = std::move(value);
    return setBeatEffects(song, caret, effects);
}

/// How the caret's chord is spread over its strings (ADR-0478): which way, by
/// what movement and when. No way takes the style and the timing with it.
[[nodiscard]] Entry setStrum(const Song& song, const Caret& caret, Strum way, StrumStyle style,
                             StrumTiming timing = {});

/// Grace note entry (ADR-0079): adds a grace note `semitones` from the caret's
/// note after the grace notes leading into its beat, `duration` long and
/// played before the beat or, with `onBeat`, on it, as one undo step ("Add
/// grace note"). The caret's note is the one on its string on a fretted staff,
/// where the grace note takes the same string; the lane's hit on a percussion
/// staff, which the grace note repeats (a flam: `semitones` does not count);
/// the highest note of the beat elsewhere. It takes that note's dynamic and is
/// spelled in the measure's key. Refused on a rest, the free slot or a string
/// without a note (NothingAtCaret), and when the grace note would leave the
/// neck (OffTheNeck) or MIDI 0..127 (OutOfRange).
[[nodiscard]] Entry addGraceNote(const Song& song, const Caret& caret, int semitones,
                                 Duration duration, bool onBeat);

/// Gives the caret's beat `count` grace notes, each as addGraceNote() makes it,
/// in place of those it has, as one undo step ("Add grace note", ADR-0478): one
/// before a drum stroke is a flam, two a drag. Refused as addGraceNote() is.
[[nodiscard]] Entry setGraceNotes(const Song& song, const Caret& caret, std::size_t count,
                                  int semitones, Duration duration, bool onBeat);

/// Removes the grace notes leading into the caret's beat, as one undo step
/// ("Remove grace notes"); nothing changes when it has none.
[[nodiscard]] Entry removeGraceNotes(const Song& song, const Caret& caret);

/// How many grace notes lead into the caret's beat; none on the free slot.
[[nodiscard]] std::size_t graceNotesAt(const Song& song, const Caret& caret);

/// The dynamic in force at the caret's beat (ADR-0047): that of the notes struck
/// at the latest start no later than the beat's, over every voice of the staff
/// and looking back through earlier measures (the loudest when several are
/// struck together; tied notes only sustain); mf before the first note.
[[nodiscard]] Dynamic dynamicAt(const Song& song, const Caret& caret);

/// Sets a dynamic at the caret (ADR-0047), as one undo step ("Change dynamic"):
/// the passage from the caret's beat to the next change of dynamic takes
/// `dynamic`. The passage starts at the first start, from the beat's on, with
/// struck notes (on a rest or the free slot, the notes after it), over every
/// voice of the staff; it runs while the notes struck at each start have the
/// loudest dynamic of that first one, through later measures. Every note struck
/// in it changes, and a tied note with the note it continues, even past its
/// end. The caret stays. Nothing changes when the passage already has the
/// dynamic; refused (NothingAtCaret) when no note follows the caret.
[[nodiscard]] Entry setDynamic(const Song& song, const Caret& caret, Dynamic dynamic);

/// Sets the per-note velocity of the notes the caret is on (as for
/// toggleEffect), along with any notes tied to them across beats and
/// barlines, as one undo step ("Change note velocity", ADR-0303). Nothing
/// changes when they all have it already; refused (NothingAtCaret) on a
/// rest, the free slot or a string without a note. Throws
/// std::invalid_argument if `velocity` is out of range for its mode.
[[nodiscard]] Entry setNoteVelocity(const Song& song, const Caret& caret, NoteVelocity velocity);

/// Sets the played start offset and length override of the attack note(s) of
/// the tied chain(s) at the caret, keeping tied continuations default `{}`
/// (ADR-0306), as one undo step ("Change note timing"). Nothing changes when
/// they already match; refused (NothingAtCaret) on a rest, the free slot or a
/// string without a note. Throws std::invalid_argument if `timing` is out of
/// range.
[[nodiscard]] Entry setNoteTiming(const Song& song, const Caret& caret, NoteTiming timing);

/// The played timing override of the attack note of the first target note at
/// the caret (walking back through any tied chain); default `{}` when none is
/// addressed.
[[nodiscard]] NoteTiming noteTimingAt(const Song& song, const Caret& caret);

/// Chord symbol entry (ADR-0080): names the caret's beat `name` (spaces
/// around it dropped), rest or not, as one undo step ("Set chord symbol"); an
/// empty name takes its chord symbol away ("Remove chord symbol"). On a staff
/// with frets the symbol gets a diagram: the frets of the beat's notes when two
/// or more have one (strings without a note not played, the grid from the nut
/// unless a fret lies past the fourth), otherwise the diagram it had. Nothing
/// changes on the free slot or when the beat has that symbol already.
[[nodiscard]] Entry setChordSymbol(const Song& song, const Caret& caret, std::string_view name);

/// The name of the chord symbol of the caret's beat; empty without one and on
/// the free slot.
[[nodiscard]] std::string chordNameAt(const Song& song, const Caret& caret);

/// Writes `text` above the caret's beat (surrounding whitespace dropped), rest
/// or not, as one undo step ("Set beat text"); an empty text takes the beat's
/// text away ("Remove beat text") (ADR-0081). Nothing changes on the free slot
/// or when the beat has that text already.
[[nodiscard]] Entry setBeatText(const Song& song, const Caret& caret, std::string_view text);

/// The text above the caret's beat; empty without one and on the free slot.
[[nodiscard]] std::string beatTextAt(const Song& song, const Caret& caret);

/// Gives the caret's beat, rest or not, `quarters` quarter staff spaces of
/// room before its column (ADR-0152), as one undo step that does not change
/// the sound ("Set room"); 0 takes its room away ("Remove room"). Nothing
/// changes on the free slot or when the beat has that room already. Throws
/// std::out_of_range outside [Beat::kMinRoom, Beat::kMaxRoom].
[[nodiscard]] Entry setRoom(const Song& song, const Caret& caret, int quarters);

/// The room of the caret's beat in quarter staff spaces; 0 on the free slot.
[[nodiscard]] int roomAt(const Song& song, const Caret& caret);

/// Gives the column the caret is in, the beats of the staves of `tracks` that
/// start in the caret's measure where its beat or free slot does, `quarters`
/// quarter staff spaces of room (ADR-0152), on one beat: the caret's; on the
/// free slot, the first starting there in the caret's staff, voices in order,
/// else the first in the staves of `tracks` in order. The room of the column's
/// other beats is taken away in the same undo step, so that the column has one
/// room ("Set room"; "Remove room" for 0, which clears the column). Nothing
/// changes when no beat starts there or the column has that room on that beat
/// alone. Throws std::out_of_range outside [Beat::kMinRoom, Beat::kMaxRoom] or
/// for a track the song does not have.
[[nodiscard]] Entry setColumnRoom(const Song& song, const Caret& caret,
                                  std::span<const std::size_t> tracks, int quarters);

/// Like setColumnRoom(), for the column of the caret's measure that starts
/// `start` whole notes into it, which the caret need not be in: the caret's
/// beat holds the room when it starts there, else the first beat starting
/// there in the caret's staff, voices in order, else in the staves of
/// `tracks` in order. The entry leaves the caret where it is.
[[nodiscard]] Entry setColumnRoom(const Song& song, const Caret& caret, const Fraction& start,
                                  std::span<const std::size_t> tracks, int quarters);

/// The room of the column the caret is in, as the layout reads it from the
/// staves of `tracks` (ADR-0152): the largest positive room of its beats, or
/// when none is positive the most negative; 0 when no beat starts there.
/// Throws std::out_of_range for a track the song does not have.
[[nodiscard]] int columnRoomAt(const Song& song, const Caret& caret,
                               std::span<const std::size_t> tracks);

/// The room of the column of the caret's measure that starts `start` whole
/// notes into it, read as columnRoomAt() reads the caret's.
[[nodiscard]] int columnRoomAt(const Song& song, const Caret& caret, const Fraction& start,
                               std::span<const std::size_t> tracks);

/// Changes the clef of the caret's staff from the caret's measure on, as one
/// undo step ("Change clef") (ADR-0087). The staff keeps its octave: on a staff
/// with an octave clef (a guitar's) the treble and bass clefs become their
/// octave forms, elsewhere the octave forms become the plain ones. The clef in
/// force before the measure removes the change. Nothing changes on a drum staff
/// or when the clef is in force there already. Throws std::invalid_argument for
/// the percussion clef.
[[nodiscard]] Entry setClef(const Song& song, const Caret& caret, Clef clef);

/// Sets a measure repeat sign on the caret's measure, as one undo step
/// (ADR-0102): `measures` 1 repeats the measure before ("Repeat measure"), 2
/// makes the caret's measure and the next repeat the two before ("Repeat two
/// measures"); the measures with the sign lose their own music. 0 takes the
/// sign away, from both measures of a two-measure repeat, and writes out the
/// music it played ("Write out measure repeat"). A note held from music that
/// goes is struck (ADR-0394). A two-measure repeat that
/// loses one of its measures to a new sign is written out. Nothing changes when
/// the sign is there already, without enough measures before (or after, for
/// two), when a measure repeated has another length, or for 0 without a sign.
/// Music written out under another tuning than where it was played finds
/// strings again (ADR-0201), refused (NoString) when a note finds none.
/// The caret goes to the measure's start. Throws std::invalid_argument for more
/// than two measures.
[[nodiscard]] Entry setMeasureRepeat(const Song& song, const Caret& caret, std::size_t measures);

/// How many measures the sign on the caret's measure repeats: 0 without one,
/// 1 or 2 (ADR-0102).
[[nodiscard]] std::size_t measureRepeatAt(const Song& song, const Caret& caret);

/// Verse `verse` (0 for the first) of the caret's staff as typed (verseText(),
/// ADR-0084).
[[nodiscard]] VerseText verseAt(const Song& song, const Caret& caret, std::size_t verse);

/// Typing a verse (ADR-0084): verse `verse` of the caret's staff becomes
/// `text` placed from measure `first` on the beats of its first voice with
/// notes (placeVerse()), what the verse held before that measure left as it
/// was, as one undo step ("Set lyrics"; "Remove lyrics" when no syllable is
/// left). The caret stays. `leftover` counts the syllables after the last note, which are
/// dropped. Nothing changes when the verse already reads so. Throws
/// std::out_of_range for a measure past the song.
struct VerseEntry {
    Entry entry{};
    std::size_t leftover = 0;
};
[[nodiscard]] VerseEntry setVerse(const Song& song, const Caret& caret, std::size_t verse,
                                  std::size_t first, std::string_view text);

/// Changes what the notes the caret is on (as for toggleEffect) and their beat
/// have, as one undo step called `name`: `change` is given the effects of each
/// of those notes in turn, with those of the beat, and on a rest once, with
/// those of no note. Nothing changes when they stay as they were; refused
/// (NothingAtCaret) on the free slot or a string without a note.
[[nodiscard]] Entry changeEffectsAt(const Song& song, const Caret& caret, std::string_view name,
                                    const std::function<void(NoteEffects&, BeatEffects&)>& change);

/// The beats in a row, over the barlines, that have a note with `effect` in
/// the caret's voice, the caret's among them: a palm-muted passage as it is
/// read. None (0 beats) when no note of the caret's beat has it.
struct EffectRun {
    std::size_t measure = 0; ///< where it starts
    std::size_t beat = 0;
    std::size_t beats = 0;

    friend bool operator==(const EffectRun&, const EffectRun&) = default;
};
[[nodiscard]] EffectRun effectRun(const Song& song, const Caret& caret, NoteEffect effect);

/// Takes `effect` off every note of effectRun(), as one undo step ("Change
/// effect"). Refused (NothingAtCaret) when there is no such passage.
[[nodiscard]] Entry removeEffectRun(const Song& song, const Caret& caret, NoteEffect effect);

/// Makes effectRun() end on the beat `last` is on, in the caret's voice, as one
/// undo step ("Change effect"): the notes up to it have `effect`, those the
/// passage had after it lose it. It never gets shorter than its first beat.
/// Only for what is written once for a passage, palm mute and let ring; throws
/// std::invalid_argument for another effect. Refused (NothingAtCaret) when
/// there is no such passage.
[[nodiscard]] Entry stretchEffectRun(const Song& song, const Caret& caret, NoteEffect effect,
                                     const Caret& last);

/// Whether the notes the caret is on (as for toggleEffect) all have `effect`,
/// in any of its forms: what the next toggle turns off. False on a rest, the
/// free slot or a string without a note.
[[nodiscard]] bool hasEffectAtCaret(const Song& song, const Caret& caret, NoteEffect effect);

/// Swaps voices `voiceA` and `voiceB` (0-based, 0 to Measure::kMaxVoices - 1) in
/// the caret's measure, keeping the caret on its voice. No-op when both voices
/// are equal or equal indexes are given. Throws std::out_of_range on invalid voice.
/// Ties over its barlines stay written, as moveVoice() leaves them too, so that
/// they join again when the measures around it are swapped as well (ADR-0394).
[[nodiscard]] Entry swapVoices(const Song& song, const Caret& at, std::size_t voiceA,
                               std::size_t voiceB);

/// Moves all beats from `fromVoice` into `toVoice` (0-based) in the caret's
/// measure and clears `fromVoice`, moving the caret to `toVoice` if it was on
/// `fromVoice`. No-op when `fromVoice` is empty or equal to `toVoice`. Refused
/// when `toVoice` has notes there, or rests with something written on them
/// (VoiceTaken), which swapVoices() keeps. Throws std::out_of_range on invalid
/// voice.
[[nodiscard]] Entry moveVoice(const Song& song, const Caret& at, std::size_t fromVoice,
                              std::size_t toVoice);

/// Clears every beat from the caret's voice in its measure, moving the caret to
/// beat 0. The notes after it held from that voice are struck (ADR-0394).
/// No-op when that voice is already empty.
[[nodiscard]] Entry clearVoice(const Song& song, const Caret& at);

} // namespace ghostnote::core
