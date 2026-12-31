// SPDX-License-Identifier: AGPL-3.0-or-later
// Piano roll editing (ADR-0005, ADR-0196): written-grid note placement, move,
// resize, removal, and fretted string shifting as single undoable commands.
#pragma once

#include <ghostnote/core/duration.hpp>
#include <ghostnote/core/duration_split.hpp>
#include <ghostnote/core/edit_names.hpp>
#include <ghostnote/core/entry.hpp>
#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/percussion.hpp>
#include <ghostnote/core/refusal.hpp>
#include <ghostnote/core/song.hpp>

#include <compare>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace ghostnote::core {

/// Written address of a note in a song's voice. Ordered as the song is written.
struct RollNoteRef {
    std::size_t track = 0;
    std::size_t staff = 0;
    std::size_t measure = 0;
    std::size_t voice = 0;
    std::size_t beat = 0;
    std::size_t note = 0;

    friend auto operator<=>(const RollNoteRef&, const RollNoteRef&) = default;
};

/// The note `ref` names; null when the song has none there.
[[nodiscard]] const Note* noteAt(const Song& song, const RollNoteRef& ref) noexcept;

/// The caret on the note `ref` names, one the song has: on its string or drum
/// lane.
[[nodiscard]] Caret caretOn(const Song& song, const RollNoteRef& ref);

/// Written position inside a song's voice: measure and offset in whole notes.
struct RollPlace {
    std::size_t track = 0;
    std::size_t staff = 0;
    std::size_t measure = 0;
    std::size_t voice = 0;
    Fraction offset{};

    friend bool operator==(const RollPlace&, const RollPlace&) = default;
};

/// Adds a note of `midiKey` and `duration` at `place` ("Add note").
///
/// Slices across measure barlines with `tiedFromPrevious` continuations,
/// stopping cleanly at song end. Inside each measure, fills leading gaps with
/// exact rests, splits rests around `[start, end)`, and joins an existing
/// sounded beat's chord when landing at its exact start and duration. Refuses
/// cleanly when `midiKey` is outside MIDI `0..127`, when landing inside an
/// incompatible sounded beat, or when no reachable free string can play it on a
/// fretted staff. `stroke` is how a drum on that key of its kit is written
/// (DrumKeys); 0 for the key itself.
[[nodiscard]] Entry addRollNote(const Song& song, const RollPlace& place, int midiKey,
                                Duration duration,
                                std::optional<int> preferredString = std::nullopt,
                                std::uint8_t stroke = 0);

/// A note after an edit of several: where it is, the string or drum lane it is
/// on, as Caret::string counts them, and the key it is written with.
struct PlacedNote {
    RollNoteRef ref{};
    int string = 1;
    int key = 0;

    /// The caret on it.
    [[nodiscard]] Caret caret() const {
        return {.track = ref.track,
                .staff = ref.staff,
                .measure = ref.measure,
                .voice = ref.voice,
                .beat = ref.beat,
                .string = string};
    }

    friend bool operator==(const PlacedNote&, const PlacedNote&) = default;
};

/// What an edit of a group of notes comes to: one undo step and where the
/// notes are after it, or why the song cannot take it. A refused edit changes
/// nothing.
struct NoteGroupEdit {
    std::unique_ptr<Command> command{}; ///< nullptr when nothing changes
    std::vector<PlacedNote> notes{};    ///< each note given, in that order; empty when refused
    std::optional<Refusal> refused{};
};

// The edits of a group of notes: one rule for the score, the piano roll and
// the command line, and for the preview of a drag as for its end. The notes
// may be of several voices, staves and tracks. A note tied to others is one
// with them, whichever of them is named, and one named twice is edited once.
// Refused NothingAtCaret when no note is given or one of them names none.

/// How far the place `toOffset` of measure `toMeasure` is from the start of the
/// note at `from`, in whole notes; negative when it comes before.
[[nodiscard]] Fraction writtenDistance(const Song& song, const RollNoteRef& from,
                                       std::size_t toMeasure, const Fraction& toOffset);

