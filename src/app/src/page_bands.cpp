// SPDX-License-Identifier: AGPL-3.0-or-later
#include "page_bands.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <utility>

namespace ghostnote::app {

namespace {

using notation::BeamItem;
using notation::CurveItem;
using notation::DisplayList;
using notation::EngravingFont;
using notation::GlyphItem;
using notation::LineItem;
using notation::Point;
using notation::PolygonItem;
using notation::TextItem;

// How far painting reaches past where an item is reckoned to end: its
// antialiased edge, and what the reckoning of a text leaves out. In staff
// spaces.
constexpr double kPad = 0.5;
// How far a text reaches above and below its baseline, in ems: the ascent and
// descent of the text font with room to spare.
constexpr double kTextAbove = 1.0;
constexpr double kTextBelow = 0.3;
// A band's coordinates are rounded to a millionth of a staff space.
constexpr double kGrid = 1e6;

// From where to where on the page an item is drawn.
struct Extent {
    double top = std::numeric_limits<double>::infinity();
    double bottom = -std::numeric_limits<double>::infinity();

    void add(double y, double reach) {
        top = std::min(top, y - reach);
        bottom = std::max(bottom, y + reach);
    }
};

Extent extentOf(const GlyphItem& item, const EngravingFont& font) {
    // The font's box is y up from the glyph's origin.
    const notation::BoundingBox& box = font.metrics(item.glyph).box;
    Extent extent;
    extent.add(item.origin.y - (box.northEast.y * item.scale), kPad);
    extent.add(item.origin.y - (box.southWest.y * item.scale), kPad);
    return extent;
}

Extent extentOf(const LineItem& item, const EngravingFont& /*font*/) {
    Extent extent;
    extent.add(item.from.y, (item.thickness / 2) + kPad);
    extent.add(item.to.y, (item.thickness / 2) + kPad);
    return extent;
}

Extent extentOf(const BeamItem& item, const EngravingFont& /*font*/) {
    Extent extent;
    extent.add(item.left.y, (item.thickness / 2) + kPad);
    extent.add(item.right.y, (item.thickness / 2) + kPad);
    return extent;
}

Extent extentOf(const TextItem& item, const EngravingFont& /*font*/) {
    return {.top = item.origin.y - (kTextAbove * item.size) - kPad,
            .bottom = item.origin.y + (kTextBelow * item.size) + kPad};
}

// A curve lies within the hull of its points; a lens bulges by less than
// its thickness.
Extent extentOf(const CurveItem& item, const EngravingFont& /*font*/) {
    const double reach = std::max(item.thickness, item.endThickness) + kPad;
    Extent extent;
    for (const Point& point : {item.from, item.control1, item.control2, item.to}) {
        extent.add(point.y, reach);
    }
    return extent;
}

Extent extentOf(const PolygonItem& item, const EngravingFont& /*font*/) {
    Extent extent;
    for (const Point& point : item.points) {
        extent.add(point.y, kPad);
    }
    return extent;
}

double moved(double y, double top) {
    return std::round((y - top) * kGrid) / kGrid;
}

void moveUp(GlyphItem& item, double top) {
    item.origin.y = moved(item.origin.y, top);
}

void moveUp(LineItem& item, double top) {
    item.from.y = moved(item.from.y, top);
    item.to.y = moved(item.to.y, top);
}

void moveUp(BeamItem& item, double top) {
    item.left.y = moved(item.left.y, top);
    item.right.y = moved(item.right.y, top);
}

void moveUp(TextItem& item, double top) {
    item.origin.y = moved(item.origin.y, top);
}

void moveUp(CurveItem& item, double top) {
    for (Point* point : {&item.from, &item.control1, &item.control2, &item.to}) {
        point->y = moved(point->y, top);
    }
}

void moveUp(PolygonItem& item, double top) {
    for (Point& point : item.points) {
        point.y = moved(point.y, top);
    }
}

// A stretch of the page a band is cut from, and what reaches into it.
struct Region {
    double top = 0.0;
    double bottom = 0.0;
    Extent ink{};
    DisplayList list{};
};

// The stretches of `page`: one for each system, from kBandMargin above its
// ink to kBandMargin below it or halfway to the next system's, and those
// above, between and below them.
std::vector<Region> regionsOf(const DisplayList& page) {
    std::vector<std::pair<double, double>> inks;
    inks.reserve(page.systems.size());
    for (const notation::SystemBox& system : page.systems) {
        inks.emplace_back(system.top, system.bottom);
    }
    std::ranges::sort(inks);
    std::vector<Region> regions;
    regions.reserve((2 * inks.size()) + 1);
    const auto add = [&](double top, double bottom) {
        if (bottom > top) {
            regions.push_back(Region{.top = top, .bottom = bottom});
        }
    };
    double at = page.top;
    for (std::size_t s = 0; s < inks.size(); ++s) {
        const double top = std::clamp(inks[s].first - kBandMargin, at, page.bottom);
        add(at, top);
        double bottom = inks[s].second + kBandMargin;
        if (s + 1 < inks.size()) {
            const double next = inks[s + 1].first - kBandMargin;
            if (next < bottom) {
                bottom = (bottom + next) / 2;
            }
        }
        bottom = std::clamp(bottom, top, page.bottom);
        add(top, bottom);
        at = bottom;
    }
    add(at, page.bottom);
    return regions;
}

// Each item of `items` into the list of every region it reaches into.
template <class Item>
void deal(const std::vector<Item>& items, std::vector<Item> DisplayList::* member,
          std::vector<Region>& regions, const EngravingFont& font) {
    for (const Item& item : items) {
        const Extent extent = extentOf(item, font);
        auto region = std::ranges::upper_bound(regions, extent.top, {}, &Region::bottom);
        for (; region != regions.end() && region->top < extent.bottom; ++region) {
            (region->list.*member).push_back(item);
            if (item.voice >= 1 && item.voice <= 4) {
                region->list.voiceMask =
                    static_cast<std::uint8_t>(region->list.voiceMask | (1U << (item.voice - 1)));
            }
            region->ink.top = std::min(region->ink.top, extent.top);
            region->ink.bottom = std::max(region->ink.bottom, extent.bottom);
        }
    }
}

template <class Item>
void moveUp(std::vector<Item>& items, double top) {
    for (Item& item : items) {
        moveUp(item, top);
    }
}

} // namespace

std::vector<PageBand> pageBands(const DisplayList& page, const EngravingFont& font) {
    std::vector<Region> regions = regionsOf(page);
    deal(page.lines, &DisplayList::lines, regions, font);
    deal(page.beams, &DisplayList::beams, regions, font);
    deal(page.glyphs, &DisplayList::glyphs, regions, font);
    deal(page.texts, &DisplayList::texts, regions, font);
    deal(page.curves, &DisplayList::curves, regions, font);
    deal(page.polygons, &DisplayList::polygons, regions, font);
    std::vector<PageBand> bands;
    bands.reserve(regions.size());
    for (Region& region : regions) {
        const double top = std::max(region.top, region.ink.top);
        const double bottom = std::min(region.bottom, region.ink.bottom);
        if (!(bottom > top)) {
            continue;
        }
        DisplayList& list = region.list;
        list.width = page.width;
        list.top = 0.0;
        list.bottom = moved(bottom, top);
        moveUp(list.lines, top);
        moveUp(list.beams, top);
        moveUp(list.glyphs, top);
        moveUp(list.texts, top);
        moveUp(list.curves, top);
        moveUp(list.polygons, top);
        bands.push_back(PageBand{.top = top,
                                 .bottom = bottom,
                                 .list = std::make_shared<const DisplayList>(std::move(list))});
    }
    return bands;
}

} // namespace ghostnote::app
