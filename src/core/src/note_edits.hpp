// SPDX-License-Identifier: AGPL-3.0-or-later
// The note edits the caret (entry.cpp) and the piano roll (piano_roll.cpp)
// share (ADR-0407): each resolves what it points at to notes, and this module
// takes them to their tie chains (ADR-0394) and makes the edit once over each
// chain. Also the readings both take a new note's values from. Private to
// ghostnote_core.
#pragma once

#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/entry.hpp>
#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/measure.hpp>
#include <ghostnote/core/tie_chain.hpp>
#include <ghostnote/core/transpose.hpp>

#include <cstddef>
#include <optional>
#include <span>
#include <string_view>
#include <variant>
#include <vector>

namespace ghostnote::core {

class Song;
class Staff;

namespace detail {

/// The voice of a staff whose notes an edit reaches.
struct NoteVoice {
    std::size_t track = 0;
    std::size_t staff = 0;
    std::size_t voice = 0;
};

/// A per-note value set over whole tie chains: the velocity every note of a
/// chain plays with (ADR-0303), or the played timing of the note struck, its
/// tied notes keeping none (ADR-0306). A new per-note value is a new
/// alternative here and nowhere else.
using NoteEdit = std::variant<NoteVelocity, NoteTiming>;

/// The undo step `edit` is named: "Change note velocity", "Change note timing".
[[nodiscard]] std::string_view undoName(const NoteEdit& edit) noexcept;

/// Makes `edit` on the tie chain of each note of `notes`, notes of voice
/// `where`, each chain once however many of its notes are named, as one undo
/// step named undoName(): one ReplaceMeasure per measure that changes, grouped
/// when there are more. Unchanged (no command) when every note already has
/// the value; refused NothingAtCaret when `notes` is empty. `caret` is the
/// caret the entry returns. Copies only the measures that change.
[[nodiscard]] Entry editChains(const Song& song, NoteVoice where, std::span<const TiePlace> notes,
                               const NoteEdit& edit, const Caret& caret);

/// Moves the note on `caret`'s string, and the notes tied with it, to the
/// `strings`-th string (`< 0` higher, `> 0` lower) that plays its pitch and
/// is free on every beat of the chain, keeping each chord from the highest
/// string down, as one undo step named `name`; the caret follows the note.
/// A natural harmonic is touched at its new fret. `caret` is clamped.
/// Unchanged for 0 strings; refused NeedsStrings on a staff without strings,
/// NothingAtCaret with no note on the caret's string, NoString when no
/// string is free (or the chain crosses a tuning change, ADR-0201) and
/// NoNaturalHarmonic when the new fret has no natural harmonic.
[[nodiscard]] Entry moveChainToString(const Song& song, const Caret& caret, int strings,
                                      std::string_view name);

/// Moves `harmonic` from `fromFret` to `toFret`. For a natural harmonic, shifts
/// `fretTenths` by `(toFret - fromFret) * 10` and returns `std::nullopt` when
/// the resulting fret has no natural harmonic node (`Refusal::NoNaturalHarmonic`).
/// Other harmonic kinds are returned unchanged.
[[nodiscard]] std::optional<Harmonic> movedHarmonic(Harmonic harmonic, int fromFret, int toFret);

/// The note of `beat` on string `string`, null when there is none.
[[nodiscard]] const Note* noteOnString(const Beat& beat, int string) noexcept;

/// The loudest dynamic of the notes struck in `notes`; tied notes only sustain.
[[nodiscard]] std::optional<Dynamic> struckDynamic(const std::vector<Note>& notes) noexcept;

/// The dynamic in force at `until` in measure `measure` of `staff`, the one
/// a new note there takes: the loudest struck at the latest start at or
/// before it, over every voice, looking back through earlier measures; MF
/// before any.
[[nodiscard]] Dynamic dynamicInForce(const Staff& staff, std::size_t measure,
                                     const Fraction& until);

/// `value / divisor` rounded down (`divisor > 0`).
[[nodiscard]] constexpr int floorDiv(int value, int divisor) noexcept {
    const int quotient = value / divisor;
    return quotient * divisor > value ? quotient - 1 : quotient;
}

/// The interval from the sound to the written note of an instrument written
/// `offset` semitones above its sound: a major second for 2, an octave for 12.
[[nodiscard]] Interval writtenInterval(int offset) noexcept;

/// The interval back: `interval` downwards.
[[nodiscard]] constexpr Interval inverse(Interval interval) noexcept {
    return Interval{.steps = -interval.steps, .semitones = -interval.semitones};
}

/// What a rest keeps of `effects`: a hairpin, a fermata, a slur, an octave
/// line and the pedal going on over it (ADR-0078, ADR-0085, ADR-0086,
/// ADR-0089, ADR-0092).
[[nodiscard]] BeatEffects restEffects(const BeatEffects& effects);

/// No change, the caret at `caret`.
[[nodiscard]] inline Entry unchanged(const Caret& caret) {
    return Entry{.command = nullptr, .caret = caret};
}

/// The edit is not made, for `why` (ADR-0180).
[[nodiscard]] inline Entry refuse(const Caret& caret, Refusal why) {
    return Entry{.command = nullptr, .caret = caret, .refused = why};
}

} // namespace detail

} // namespace ghostnote::core
