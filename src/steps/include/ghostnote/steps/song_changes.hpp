// SPDX-License-Identifier: AGPL-3.0-or-later
// What a run of edit steps changed in a song (ADR-0232): the measures, the
// tracks, the rest of the song and the validation issues raised and cleared,
// which `edit --changes` replies with in place of the song.
#pragma once

#include <ghostnote/core/song.hpp>
#include <ghostnote/core/validation.hpp>

#include <cstddef>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

namespace ghostnote::steps {

/// Measures first to last, both included.
struct MeasureSpan {
    std::size_t first = 0;
    std::size_t last = 0;

    friend bool operator==(const MeasureSpan&, const MeasureSpan&) = default;
};

struct SongChanges {
    /// The measures of the song after whose header, or measure of a staff of a
    /// track both songs have, differs: in order, apart. When measures came or
    /// went, the span between what stayed the same at the start and at the
    /// end.
    std::vector<MeasureSpan> measures;
    /// How many measures the song had and has, when that changed.
    std::optional<std::pair<std::size_t, std::size_t>> measureCount;
    /// The tracks of the song after whose own settings changed (name,
    /// instrument, mix, mix changes, staves, clefs, tunings, capos), or that
    /// are new: in order.
    std::vector<std::size_t> tracks;
    /// How many tracks the song had and has, when that changed.
    std::optional<std::pair<std::size_t, std::size_t>> trackCount;
    /// What else changed, of "credits", "tempo", "loops" and "layout" (the
    /// layout settings and adjustments, the song's or a track's).
    std::vector<std::string_view> song;
    /// Validation's issues the song after has and the one before had not, and
    /// the other way round; each as validate() orders them.
    std::vector<core::Issue> raised;
    std::vector<core::Issue> cleared;

    [[nodiscard]] bool nothing() const noexcept {
        return measures.empty() && !measureCount && tracks.empty() && !trackCount && song.empty();
    }
};

/// What changed from `before` to `after`. Measures the two songs share
/// (ADR-0051) are compared by address, the others by value; the issues are
/// those validate() finds in each.
[[nodiscard]] SongChanges songChanges(const core::Song& before, const core::Song& after);

} // namespace ghostnote::steps
