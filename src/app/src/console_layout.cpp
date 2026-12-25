// SPDX-License-Identifier: AGPL-3.0-or-later
#include "console_layout.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace ghostnote::app {
namespace {

constexpr int kLeastColumn = 82;
constexpr int kMostColumn = 132;
/// Under this height a column has one row of each thing.
constexpr int kLow = 256;
/// From this height the faders stand, and a longer chain scrolls.
constexpr double kStands = 390.0;
/// Under these the inspector has no room, nor its drawing over its controls.
constexpr int kInspectorHeight = 226;
constexpr int kInspectorTall = 364;
constexpr int kInspectorRoom = 900;

/// From comfortable to tight: the first that takes in the chains is used. Only
/// the first three show an equaliser's curve.
constexpr std::array<ConsoleRows, 7> kRows{{{.row = 23, .gap = 2, .curve = 34, .plus = 21},
                                            {.row = 21, .gap = 2, .curve = 30, .plus = 19},
                                            {.row = 19, .gap = 2, .curve = 24, .plus = 17},
                                            {.row = 19, .gap = 2, .curve = 0, .plus = 17},
                                            {.row = 19, .gap = 1, .curve = 0, .plus = 12},
                                            {.row = 18, .gap = 1, .curve = 0, .plus = 12},
                                            {.row = 17, .gap = 1, .curve = 0, .plus = 10}}};
/// What a chain too long for its column goes down to before it scrolls.
constexpr ConsoleRows kTight = kRows[4];

int px(double at, double scale) {
    return static_cast<int>(std::lround(at * scale));
}

ConsoleRows scaled(const ConsoleRows& rows, double scale) {
    return {.row = px(rows.row, scale),
            .gap = px(rows.gap, scale),
            .curve = px(rows.curve, scale),
            .plus = px(rows.plus, scale)};
}

int chainHeight(const ConsoleRows& rows, int effects, int curves, double scale) {
    return (effects * (rows.row + rows.gap)) +
           (rows.curve > 0 ? curves * (rows.curve + px(2, scale)) : 0) + rows.plus;
}

int inspectorWidth(const ConsoleRoom& room, double width, double height) {
    const auto columns = static_cast<double>(room.channels.size());
    double wide = width - (columns * kLeastColumn);
    if (width >= 1180 && height < kInspectorTall) {
        wide = std::max(wide, 484.0);
    }
    double chosen = 0.0;
    if (room.inspectorWidth > 0) {
        chosen = std::clamp(room.inspectorWidth / room.scale, 300.0,
                            std::max(324.0, std::min(640.0, width * 0.6)));
    } else if (height < kInspectorTall) {
        chosen = wide >= 480.0 ? std::clamp(width - (columns * 96.0), std::min(wide, 520.0), 560.0)
                               : 324.0;
    } else {
        chosen = std::clamp(wide, 324.0, 372.0);
    }
    return px(chosen, room.scale);
}

} // namespace

