// SPDX-License-Identifier: AGPL-3.0-or-later
// Measures in the compact notation of `ghostnote-cli read` (ADR-0231): one
// line per measure and staff in the terms of the edit steps, which the write
// step reads back into the same measure. The chat's read tool and
// `ghostnote-cli read` print it; `find` prints the beats it matches in it.
#pragma once

#include <ghostnote/core/measure.hpp>
#include <ghostnote/core/song.hpp>

#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ghostnote::steps {

/// A staff's measure: what a line of the notation writes.
struct StaffMeasure {
    std::size_t track = 0;
    std::size_t staff = 0;
    std::size_t measure = 0;
};

/// A staff as the write step names it: its track, and ".1" after it for the
/// second staff of a track ("0", "2.1").
[[nodiscard]] std::string staffName(std::size_t track, std::size_t staff);

/// The content of a staff's measure in the notation: its clef, tuning and
/// simile changes, then its voices separated by "|", each its beats in order
/// with a duration and a dynamic written where they change. Empty for an empty
/// measure.
[[nodiscard]] std::string measureText(const core::Song& song, const StaffMeasure& at);

/// The measure `text` writes at `at`: the inverse of measureText(), so that
/// parseMeasureText(song, at, measureText(song, at)) equals the measure.
/// Throws StepSyntaxError (edit_steps.hpp) for text that is not the notation,
/// naming the word and what it should be.
[[nodiscard]] core::Measure parseMeasureText(const core::Song& song, const StaffMeasure& at,
                                             std::string_view text);

/// One beat of a voice as measureText() writes it, after its duration and its
/// dynamic when not mf: what find prints for a beat it matches.
[[nodiscard]] std::string beatText(const core::Song& song, const StaffMeasure& at,
                                   std::size_t voice, std::size_t beat);

/// The marks of a note and of a beat the notation writes, by name ("pm",
/// "b", "cresc"), with the dynamics and "grace": what find --technique takes.
[[nodiscard]] std::span<const std::string_view> markNames() noexcept;

/// Whether the beat or one of its notes holds `mark`, one of markNames().
[[nodiscard]] bool hasMark(const core::Beat& beat, std::string_view mark);

/// The beat a tempo counts in just before `offset` into measure `m`: the last
/// tempo change before it, or the song's own tempo. A tempo step that names
/// no beat counts in it, so read names the beat only where a change counts in
/// another.
[[nodiscard]] core::Duration beatUnitBefore(const core::Song& song, std::size_t m,
                                            const core::Fraction& offset);

/// The measures and tracks read.
struct ReadRange {
    std::size_t first = 0;
    std::size_t last = 0;              // inclusive
    std::vector<std::size_t> tracks{}; // in order; every track when empty
};

/// What `read` prints for `range`, each line an edit step: the open strings
/// of the fretted staves read and the song's tempo, then for each measure what
/// its header holds (the time and key where they change, and at the first
/// measure read unless they are 4/4 and C major; feel, tempo changes,
/// repeats, endings, signs, jumps, barline, section, the tracks' mix changes)
/// and a write step for each staff. Run on a song with the same tracks and as
/// many measures, empty, they give the measures read.
[[nodiscard]] std::vector<std::string> readLines(const core::Song& song, const ReadRange& range);

} // namespace ghostnote::steps
