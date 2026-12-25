// SPDX-License-Identifier: AGPL-3.0-or-later
// How the Effects tab shares its room out when it shows one track: the mixer of
// every channel at its left, the chain as tiles, the chosen one wide and the
// others as narrow as they need to be, and the track's output at its right.
#pragma once

namespace ghostnote::app {

/// What there is to lay out, in pixels at `scale` (the interface's, 1 for 100 %).
struct TrackRoom {
    double width = 0.0;
    double height = 0.0;
    double scale = 1.0;
    int tracks = 0;
    int buses = 0;
    int effects = 0;   ///< in the chain
    bool bus = false;  ///< the chain is a return's: what comes into it shows
    bool side = false; ///< docked beside the score: the tiles stand in a column
    bool tabs = false; ///< the chosen effect has tabs over its controls
};

struct TrackLayout {
    /// A line of its own, a row of small tiles, tiles with their drawing, with
    /// more controls each, or a column of them.
    enum class Kind : unsigned char { Line, Low, Medium, High, Side };

    Kind kind = Kind::Medium;

    // ---- The mixer ------------------------------------------------------------
    int mixer = 0;   ///< its width, 0 for none
    int row = 0;     ///< a channel's height
    int cell = 0;    ///< a channel's width
    int busCell = 0; ///< a bus's, narrower beside the tracks: it has no mute
    int rows = 0;    ///< tracks one over another; the buses follow the same
    int trackColumns = 1;
    int busColumns = 1;
    bool one = false;     ///< everything in one column, the buses under the tracks
    bool scrolls = false; ///< the tracks do not all fit
    bool stacked = false; ///< the name over the fader
    bool tiny = false;    ///< without the number of decibels
    bool lean = false;    ///< its name and its fader alone, on one line
    bool chained = false; ///< its effects' pictures under its name

    // ---- The chain --------------------------------------------------------------
    int inputs = 0; ///< what comes into a return, 0 for none
    int output = 0;
    int joint = 0;          ///< between two tiles
    int add = 0;            ///< the button after the last
    int wide = 0;           ///< the chosen tile
    int rest = 0;           ///< each of the others
    bool slim = false;      ///< the others are a spine with their name
    bool overflows = false; ///< the chain is longer than its room
    int columns = 1;        ///< of controls in the chosen tile
    int lines = 1;          ///< of them
    int bars = 1;           ///< controls under each of the others

    bool operator==(const TrackLayout&) const = default;
};

[[nodiscard]] TrackLayout layOutTrack(const TrackRoom& room);

} // namespace ghostnote::app
