// SPDX-License-Identifier: AGPL-3.0-or-later
// What differs between a song before and after an edit (ADR-0232): the
// measures, the tracks and which parts of them, the rest of the song and the
// validation issues raised and cleared.
//
// Every field of Track and Song is answered by one of the parts below. One
// added without a part is answered as "other", never as no change: give it a
// part in song_changes.cpp.
#pragma once

#include <ghostnote/core/song.hpp>
#include <ghostnote/core/validation.hpp>

#include <cstddef>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

namespace ghostnote::core {

/// Measures first to last, both included.
struct MeasureSpan {
    std::size_t first = 0;
    std::size_t last = 0;

    friend bool operator==(const MeasureSpan&, const MeasureSpan&) = default;
};

/// A track that changed, its measures aside.
struct TrackChange {
    std::size_t track = 0;
    /// Which parts differ, in this order: "name" (the short one too),
    /// "instrument", "icon", "playing-style", "varied-takes", "doubled",
    /// "human-touch", "smart-articulations", "staves" (how many, clefs, tunings,
    /// capos), "colour", "mix", "mix-changes", "sends", "effects", "rigs",
    /// "rig-changes", or "other" alone for a difference none of them explains.
    /// "new" alone for a track the song before had not.
    std::vector<std::string_view> parts;

    friend bool operator==(const TrackChange&, const TrackChange&) = default;
};

struct SongChanges {
    /// The measures of the song after whose header, or measure of a staff of a
    /// track both songs have, differs: in order, apart. When measures came or
    /// went, the span between what stayed the same at the start and at the
    /// end.
    std::vector<MeasureSpan> measures;
    /// How many measures the song had and has, when that changed.
    std::optional<std::pair<std::size_t, std::size_t>> measureCount;
    /// The tracks of the song after that changed or are new: in order.
    std::vector<TrackChange> tracks;
    /// How many tracks the song had and has, when that changed.
    std::optional<std::pair<std::size_t, std::size_t>> trackCount;
    /// What else changed, of "credits", "tempo", "loops", "layout" (the layout
    /// settings and adjustments, the song's or a track's), "recording",
    /// "reverb-bus", "delay-bus", "master-bus" (their effects), and "other"
    /// for songs that differ with nothing else here to say how.
    std::vector<std::string_view> song;
    /// Validation's issues the song after has and the one before had not, and
    /// the other way round; each as validate() orders them.
    std::vector<Issue> raised;
    std::vector<Issue> cleared;

    [[nodiscard]] bool nothing() const noexcept {
        return measures.empty() && !measureCount && tracks.empty() && !trackCount && song.empty();
    }
};

/// What changed from `before` to `after`. Measures the two songs share
/// (ADR-0051) are compared by address, the others by value; the issues are
/// those validate() finds in each.
[[nodiscard]] SongChanges songChanges(const Song& before, const Song& after);

} // namespace ghostnote::core
