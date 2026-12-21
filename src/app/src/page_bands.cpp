// SPDX-License-Identifier: AGPL-3.0-or-later
#include "page_bands.hpp"

#include <ghostnote/notation/display_geometry.hpp>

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
// Extra room in ems beyond layout's kTextAscent/kTextDescent so band clipping
// keeps accented capitals and bold descenders intact (1.0 above, 0.3 below).
constexpr double kTextAboveExtra = 1.0 - notation::kTextAscent;
constexpr double kTextBelowExtra = 0.3 - notation::kTextDescent;
// A band's coordinates are rounded to a millionth of a staff space.
constexpr double kGrid = 1e6;

// From where to where on the page an item is drawn.
struct Extent {
    double top = std::numeric_limits<double>::infinity();
    double bottom = -std::numeric_limits<double>::infinity();
};

Extent padded(notation::YRange range, double aboveExtra = 0.0, double belowExtra = 0.0) {
    return {.top = range.top - aboveExtra - kPad, .bottom = range.bottom + belowExtra + kPad};
}

Extent extentOf(const GlyphItem& item, const EngravingFont& font) {
    return padded(notation::itemYRange(item, font));
}

Extent extentOf(const LineItem& item, const EngravingFont& /*font*/) {
    return padded(notation::itemYRange(item));
}

Extent extentOf(const BeamItem& item, const EngravingFont& /*font*/) {
    return padded(notation::itemYRange(item));
}

Extent extentOf(const TextItem& item, const EngravingFont& /*font*/) {
    return padded(notation::itemYRange(item), kTextAboveExtra * item.size,
                  kTextBelowExtra * item.size);
}

Extent extentOf(const CurveItem& item, const EngravingFont& /*font*/) {
    return padded(notation::itemYRange(item));
}

Extent extentOf(const PolygonItem& item, const EngravingFont& /*font*/) {
    const auto range = notation::itemYRange(item);
    return range ? padded(*range) : Extent{};
}

double moved(double y, double top) {
    return std::round((y - top) * kGrid) / kGrid;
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
        notation::transformItemPoints(item, [top](Point& point) { point.y = moved(point.y, top); });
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