/// Moves the notes `by` whole notes and `semitones`, all at once: none is in
/// the way of another. A note joins the chord that starts where it lands and
/// lasts as long, and else lands on rests alone: Refusal::Occupied when it
/// meets another note, or its own key there. It fits whole before the end of
/// the song and any measure repeat, or is refused (NoRoom). It keeps its
/// length, tuplet and effects, and its string while that reaches the pitch
/// (NoString or OffTheNeck when its finger is chosen and it does not), else
/// takes the free string the staff would write it on (ADR-0503); a natural harmonic is
/// refused a fret without one (NoNaturalHarmonic). A beat whose every note
/// moves goes whole, with its effects, text and lyrics; a text where it lands
/// is kept, before its own.
[[nodiscard]] NoteGroupEdit moveNotes(const Song& song, std::span<const RollNoteRef> notes,
                                      const Fraction& by, int semitones,
                                      std::string_view name = edit_names::kMoveNote);

/// Makes each of the drum notes, where it is, the plain stroke of `key`, by the
/// rules of moveNotes(): a stroke named apart from the key it sounds, such as a
/// half-open hi-hat, is that no more, even when `key` is the one it sounds
/// already.
[[nodiscard]] NoteGroupEdit restrikeNotes(const Song& song, std::span<const RollNoteRef> notes,
                                          int key);

/// Copies the notes to `by` whole notes from them, by the rules of
/// moveNotes(); `notes` are the copies. What a beat carries besides its notes
/// is not copied.
[[nodiscard]] NoteGroupEdit copyNotes(const Song& song, std::span<const RollNoteRef> notes,
                                      const Fraction& by);

/// Notes copied to be pasted later, whatever becomes of the song meanwhile
/// (ADR-0487).
struct NoteClip {
    Song from{};                      ///< the song as it was; its measures are shared with it
    std::vector<RollNoteRef> notes{}; ///< in the order of the song
    RollPlace start{};                ///< of the first of them
    Fraction length{};                ///< to the end of the last, in whole beats
};

/// The notes, copied; none when `notes` is empty or one of them names none.
[[nodiscard]] std::optional<NoteClip> clipNotes(const Song& song,
                                                std::span<const RollNoteRef> notes);

/// Copies the notes of `clip` into the song, the first to `to`, whose offset
/// may go past its measure. They keep their voices, and those of one staff go
/// to the staff of `to`; by the rules of moveNotes() otherwise, but that what
/// they meet where they land goes, down to a chord they join. Refused
/// NothingAtCaret when the notes are not for an instrument of that kind.
[[nodiscard]] NoteGroupEdit pasteNotes(const Song& song, const NoteClip& clip, const RollPlace& to);

/// Makes each of the notes as long as `length` says, above zero, for the length
/// it has. One that meets another note, or the end of the song, grows as far
/// as there; the notes of a chord that end together grow together.
[[nodiscard]] NoteGroupEdit resizeNotesEach(const Song& song, std::span<const RollNoteRef> notes,
                                            const std::function<Fraction(const Fraction&)>& length);

/// `length` made `steps` written values longer, or shorter (`< 0`), along
/// EditSession::kInputValues, with its dots and tuplet. A length that no one
/// duration writes, or with no value that far, goes by eighths instead, no
/// shorter than a 64th or than it already is.
[[nodiscard]] Fraction steppedLength(const Fraction& length, int steps);

/// resizeNotesEach() that makes all of them `by` whole notes longer, or shorter,
/// down to a 64th.
[[nodiscard]] NoteGroupEdit resizeNotes(const Song& song, std::span<const RollNoteRef> notes,
                                        const Fraction& by);

/// Takes the notes away, each from the one named to the last tied on to it. A
/// beat left without notes is a rest, so that nothing after it moves. `notes`
/// comes back empty.
[[nodiscard]] NoteGroupEdit removeNotes(const Song& song, std::span<const RollNoteRef> notes);

