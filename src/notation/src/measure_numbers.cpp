// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/notation/display_geometry.hpp>
#include <ghostnote/notation/measure_numbers.hpp>

#include <algorithm>
#include <optional>
#include <string>

namespace ghostnote::notation {

namespace {

constexpr double kFoot = 0.75;    // from the staff up to the numbers
constexpr double kDigit = 0.39;   // half a digit's width
constexpr double kSide = 0.12;    // air at both sides of a number
constexpr double kClear = 0.35;   // and between it and the ink it goes over
constexpr double kInHeader = 0.7; // into the room before a system's first note

// A number's place and what the page has near it.
struct Place {
    MeasureNumber number;
    double half = 0.0;
    double staff = 0.0; // the top line it stands over
    double top = 0.0;   // the highest ink of its system
    std::vector<Rect> ink;
};

bool overlaps(const Rect& ink, double top, double bottom) {
    return ink.y < bottom && ink.y + ink.height > top;
}

} // namespace

std::vector<MeasureNumber> measureNumbers(const DisplayList& page, const EngravingFont& font) {
    std::vector<Place> places;
    places.reserve(page.measures.size());
    for (std::size_t m = 0; m < page.measures.size(); ++m) {
        const MeasureBox& box = page.measures[m];
        const bool first =
            m == 0 || page.measures[m - 1].y != box.y || page.measures[m - 1].x > box.x;
        double x = box.x + kInHeader;
        if (!first) {
            // The middle of what the barline draws, one line or a repeat's
            // several, whatever changes of key or time come after it.
            const double from = page.measures[m - 1].x + page.measures[m - 1].width;
            std::optional<double> left;
            double right = from;
            for (const LineItem& line : page.lines) {
                if (line.role == Role::Barline && line.from.x == line.to.x &&
                    line.from.x > from - 0.1 && line.from.x < box.x + 0.1 && line.to.y > box.y &&
                    line.from.y < box.y + 1.0) {
                    left = std::min(left.value_or(line.from.x), line.from.x);
                    right = std::max(right, line.from.x);
                }
            }
            x = left ? (*left + right) / 2 : from;
        }
        const auto system = std::ranges::find_if(page.systems, [&box](const SystemBox& each) {
            return box.index >= each.firstMeasure &&
                   box.index - each.firstMeasure < each.measureCount;
        });
        const auto digits = static_cast<double>(std::to_string(box.index + 1).size());
        places.push_back({.number = {.measure = box.index, .foot = {x, box.y - kFoot}},
                          .half = digits * kDigit + kSide,
                          .staff = box.y,
                          .top = system == page.systems.end() ? box.y : system->top,
                          .ink = {}});
    }
    // What stands over a staff, read once: the numbers are few and most of a
    // page is under its staves' top lines.
    const auto look = [&places](const Rect& ink) {
        for (Place& place : places) {
            if (ink.y < place.staff - 0.2 && ink.y > place.top - 0.1 &&
                ink.x < place.number.foot.x + place.half &&
                ink.x + ink.width > place.number.foot.x - place.half) {
                place.ink.push_back(ink);
            }
        }
    };
    for (const GlyphItem& glyph : page.glyphs) {
        look(itemInk(glyph, font));
    }
    for (const LineItem& line : page.lines) {
        if (line.role != Role::StaffLine && line.role != Role::Barline) {
            look(itemInk(line));
        }
    }
    for (const BeamItem& beam : page.beams) {
        look(itemInk(beam));
    }
    for (const TextItem& text : page.texts) {
        if (text.role != Role::FretNumber && text.role != Role::MeasureNumber) {
            look(itemInk(text));
        }
    }
    for (const CurveItem& curve : page.curves) {
        look(itemInk(curve));
    }
    for (const PolygonItem& polygon : page.polygons) {
        if (const auto ink = itemInk(polygon)) {
            look(*ink);
        }
    }

    std::vector<MeasureNumber> numbers;
    numbers.reserve(places.size());
    const double height = capHeight(kMeasureNumberText);
    for (Place& place : places) {
        // From the lowest up: going over one never meets one passed already.
        std::ranges::sort(place.ink, std::ranges::greater{},
                          [](const Rect& ink) { return ink.y + ink.height; });
        double& foot = place.number.foot.y;
        for (const Rect& ink : place.ink) {
            if (overlaps(ink, foot - height - kSide, foot + kSide)) {
                foot = std::min(foot, ink.y - kClear);
            }
        }
        numbers.push_back(place.number);
    }
    return numbers;
}

} // namespace ghostnote::notation
