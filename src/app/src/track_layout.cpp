// SPDX-License-Identifier: AGPL-3.0-or-later
#include "track_layout.hpp"

#include <algorithm>
#include <cmath>

namespace ghostnote::app {
namespace {

/// The room's thresholds, as the interface's at 100 %.
constexpr double kLine = 64.0;
constexpr double kLow = 226.0;
constexpr double kHigh = 364.0;
constexpr double kNarrow = 620.0;
constexpr double kMixer = 760.0;
constexpr double kMixerOfBus = 860.0; ///< with what comes into a return beside it

int px(double at, double scale) {
    return static_cast<int>(std::floor(at * scale));
}

TrackLayout::Kind kindOf(double width, double height, bool side) {
    if (side || (width < kNarrow && height >= 184.0)) {
        return TrackLayout::Kind::Side;
    }
    return height < kLine   ? TrackLayout::Kind::Line
           : height < kLow  ? TrackLayout::Kind::Low
           : height < kHigh ? TrackLayout::Kind::Medium
                            : TrackLayout::Kind::High;
}

/// The mixer, and the width it takes at 100 %.
double layOutMixer(TrackLayout& to, const TrackRoom& room, double width, double height,
                   double scale) {
    const bool side = to.kind == TrackLayout::Kind::Side;
    const bool low = to.kind == TrackLayout::Kind::Low;
    const bool shown =
        side ? height > 520.0
             : to.kind != TrackLayout::Kind::Line && width >= (room.bus ? kMixerOfBus : kMixer);
    if (!shown || room.tracks <= 0) {
        return 0.0;
    }
    // The word over the buses, and the line that keeps the master apart.
    constexpr double kTitle = 24.0;
    const int count = room.tracks + room.buses;
    const double tall = height - 8.0;
    double row = side ? 30.0 : std::clamp(std::floor((tall - kTitle) / count), 25.0, 58.0);
    to.rows = room.tracks;
    to.one = side || (row * count) + kTitle <= tall + 3.0;
    to.scrolls = side && room.tracks > 7;
    if (!to.one && room.tracks > 8 && tall >= (room.buses * 27.0) + kTitle + (4 * 27.0)) {
        // A long list scrolls, with the buses always in sight under it.
        to.one = true;
        to.scrolls = true;
        row = 27.0;
    } else if (!to.one) {
        row = low ? std::max(27.0, std::floor(tall / 3.0)) : 29.0;
        to.rows = std::max(1, static_cast<int>(tall / row));
        to.trackColumns = ((room.tracks - 1) / to.rows) + 1;
        to.busColumns = ((std::max(1, room.buses) - 1) / to.rows) + 1;
        if (to.trackColumns > 2) {
            to.trackColumns = 2;
            to.scrolls = true;
        }
    }
    const int columns = to.trackColumns + to.busColumns;
    const double gutter = to.scrolls ? 10.0 : 0.0;
    const double cell =
        side     ? width - 16.0 - gutter
        : to.one ? std::clamp(width * 0.262, 168.0, 340.0)
                 : std::clamp((((width * (columns > 2 ? 0.4 : 0.42)) - 6.0) / columns) - 4.0, 104.0,
                              190.0);
    to.tiny = cell < 146.0;
    // Narrow and with little height for each, on one line without its number.
    to.lean = to.one && !side && cell < 236.0 && row < 34.0;
    to.stacked = cell < 236.0 && !to.lean;
    to.chained = !to.stacked && !to.lean && row >= 33.0;
    to.row = px(row, scale);
    // It has no mute nor solo to make room for.
    const double bus = to.one ? cell : std::max(92.0, cell - 22.0);
    to.cell = px(cell, scale);
    to.busCell = px(bus, scale);
    // The buses beside the tracks have their word standing at their left.
    const double taken =
        to.one ? cell + 8.0
               : (cell * to.trackColumns) + (bus * to.busColumns) + (4.0 * columns) + 26.0;
    to.mixer = px(taken + gutter, scale);
    return taken + gutter;
}

} // namespace

TrackLayout layOutTrack(const TrackRoom& room) {
    const double scale = room.scale > 0.0 ? room.scale : 1.0;
    const double width = room.width / scale;
    const double height = room.height / scale;
    TrackLayout to{.kind = kindOf(width, height, room.side)};
    const bool side = to.kind == TrackLayout::Kind::Side;
    const bool low = to.kind == TrackLayout::Kind::Low;
    const double mixer = layOutMixer(to, room, width, height, scale);

    const int count = std::max(1, room.effects);
    const double output = side ? 0.0 : low ? 118.0 : width < 1060.0 ? 122.0 : 142.0;
    double inputs = 0.0;
    if (room.bus && !side) {
        // Two columns of them where a low panel is wide.
        const double spare = width - mixer - output;
        inputs = low && spare > 720.0 ? 340.0 : spare > 460.0 ? 178.0 : 130.0;
    }
    const double joint = count > 8 ? 8.0 : low ? 10.0 : 14.0;
    const double add = low ? 30.0 : 40.0;
    const double room4 = side
                             ? width - 20.0
                             : width - mixer - 24.0 - output - (inputs > 0.0 ? inputs + 4.0 : 0.0) -
                                   (joint * (count + 1)) - add;
    const double least = low ? 212.0 : 286.0; // of the chosen tile
    const double full = low ? 72.0 : 78.0;    // of another with its drawing
    const int others = count - 1;
    double wide = 0.0;
    double rest = 0.0;
    if (side) {
        wide = room4;
        rest = room4;
    } else if (others == 0) {
        wide = std::clamp(room4, std::min(least, 180.0), 820.0);
    } else {
        to.slim = room4 - least < others * full;
        const double narrowest = to.slim ? (low ? 30.0 : 34.0) : full;
        const double each =
            to.slim ? narrowest : std::clamp((room4 - 420.0) / others, narrowest, 132.0);
        wide = std::clamp(room4 - (others * each), least, 780.0);
        rest =
            to.slim ? narrowest : std::clamp(std::floor((room4 - wide) / others), narrowest, 170.0);
    }
    to.overflows = !side && wide + (others * rest) > room4 + 1.0;

    // What fits in a tile, under its head and its drawing.
    const double tile = height - (low ? 24.0 : 28.0) - (to.overflows ? 11.0 : 0.0);
    if (low) {
        to.columns = std::clamp(static_cast<int>(((wide * 0.66) - 12.0) / 128.0), 1, 4);
        to.lines = std::max(1, static_cast<int>((tile - 28.0) / 29.0));
    } else if (side) {
        to.columns = 2;
        to.lines = 4;
    } else {
        to.columns = std::clamp(static_cast<int>((wide - 12.0) / 146.0), 1, 5);
        const double drawing = std::max(74.0, tile * 0.42);
        to.lines = std::clamp(
            static_cast<int>((tile - 34.0 - (room.tabs ? 30.0 : 0.0) - drawing) / 32.0), 1, 9);
        if (to.kind == TrackLayout::Kind::High) {
            to.bars = std::clamp(static_cast<int>((tile - 62.0 - 104.0) / 45.0), 1, 6);
        }
    }
    to.inputs = px(inputs, scale);
    to.output = px(output, scale);
    to.joint = px(joint, scale);
    to.add = px(add, scale);
    to.wide = px(wide, scale);
    to.rest = px(rest, scale);
    return to;
}

} // namespace ghostnote::app