/// Moves the notes `strings` strings down (up when negative), as
/// shiftNoteString() moves one. Those no string that way can play stay;
/// refused only when none moves.
[[nodiscard]] NoteGroupEdit shiftNotesToString(const Song& song, std::span<const RollNoteRef> notes,
                                               int strings);

/// moveNotes() with each note `strings` strings down (`< 0` up) from the one it
/// is on, for a drag that goes along the song and across the strings
/// (ADR-0487). Unlike shiftNotesToString() it goes to that string and no other,
/// all the notes or none: refused Occupied when another note is on it,
/// OffTheNeck when it does not play the pitch, NoString when there is none and
/// NeedsStrings on a staff without them. With 0 `semitones` a natural harmonic
/// keeps the key it sounds, as shiftNoteString() does. A drum that goes to
/// another key is written as `strokes` says of it.
[[nodiscard]] NoteGroupEdit moveNotesAcross(const Song& song, std::span<const RollNoteRef> notes,
                                            const Fraction& by, int semitones, int strings,
                                            const DrumKeys& strokes = {});

/// removeNotes() of one note. Throws std::out_of_range for a measure or voice
/// the song has not.
[[nodiscard]] Entry removeRollNote(const Song& song, const RollNoteRef& ref);

/// moveNotes() of one note, to `(toMeasure, toOffset)` at `toMidiKey`. Throws
/// std::out_of_range for a place outside the song or the measure.
[[nodiscard]] Entry moveRollNote(const Song& song, const RollNoteRef& ref, std::size_t toMeasure,
                                 const Fraction& toOffset, int toMidiKey);

/// Resizes the note at `ref` to `newDuration` in one undo step ("Resize note").
/// Shortening fills the freed tail with exact rests so later beats never shift;
/// lengthening consumes following rests and creates cross-barline ties,
/// stopping cleanly before any following sounded note in the voice. Returns
/// no-op (`command == nullptr`) when already that duration or blocked.
[[nodiscard]] Entry resizeRollNote(const Song& song, const RollNoteRef& ref, Duration newDuration);

/// Resizes the note at `ref` to `newLength` in whole notes ("Resize note").
/// Throws `std::invalid_argument` unless `newLength > 0`.
[[nodiscard]] Entry resizeRollNote(const Song& song, const RollNoteRef& ref,
                                   const Fraction& newLength);

/// Shifts the fretted note at `caret` (and any notes tied to it across beats
/// and barlines) to the next reachable unoccupied string in the direction of
/// `deltaString` (`< 0` for higher-pitched strings, `> 0` for lower-pitched
/// strings, `0` for no-op) in one undo step ("Move note to another string").
/// A natural harmonic keeps the key it sounds, as in moveToString(). Updates
/// `caret.string` to the new string.
[[nodiscard]] Entry shiftNoteString(const Song& song, const Caret& caret, int deltaString);

/// Gives each note its velocity, over the whole tie chain it belongs to
/// (ADR-0303), in one undo step named `name`. The last value given to a chain
/// is the one it takes; a note in a measure repeat is the one repeated, and one
/// that is not there is passed over. No-op when every note has its velocity;
/// refused NothingAtCaret when there is no note. Throws std::invalid_argument
/// for a velocity out of range for its mode.
[[nodiscard]] Entry
setRollNoteVelocities(const Song& song, std::span<const std::pair<RollNoteRef, NoteVelocity>> notes,
                      std::string_view name = edit_names::kChangeNoteVelocity);

/// Gives each note its played timing (ADR-0306), on the note struck of its tie
/// chain, by the rules of setRollNoteVelocities().
[[nodiscard]] Entry setRollNoteTimings(const Song& song,
                                       std::span<const std::pair<RollNoteRef, NoteTiming>> notes,
                                       std::string_view name = edit_names::kChangeNoteTiming);

