// SPDX-License-Identifier: AGPL-3.0-or-later
// The tempo changes a file gives, settled by one rule for every format
// (ADR-0393), as a track's mix changes are (ADR-0297).
#pragma once

#include <ghostnote/core/duration.hpp>
#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/tempo.hpp>

#include <cstddef>
#include <optional>
#include <span>
#include <vector>

namespace ghostnote::core {

class Song;

/// A tempo change as a file gives it, before settleTempoChanges() makes it the
/// song's.
struct ReadTempo {
    std::size_t measure = 0;
    Fraction offset{}; ///< whole notes into the measure
    /// Beats of `beatUnit` a minute as the file writes them, in range or not.
    /// None for a gradual change that names no tempo of its own: it starts
    /// from the tempo in force there.
    std::optional<double> bpm{};
    Duration beatUnit{};
    bool gradual = false; ///< moves on to the next change's tempo (ADR-0082)

    friend bool operator==(const ReadTempo&, const ReadTempo&) = default;
};

/// A settled tempo change and the measure it belongs to.
struct PlacedTempo {
    std::size_t measure = 0;
    TempoChange change{};

    friend bool operator==(const PlacedTempo&, const PlacedTempo&) = default;
};

/// The tempo changes a file gives, settled for the song.
struct SettledTempos {
    Tempo start{}; ///< the song's start tempo, set by a change at the very start
    /// In order of place, at most one per place: each measure's in ascending
    /// offsets, as MeasureHeader::tempoChanges holds them.
    std::vector<PlacedTempo> changes{};
    /// The measures of tempos outside the range a tempo holds (Tempo::inRange()),
    /// clamped to the nearest the song holds. In order, a measure once for
    /// each such tempo.
    std::vector<std::size_t> clamped{};
    /// The measures of tempos that are no speed (zero, negative or not a
    /// number), dropped. In order, a measure once for each.
    std::vector<std::size_t> dropped{};
};

/// Settles `read`, the tempo changes a file gives `song` (whose measures are in
/// place), in the order the file gives them; one rule for every format:
///
/// - one at the very start of the first measure sets the song's start tempo
///   (ADR-0042); a gradual one sets it and stays, moving on from there;
/// - one elsewhere outside the song's measures (past its last measure, or
///   before the start or past the end of its own) changes nothing;
/// - one whose tempo is no speed is dropped; one outside the range a tempo
///   holds is clamped to it;
/// - of several at one place, the last tempo read counts, and the change is
///   gradual when any read there is (a format may write a ramp's words and its
///   tempo apart);
/// - one with no tempo of its own takes the tempo in force there;
/// - one that repeats the tempo in force stays: the score shows it.
///
/// The start tempo before any change is the song's own.
[[nodiscard]] SettledTempos settleTempoChanges(const Song& song, std::span<const ReadTempo> read);

} // namespace ghostnote::core
