// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <ghostnote/notation/display_list.hpp>

#include <cmath>
#include <cstddef>
#include <span>
#include <vector>

namespace ghostnote::notation::test {

// Strips are stacked straight (ADR-0245): each holds its systems moved down
// from its own top, where the one endless page they used to be cut from holds
// them moved down from its top. The two differ by the rounding of the sums,
// a millionth of a millionth of a staff space; these helpers tell that from
// a real difference.

// Calls `each` with every height in `list` (vertical coordinates).
template <class Each>
void forEachHeight(DisplayList& list, const Each& each) {
    for (GlyphItem& item : list.glyphs) {
        each(item.origin.y);
    }
    for (LineItem& item : list.lines) {
        each(item.from.y);
        each(item.to.y);
    }
    for (BeamItem& item : list.beams) {
        each(item.left.y);
        each(item.right.y);
    }
    for (TextItem& item : list.texts) {
        each(item.origin.y);
    }
    for (CurveItem& item : list.curves) {
        each(item.from.y);
        each(item.control1.y);
        each(item.control2.y);
        each(item.to.y);
    }
    for (PolygonItem& item : list.polygons) {
        for (Point& point : item.points) {
            each(point.y);
        }
    }
    for (SystemBox& system : list.systems) {
        each(system.y);
        each(system.top);
        each(system.bottom);
    }
    for (StaffBox& staff : list.staves) {
        each(staff.y);
    }
    for (MeasureBox& measure : list.measures) {
        each(measure.y);
    }
    each(list.top);
    each(list.bottom);
}

// The strips stacked one under the other again, as one page.
inline DisplayList restacked(std::span<const DisplayList> strips) {
    DisplayList page;
    double top = 0.0;
    for (const DisplayList& strip : strips) {
        DisplayList moved = strip;
        forEachHeight(moved, [top](double& y) { y += top; });
        const auto append = [](auto& into, const auto& items) {
            into.insert(into.end(), items.begin(), items.end());
        };
        append(page.systems, moved.systems);
        append(page.staves, moved.staves);
        append(page.measures, moved.measures);
        append(page.columns, moved.columns);
        append(page.glyphs, moved.glyphs);
        append(page.lines, moved.lines);
        append(page.beams, moved.beams);
        append(page.texts, moved.texts);
        append(page.curves, moved.curves);
        append(page.polygons, moved.polygons);
        page.voiceMask |= moved.voiceMask;
        page.width = strip.width;
        top += strip.bottom;
    }
    page.bottom = top;
    return page;
}

// `page` with each height that lies within 1e-9 of the same height of `like`
// taken from `like`, when both hold as many of each item: what still tells
// them apart is a real difference.
inline DisplayList snappedTo(DisplayList page, DisplayList like) {
    std::vector<double*> mine;
    std::vector<double*> theirs;
    forEachHeight(page, [&mine](double& y) { mine.push_back(&y); });
    forEachHeight(like, [&theirs](double& y) { theirs.push_back(&y); });
    if (mine.size() == theirs.size()) {
        for (std::size_t i = 0; i < mine.size(); ++i) {
            if (std::abs(*mine[i] - *theirs[i]) < 1e-9) {
                *mine[i] = *theirs[i];
            }
        }
    }
    return page;
}

} // namespace ghostnote::notation::test