/// Puts the hi-hat's pedal under each note (ADR-0508), its stroke with it
/// (setHatPedal()), by the rules of setRollNoteVelocities(). A note that is no
/// hi-hat struck with a stick is passed over.
[[nodiscard]] Entry setRollHatPedals(const Song& song,
                                     std::span<const std::pair<RollNoteRef, HatPedal>> notes,
                                     std::string_view name = edit_names::kChangeHatPedal);

/// Sets the per-note velocity of the note at `ref` (and any tied chain it
/// belongs to) to `velocity` in one undo step ("Change note velocity",
/// ADR-0303). Returns no-op (`command == nullptr`) when unchanged; refuses
/// `Refusal::NothingAtCaret` when `ref` points to no note. Throws
/// `std::invalid_argument` if `velocity` is out of range for its mode.
[[nodiscard]] Entry setRollNoteVelocity(const Song& song, const RollNoteRef& ref,
                                        NoteVelocity velocity);

/// Sets the played timing override of the attack note of `ref`'s tied chain,
/// keeping any tied continuations default `{}` (ADR-0306), in one undo step
/// ("Change note timing"). Returns no-op (`command == nullptr`) when unchanged;
/// refuses `Refusal::NothingAtCaret` when `ref` points to no note. Throws
/// `std::invalid_argument` if `timing` is out of range.
[[nodiscard]] Entry setRollNoteTiming(const Song& song, const RollNoteRef& ref, NoteTiming timing);

/// Parameters for `quantizePlayedStarts()` (ADR-0372): grid spacing in whole
/// notes, blend `strength` (`0..1`), and triplet `swing` (`0..1`, shifting odd
/// grid subdivisions up to 2:1 triplet feel).
struct QuantizeOptions {
    Fraction grid{1, 16};
    double strength = 1.0;
    double swing = 0.0;

    friend bool operator==(const QuantizeOptions&, const QuantizeOptions&) = default;
};

/// Quantizes played attack starts (`NoteEffects::timing.startOffset`) of the
/// addressed notes onto `options.grid` without altering written notation or
/// `playedLength` (ADR-0306, ADR-0372), in one undo step ("Quantize played
/// starts"). Resolves tied chains back to their attack notes and deduplicates in
/// canonical note order. Returns no-op (`command == nullptr`) when `refs` is
/// empty, `options.strength == 0`, or no attack start changes; refuses
/// `Refusal::NothingAtCaret` when non-empty `refs` addresses no valid note.
/// Throws `std::invalid_argument` when options are out of range.
[[nodiscard]] Entry quantizePlayedStarts(const Song& song, std::span<const RollNoteRef> refs,
                                         QuantizeOptions options = {});

/// Parameters for `humanizeRollNotes()` (ADR-0372): overall `amount` (`0..1`),
/// peak timing scatter in 480-ppqn ticks, peak MIDI velocity scatter, and PRNG
/// `seed` for deterministic per-note variation.
struct HumanizeOptions {
    double amount = 0.35;
    int maxTimingTicks = 24;
    int maxVelocityDelta = 16;
    std::uint64_t seed = 0;

    friend constexpr bool operator==(const HumanizeOptions&,
                                     const HumanizeOptions&) noexcept = default;
};

/// Adds deterministic, bounded timing and velocity variation to the addressed
/// notes without altering written notation or `playedLength` (ADR-0303,
/// ADR-0306, ADR-0372), in one undo step ("Humanize notes"). Resolves tied
/// chains to canonical attack notes before seeding so input order never
/// affects the result; applies timing shifts to attack notes only and velocity
/// deltas across each full tied chain. Returns no-op (`command == nullptr`)
/// when `refs` is empty, `options.amount == 0`, both maxima are zero, or no
/// note changes; refuses `Refusal::NothingAtCaret` when non-empty `refs`
/// addresses no valid note. Throws `std::invalid_argument` when options are
/// out of range.
[[nodiscard]] Entry humanizeRollNotes(const Song& song, std::span<const RollNoteRef> refs,
                                      HumanizeOptions options = {});

} // namespace ghostnote::core