ConsoleLayout layOutConsole(const ConsoleRoom& room) {
    const double scale = room.scale > 0.0 ? room.scale : 1.0;
    // The thresholds are the interface's at 100 %.
    const double width = room.width / scale;
    const double height = room.height / scale;
    const auto count = static_cast<int>(room.channels.size());

    ConsoleLayout out;
    if (count == 0 || width <= 0.0 || height <= 0.0) {
        return out;
    }
    out.low = height < kLow;
    out.header = px(out.low ? 22 : 24, scale);
    out.footer = out.low ? 0 : px(24, scale);
    const int lowSends = room.sends ? 20 : 0;
    const int lowMix = room.mix ? 35 : 0;
    out.icons = out.low && room.effects && height - 23 - lowSends - lowMix < 60;

    out.canInspect = width >= kInspectorRoom && height >= kInspectorHeight;
    const int inspector = width >= kInspectorRoom ? inspectorWidth(room, width, height) : 0;
    out.inspector = room.inspecting && out.canInspect ? inspector : 0;
    out.inspectorFull = height >= kInspectorTall;
    out.inspectorWide = !out.inspectorFull && inspector >= px(480, scale);

    // The width does not hang on whether the inspector is open: no column moves
    // as it opens. With icons there is no inspector, and width makes up for height.
    out.column =
        std::clamp(static_cast<int>(std::floor((room.width - (out.icons ? 0 : inspector)) / count)),
                   px(kLeastColumn, scale), px(kMostColumn, scale));
    out.narrow = out.column < px(100, scale);
    out.beside = out.column * 2;
    const bool sides = !out.low && room.effects;
    const auto unfolded =
        sides ? static_cast<int>(std::ranges::count_if(room.channels, &ConsoleChannel::beside)) : 0;
    const int taken = (out.column * count) + (out.beside * unfolded) + out.inspector;
    out.map = taken > room.width ? px(out.low ? 7 : 12, scale) : 0;
    // What rounding leaves over goes to the inspector.
    const double rest = room.width - taken;
    if (out.inspector > 0 && rest > 0 && rest < (scale + 1.0) * count) {
        out.inspector += static_cast<int>(rest);
    }

    const int stacked =
        static_cast<int>(std::floor(room.height)) - out.header - out.footer - out.map;
    std::vector<int> heights;
    heights.reserve(room.channels.size());
    // Every chain's height with `rows`, the shortest first.
    const auto measured = [&](const ConsoleRows& rows) -> const std::vector<int>& {
        heights.clear();
        for (const ConsoleChannel& channel : room.channels) {
            heights.push_back(chainHeight(rows, channel.effects, channel.curves, scale));
        }
        std::ranges::sort(heights);
        return heights;
    };
    const auto all = [&](const ConsoleRows& rows) {
        return measured(rows).back();
    };
    const auto most = [&](const ConsoleRows& rows) {
        const std::vector<int>& sorted = measured(rows);
        return sorted[static_cast<std::size_t>(std::ceil(count * 0.8)) - 1];
    };

    const int standing = px(176, scale);
    const int lying = px(74, scale);
    const int roomySends = px(54, scale);
    out.tall = !out.low && (!room.effects || !room.mix
                                ? height >= 294.0
                                : stacked - roomySends - standing >= all(scaled(kTight, scale)) ||
                                      height >= kStands);
    ConsoleRows bare = scaled(kRows.front(), scale);
    bare.curve = 0;
    out.roomy = out.tall || (!out.low && room.sends && room.effects &&
                             stacked - roomySends - (room.mix ? lying : 0) >= all(bare));
    out.sends = !room.sends ? 0 : out.low ? px(20, scale) : out.roomy ? roomySends : px(30, scale);
    out.mix = !room.mix ? 0 : out.low ? px(35, scale) : out.tall ? standing : lying;
    const int free = std::max(0, stacked - out.sends - out.mix);

    // Every chain whole if one of the steps takes them in; else comfortable rows
    // for eight chains of ten, and the longest scroll in their column.
    out.rows = scaled(kTight, scale);
    const auto fits = [&](auto&& tallest, int least) {
        for (const ConsoleRows& step : kRows) {
            if ((out.tall || step.curve == 0) && step.row > least &&
                tallest(scaled(step, scale)) <= free) {
                out.rows = scaled(step, scale);
                return true;
            }
        }
        return false;
    };
    if (!fits(all, 0)) {
        fits(most, 18);
    }
    out.effects = 0;
    if (room.effects) {
        out.effects = free;
        if (out.tall && room.mix) {
            const double wanted =
                std::max({static_cast<double>(most(out.rows)),
                          std::min<double>(all(out.rows), stacked * 0.5), stacked * 0.4});
            out.effects = std::min(free, std::max(px(60, scale), static_cast<int>(wanted)));
        }
    }
    if (room.mix && (out.tall || !room.effects)) {
        out.mix = std::max(0, stacked - out.sends - out.effects);
    }
    return out;
}

ConsoleChain layOutChain(const ConsoleLayout& console, double scale, int effects, int curves,
                         bool quick) {
    ConsoleChain out{.rows = console.rows, .height = console.effects, .shown = effects};
    const int room = console.effects;
    if (console.icons) {
        out.rows.curve = 0;
        const int icon = std::max(1, px(20, scale));
        const int across = std::max(1, (console.column - px(8, scale)) / icon);
        const int slots = across * std::max(1, (room - px(2, scale)) / icon);
        out.shown = effects + 1 > slots ? std::max(0, slots - 1) : effects;
        return out;
    }
    // A long chain is tightened a little before any of it is hidden.
    const auto whole = [&](const ConsoleRows& rows) {
        return chainHeight(rows, effects, curves, scale) + 1;
    };
    ConsoleRows spaced = scaled(kRows[3], scale);
    const ConsoleRows tight = scaled(kTight, scale);
    if (whole(out.rows) > room && out.rows.row >= spaced.row) {
        out.rows = whole(spaced) <= room ? spaced : tight;
    }
    out.quick = quick ? px(room < px(100, scale) ? 52 : 58, scale) : 0;
    const int extra = quick ? out.quick + px(2, scale) : 0;
    if (whole(out.rows) + extra <= room) {
        return out;
    }
    const int step = out.rows.row + out.rows.gap;
    const int counter = px(17, scale) + extra;
    const int rows = std::max(1, (room - counter) / std::max(1, step));
    out.height = std::min(room, (rows * step) + extra + 1);
    out.more = std::max(0, room - out.height);
    return out;
}

} // namespace ghostnote::app
