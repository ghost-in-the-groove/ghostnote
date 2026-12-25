// SPDX-License-Identifier: AGPL-3.0-or-later
// A number for each track of the open song, by which the window keeps things of
// a track beside the song, so that they stay the track's when tracks before it
// come and go.
#pragma once

#include <ghostnote/core/document.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace ghostnote::app {

/// Numbers from 1, a track's own for as long as its song is open and never
/// another track's, not even a later song's: undone, a track removed has its
/// number again.
class TrackNumbers {
public:
    /// Numbers the `tracks` tracks of another song, in the state `revision`.
    void open(std::size_t tracks, std::uint64_t revision);
    /// Follows an edit, an undo or a redo that moved the tracks as `moved` says
    /// (ADR-0400), leaving `tracks` of them in the state `revision`. `oldest` is
    /// the first state undo can return to. Called for every one of them, those
    /// that move no track included, so that each state is known.
    void follow(const core::IndexMove& moved, std::size_t tracks, std::uint64_t revision,
                std::uint64_t oldest);

    /// The number of the track at `track`; 0 past the last one.
    [[nodiscard]] std::uint64_t of(std::size_t track) const noexcept;
    /// Where the track with that number is now; none once it was removed.
    [[nodiscard]] std::optional<std::size_t> at(std::uint64_t number) const noexcept;

private:
    /// The tracks' numbers from one state of the song to a later one, with no
    /// edit between them that moved a track.
    struct State {
        std::uint64_t first = 0;
        std::uint64_t last = 0;
        std::vector<std::uint64_t> tracks;
    };

    void numberNew(std::size_t from, std::size_t count);
    void keepState();

    std::uint64_t first_ = 0; // the first state of the song `tracks_` is of
    std::uint64_t last_ = 0;  // and the last one so far
    std::vector<std::uint64_t> tracks_;
    // The last number given by any song's, so that no two songs share one. GUI thread only.
    inline static std::uint64_t newest_ = 0;
    // The states on both sides of each edit that moved tracks, which undo and
    // redo return to.
    std::vector<State> states_;
};

} // namespace ghostnote::app
