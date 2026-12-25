// SPDX-License-Identifier: AGPL-3.0-or-later
// Retuning (ADR-0046): a fretted staff takes another tuning or capo, keeping
// either the pitches its notes sound or the frets its tablature shows, for the
// whole staff or from a measure on (ADR-0201).
#pragma once

#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tuning.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>

namespace ghostnote::core {

/// What a retuned staff keeps.
enum class Retune : std::uint8_t {
    Pitches, ///< the music sounds the same; its notes find strings and frets that play it
    Frets,   ///< the tablature stays; its notes sound what their frets play now
};

/// Staff `staff` of track `track` to take `tuning` with a capo at fret `capo`.
struct Retuning {
    std::size_t track = 0;
    std::size_t staff = 0;
    Tuning tuning = Tuning::standardGuitar();
    int capo = 0;
    Retune keep = Retune::Pitches;
};

/// One undo step, "Change tuning", that retunes as `what` says (ADR-0046), or
/// nullptr when the staff already has that tuning and capo. The tuning is the
/// staff's own, in force until its first change (ADR-0201): the measures from
/// there on keep theirs, and only a new capo, which every measure shares,
/// moves their notes. A tuning of another number of strings drops the
/// changes, and every measure takes it.
///
/// Keeping the pitches, each note keeps its string when its fret there is on
/// the neck, else takes the nearest free string that plays it, as transposing
/// does (a note on a string the tuning lacks too). Keeping the frets, each
/// note sounds its fret on its string's new open pitch above the capo, spelled
/// in the key of its measure; notes on unchanged strings stay as they were.
/// Either way a tie is cut where its notes end up on two strings or two
/// pitches: the later note is struck (ADR-0394).
///
/// Throws std::out_of_range for a missing track or staff, and
/// std::invalid_argument for a staff without strings, a capo outside
/// 0..Tuning::kMaxFret, or a note the new tuning cannot play: no free string
/// for its pitch, or (keeping the frets) its string missing, its fret past the
/// neck or its pitch above MIDI 127 (an UnplayableNote).
[[nodiscard]] std::unique_ptr<Command> makeRetune(const Song& song, const Retuning& what,
                                                  int* changedNotes = nullptr);

/// The strings of staff `staff` of track `track` retuned to `tuning` from
/// measure `measure` until the next change (ADR-0201), or the change there
/// taken away when `tuning` is none.
struct TuningChange {
    std::size_t track = 0;
    std::size_t staff = 0;
    std::size_t measure = 0;
    std::optional<Tuning> tuning{};
    Retune keep = Retune::Pitches;
};

/// One undo step, "Change tuning", that changes the tuning as `what` says
/// (ADR-0201), or nullptr when nothing changes. The measures from
/// `what.measure` to the next change take the tuning, keeping their notes'
/// pitches or frets as makeRetune() does; the tuning in force before the
/// measure, or none, takes the change there away and they go back to that
/// tuning. At the first measure it is makeRetune() with the staff's capo, and
/// none changes nothing.
///
/// Throws std::out_of_range for a missing track, staff or measure, and
/// std::invalid_argument for a staff without strings, a tuning of another
/// number of strings than the staff's, or a note the tuning cannot play, as
/// makeRetune() does.
[[nodiscard]] std::unique_ptr<Command> makeTuningChange(const Song& song, const TuningChange& what,
                                                        int* changedNotes = nullptr);

/// Replaces a written measure. Its notes already use the tuning written in it.
/// If the effective tuning changes, the following measures up to the next
/// tuning mark keep their pitches and find new frets, in the same undo step.
/// A note after it held from one that is gone is struck (ADR-0394); the ties
/// written in the measure stay as they are.
/// A tuning written in the first measure becomes the staff's starting tuning.
[[nodiscard]] std::unique_ptr<Command> replaceWrittenMeasure(const Song& song, std::size_t track,
                                                             std::size_t staff, std::size_t measure,
                                                             Measure content);

} // namespace ghostnote::core
