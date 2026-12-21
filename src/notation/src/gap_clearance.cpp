// SPDX-License-Identifier: AGPL-3.0-or-later
#include "gap_clearance.hpp"

#include <ghostnote/notation/display_geometry.hpp>

#include <algorithm>
#include <array>
#include <span>
#include <tuple>
#include <vector>

namespace ghostnote::notation::detail {
namespace {

// A pair of short voices on the same side share the clear strip over the
// longer of their two gaps. Distances grow away from the staff on either side.
constexpr double kBarReach = 10.0;
constexpr double kBarPadding = 0.35;
constexpr double kBarHeight = 1.85;
constexpr double kBarSpacing = 0.25;

struct Interval {
    double start;
    double end;
};

struct GapLane {
    GapMark* inner;
    GapMark* outer = nullptr;
    double left;
    double right;
    double edge;
    double direction;
    double limit;
    std::vector<Interval> blocked{};

    void avoid(double top, double bottom) {
        const double a = direction * (top - edge);
        const double b = direction * (bottom - edge);
        const double start = std::min(a, b) - kBarPadding;
        const double end = std::max(a, b) + kBarPadding;
        if (start < limit && end > 0) {
            blocked.push_back({start, end});
        }
    }

    void place() {
        // Prefer the nearest full-size slot, otherwise the widest one.
        const double wanted = outer ? 2 * kBarHeight + kBarSpacing : kBarHeight;
        std::ranges::sort(blocked, {}, &Interval::start);
        double next = kBarPadding;
        double best = 0.0;
        double room = 0.0;
        const auto consider = [&](double end) {
            if (end - next > room && room < wanted) {
                best = next;
                room = end - next;
            }
        };
        for (const auto& ink : blocked) {
            consider(std::min(limit, ink.start));
            next = std::max(next, ink.end);
        }
        consider(limit);
        const double height = std::min(kBarHeight, outer ? (room - kBarSpacing) / 2 : room);
        if (height <= 0.0) {
            return;
        }
        const auto put = [&](GapMark& gap, double at) {
            gap.barY = edge + direction * (at + height / 2);
            gap.barHeight = height;
        };
        put(*inner, best);
        if (outer) {
            put(*outer, best + height + kBarSpacing);
        }
    }
};

} // namespace

void placeGapBars(std::span<GapMark> marks, const DisplayList& page, const EngravingFont& font) {
    std::vector<GapMark*> bars;
    bars.reserve(marks.size());
    for (GapMark& gap : marks) {
        bars.push_back(&gap);
    }
    if (bars.empty()) {
        return;
    }
    // Keep the caller's issue order. Sort only the bars, pairing the two
    // voices on a side with the lower voice number nearest the staff.
    const auto edgeOf = [](const GapMark* gap) {
        return gap->box.y + (gap->voice % 2 == 0 ? 0.0 : gap->box.height);
    };
    std::ranges::sort(bars, {}, [&](const GapMark* gap) {
        return std::tuple{edgeOf(gap), gap->measure,   gap->track,
                          gap->staff,  gap->voice % 2, gap->voice};
    });
    std::vector<GapLane> lanes;
    lanes.reserve(bars.size());
    for (GapMark* gap : bars) {
        const bool above = gap->voice % 2 == 0;
        const double edge = edgeOf(gap);
        if (!lanes.empty() && lanes.back().edge == edge &&
            lanes.back().inner->measure == gap->measure &&
            lanes.back().inner->voice % 2 == gap->voice % 2) {
            lanes.back().left = std::min(lanes.back().left, gap->box.x);
            lanes.back().outer = gap;
            continue;
        }
        lanes.push_back(
            {.inner = gap,
             .left = gap->box.x,
             .right = gap->box.x + gap->box.width,
             .edge = edge,
             .direction = above ? -1.0 : 1.0,
             .limit = std::min(kBarReach,
                               (above ? edge - page.top : page.bottom - edge) - kBarPadding)});
    }
    // Never jump over a neighbouring staff. Split the intervening space
    // when it has a gap facing this one.
    for (auto& lane : lanes) {
        for (const auto& staff : page.staves) {
            if (staff.x >= lane.right || staff.x + staff.width <= lane.left) {
                continue;
            }
            const double bottom = staff.y + staff.height;
            const double line = lane.direction < 0 ? bottom : staff.y;
            const double farLine = lane.direction < 0 ? staff.y : bottom;
            const double distance = lane.direction * (line - lane.edge);
            if (lane.direction * (farLine - lane.edge) >= 0) {
                lane.limit = std::min(lane.limit, distance - kBarPadding);
            }
        }
        auto other = std::ranges::lower_bound(lanes, lane.edge - 2 * kBarReach, {}, &GapLane::edge);
        for (; other != lanes.end() && other->edge <= lane.edge + 2 * kBarReach; ++other) {
            const double distance = lane.direction * (other->edge - lane.edge);
            if (other->direction != lane.direction && distance >= 0 && other->left < lane.right &&
                other->right > lane.left) {
                lane.limit = std::min(lane.limit, (distance - kBarSpacing) / 2);
            }
        }
    }

    // Visit each page item once, and only the lanes within reach of its ink.
    const auto avoid = [&](const Rect& ink) {
        const double bottom = ink.y + ink.height;
        auto at =
            std::ranges::lower_bound(lanes, ink.y - kBarReach - kBarPadding, {}, &GapLane::edge);
        for (; at != lanes.end() && at->edge <= bottom + kBarReach + kBarPadding; ++at) {
            if (ink.x < at->right + kBarPadding && ink.x + ink.width > at->left - kBarPadding) {
                at->avoid(ink.y, bottom);
            }
        }
    };
    for (const auto& glyph : page.glyphs) {
        avoid(glyphInk(glyph, font));
    }
    for (const auto& text : page.texts) {
        avoid(textInk(text));
    }
    const auto stroke = [&](std::span<const Point> points, double thickness) {
        if (points.empty()) {
            return;
        }
        const auto [left, right] = std::ranges::minmax(points, {}, &Point::x);
        const auto [top, bottom] = std::ranges::minmax(points, {}, &Point::y);
        avoid({left.x - thickness / 2, top.y - thickness / 2, right.x - left.x + thickness,
               bottom.y - top.y + thickness});
    };
    for (const auto& line : page.lines) {
        stroke(std::array{line.from, line.to}, line.thickness);
    }
    for (const auto& beam : page.beams) {
        stroke(std::array{beam.left, beam.right}, beam.thickness);
    }
    for (const auto& curve : page.curves) {
        stroke(std::array{curve.from, curve.control1, curve.control2, curve.to}, curve.thickness);
    }
    for (const auto& polygon : page.polygons) {
        stroke(polygon.points, 0.0);
    }
    for (auto& lane : lanes) {
        lane.place();
    }
}

} // namespace ghostnote::notation::detail
