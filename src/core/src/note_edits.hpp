// SPDX-License-Identifier: AGPL-3.0-or-later
// What the caret (entry.cpp) and the piano roll (piano_roll.cpp) share of
// their note edits (ADR-0407): moving a note to another string with those tied
// to it (ADR-0394), and the readings both take a new note's values from.
// Private to ghostnote_core.
#pragma once

#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/entry.hpp>
#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/measure.hpp>
#include <ghostnote/core/tie_chain.hpp>
#include <ghostnote/core/transpose.hpp>

#include <cstddef>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace ghostnote::core {

class Command;
class Song;
class Staff;
class Tuning;

namespace detail {

/// Where a note is stopped or touched on a string, and its harmonic there.
struct Touched {
    int fret = 0;
    Harmonic harmonic;
};

/// The semitones over its open string natural harmonic `harmonic` rings; none
/// for the other kinds and where the string has no node.
[[nodiscard]] std::optional<int> naturalPartial(const Harmonic& harmonic);

/// Where string `string` of `tuning` rings the key of `note`, a fretted note
/// that rings natural partial `partial` (naturalPartial()): at the node nearest
/// its fret that sounds it, or else as an artificial harmonic over a note
/// fretted as high as its open string (ADR-0196). None when the neck has neither.
[[nodiscard]] std::optional<Touched> sameHarmonicOn(const Tuning& tuning, int capo, int string,
                                                    const Note& note, int partial);

/// Moves the note on `caret`'s string, and the notes tied with it, to the
/// `strings`-th string (`< 0` higher, `> 0` lower) that plays its pitch and
/// is free on every beat of the chain, keeping each chord from the highest
/// string down, as one undo step named `name`; the caret follows the note.
/// A natural harmonic keeps the key it sounds (ADR-0196): it goes to the node
/// of the other string that rings it, or becomes an artificial one there.
/// `caret` is clamped. Unchanged for 0 strings; refused NeedsStrings on a staff
/// without strings, NothingAtCaret with no note on the caret's string,
/// NoString when no string is free (or the chain crosses a tuning change,
/// ADR-0201) and NoNaturalHarmonic when a note tied on to one that rings none
/// carries a natural harmonic of its own and the new fret has no node for it.
[[nodiscard]] Entry moveChainToString(const Song& song, const Caret& caret, int strings,
                                      std::string_view name);

/// The same to `string` itself: Occupied when a beat of the chain has another
/// note there.
[[nodiscard]] Entry moveChainOnString(const Song& song, const Caret& caret, int string,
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

/// The interval back: `interval` downwards.
[[nodiscard]] constexpr Interval inverse(Interval interval) noexcept {
    return Interval{.steps = -interval.steps, .semitones = -interval.semitones};
}

/// No change, the caret at `caret`.
[[nodiscard]] inline Entry unchanged(const Caret& caret) {
    return Entry{.command = nullptr, .caret = caret};
}

/// The edit is not made, for `why` (ADR-0180).
[[nodiscard]] inline Entry refuse(const Caret& caret, Refusal why) {
    return Entry{.command = nullptr, .caret = caret, .refused = why};
}

/// The entry of `commands`, each named `name`: the measures one edit changed,
/// as one undo step; unchanged when there are none.
[[nodiscard]] Entry entryOf(std::vector<std::unique_ptr<Command>> commands, std::string_view name,
                            const Caret& caret);

} // namespace detail

} // namespace ghostnote::core
