// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/notation/display_geometry.hpp>

namespace ghostnote::notation {

namespace {

void shiftBox(SystemBox& system, double dx, double dy) noexcept {
    system.x += dx;
    system.y += dy;
    system.top += dy;
    system.bottom += dy;
}

void shiftBox(StaffBox& staff, double dx, double dy) noexcept {
    staff.x += dx;
    staff.y += dy;
}

void shiftBox(MeasureBox& measure, double dx, double dy) noexcept {
    measure.x += dx;
    measure.y += dy;
    for (MeasureOnset& onset : measure.onsets) {
        onset.x += dx;
    }
}

void shiftBox(ColumnBox& column, double dx, double /*dy*/) noexcept {
    column.x += dx;
}

template <class T, class ShiftFn>
void appendVectorShifted(std::vector<T>& into, const std::vector<T>& items, bool still,
                         ShiftFn&& shiftFn) {
    if (still) {
        into.insert(into.end(), items.begin(), items.end());
        return;
    }
    for (const T& item : items) {
        shiftFn(into.emplace_back(item));
    }
}

} // namespace

void shiftDisplayList(DisplayList& list, double dx, double dy) {
    if (dx == 0.0 && dy == 0.0) {
        return;
    }
    const auto moveItems = [dx, dy](auto& items) noexcept {
        for (auto& item : items) {
            shiftItem(item, dx, dy);
        }
    };
    const auto moveBoxes = [dx, dy](auto& boxes) noexcept {
        for (auto& box : boxes) {
            shiftBox(box, dx, dy);
        }
    };
    moveItems(list.glyphs);
    moveItems(list.lines);
    moveItems(list.beams);
    moveItems(list.texts);
    moveItems(list.curves);
    moveItems(list.polygons);
    moveBoxes(list.systems);
    moveBoxes(list.staves);
    moveBoxes(list.measures);
    moveBoxes(list.columns);
    list.top += dy;
    list.bottom += dy;
}

void appendShiftedDisplayList(DisplayList& to, const DisplayList& from, double dx, double dy) {
    const bool still = dx == 0.0 && dy == 0.0;
    const auto copyBoxes = [still, dx, dy](auto& into, const auto& boxes) {
        appendVectorShifted(into, boxes, still, [dx, dy](auto& box) { shiftBox(box, dx, dy); });
    };
    const auto copyItems = [still, dx, dy](auto& into, const auto& items) {
        appendVectorShifted(into, items, still, [dx, dy](auto& item) { shiftItem(item, dx, dy); });
    };
    copyBoxes(to.systems, from.systems);
    copyBoxes(to.staves, from.staves);
    copyBoxes(to.measures, from.measures);
    copyBoxes(to.columns, from.columns);
    copyItems(to.glyphs, from.glyphs);
    copyItems(to.lines, from.lines);
    copyItems(to.beams, from.beams);
    copyItems(to.texts, from.texts);
    copyItems(to.curves, from.curves);
    copyItems(to.polygons, from.polygons);
    to.voiceMask |= from.voiceMask;
}

} // namespace ghostnote::notation
