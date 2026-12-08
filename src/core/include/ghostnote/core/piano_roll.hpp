// SPDX-License-Identifier: AGPL-3.0-or-later
// Piano roll editing (ADR-0005, ADR-0196): written-grid note placement, move,
// resize, removal, and fretted string shifting as single undoable commands.
#pragma once

#include <ghostnote/core/duration.hpp>
#include <ghostnote/core/entry.hpp>
#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/song.hpp>

#include <cstddef>
#include <optional>
#include <vector>

namespace ghostnote::core {

/// Written address of a note in a song's voice.
struct RollNoteRef {
    std::size_t track = 0;
    std::size_t staff = 0;
    std::size_t measure = 0;
    std::size_t voice = 0;
    std::size_t beat = 0;
    std::size_t note = 0;

    friend bool operator==(const RollNoteRef&, const RollNoteRef&) = default;
};

/// Written position inside a song's voice: measure and offset in whole notes.
struct RollPlace {
    std::size_t track = 0;
    std::size_t staff = 0;
    std::size_t measure = 0;
    std::size_t voice = 0;
    Fraction offset{};

    friend bool operator==(const RollPlace&, const RollPlace&) = default;
};

/// Decomposes an exact positive `length` in whole notes into valid written
/// `Duration`s whose lengths sum to `length`. Preserves `preferred` when
/// `preferred->length() == length` (including tuplets and dotted values);
/// returns empty when `length <= 0` or `length` cannot be written as valid
/// durations on the written grid.
[[nodiscard]] std::vector<Duration>
splitIntoDurations(const Fraction& length, std::optional<Duration> preferred = std::nullopt);

/// Adds a note of `midiKey` and `duration` at `place` ("Add note").
///
/// Slices across measure barlines with `tiedFromPrevious` continuations,
/// stopping cleanly at song end. Inside each measure, fills leading gaps with
/// exact rests, splits rests around `[start, end)`, and joins an existing
/// sounded beat's chord when landing at its exact start and duration. Refuses
/// cleanly when `midiKey` is outside MIDI `0..127`, when landing inside an
/// incompatible sounded beat, or when no reachable free string can play it on a
/// fretted staff.
[[nodiscard]] Entry addRollNote(const Song& song, const RollPlace& place, int midiKey,
                                Duration duration,
                                std::optional<int> preferredString = std::nullopt);

/// Removes the note at `ref` and any tied continuation notes across subsequent
/// beats and measures ("Delete note"). Turns a beat into a rest of the same
/// duration when its last note is removed so later beats keep their offsets.
/// Refuses `Refusal::NothingAtCaret` when `ref` points to no note.
[[nodiscard]] Entry removeRollNote(const Song& song, const RollNoteRef& ref);

/// Moves the note at `ref` (and any tied continuation chain) to
/// `(toMeasure, toOffset)` at `toMidiKey` in one undo step ("Move note").
/// Preserves effects (clearing `tiedFromPrevious` on the moved attack) and
/// single-beat duration/tuplet when untied. On fretted staves, keeps the string
/// when finger-locked (`Refusal::OffTheNeck` / `Refusal::NoString` if
/// unreachable or occupied), otherwise keeps the string when reachable, else
/// chooses the free reachable string nearest the local hand fret position
/// (ADR-0196). Returns no-op (`command == nullptr`) when unchanged.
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
/// Updates `caret.string` to the new string.
[[nodiscard]] Entry shiftNoteString(const Song& song, const Caret& caret, int deltaString);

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

} // namespace ghostnote::core
