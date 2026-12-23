// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/notation/tried_marks.hpp>

#include <algorithm>
#include <cmath>
#include <compare>
#include <cstdint>
#include <functional>
#include <iterator>
#include <limits>
#include <memory>
#include <span>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace ghostnote::notation {

namespace {

// How far left of its column a mark starts and is still of it, in staff
// spaces: no mark starts exactly there, so spacing the notes another way does
// not move one to the column before.
constexpr double kBeforeColumn = 0.6137;

enum class Kind : std::uint8_t { Glyph, Line, Text, Curve, Polygon };

// What an item is, whatever the notes were moved: its drawing, its measure, the
// column it starts at, counted from the measure's first, and how many it
// reaches over.
struct Drawn {
    Kind kind{};
    Role role{};
    std::uint8_t voice = 0;
    std::uint32_t measure = 0;
    std::size_t what = 0; // the glyph, or the text's hash
    std::ptrdiff_t column = 0;
    std::ptrdiff_t columns = 0;

    friend auto operator<=>(const Drawn&, const Drawn&) = default;
};

// An item and how high it is in its system, which tells apart those drawn alike
// at one column: the dead notes of a chord.
struct Placed {
    Drawn drawn;
    double y = 0.0;
    std::size_t page = 0;
    std::size_t item = 0; // in its list, of the page's lists the one of its kind
};

struct Range {
    std::size_t first;
    std::size_t last;
    [[nodiscard]] bool has(std::size_t measure) const {
        return measure >= first && measure <= last;
    }
};

// Reads the items of one page's measures in `range`.
class Reader {
public:
    Reader(const DisplayList& page, std::size_t index, Range range, std::vector<Placed>& into)
        : page_(page), index_(index), range_(range), into_(into) {}

    void read() {
        if (std::ranges::none_of(page_.measures,
                                 [this](const MeasureBox& box) { return range_.has(box.index); })) {
            return;
        }
        each(page_.glyphs, Kind::Glyph, [](const GlyphItem& item) {
            return std::tuple{item.origin, item.origin.x, static_cast<std::size_t>(item.glyph)};
        });
        each(page_.lines, Kind::Line, [](const LineItem& item) {
            return std::tuple{item.from, item.to.x, std::size_t{item.dash > 0.0}};
        });
        each(page_.texts, Kind::Text, [](const TextItem& item) {
            return std::tuple{item.origin, item.origin.x, std::hash<std::string_view>{}(item.text)};
        });
        each(page_.curves, Kind::Curve, [](const CurveItem& item) {
            return std::tuple{item.from, item.to.x, std::size_t{0}};
        });
        each(page_.polygons, Kind::Polygon, [](const PolygonItem& item) {
            const Point at = item.points.empty() ? Point{} : item.points.front();
            return std::tuple{at, at.x, item.points.size()};
        });
    }

private:
    template <class Item, class Place>
    void each(const std::vector<Item>& items, Kind kind, Place place) {
        for (std::size_t i = 0; i < items.size(); ++i) {
            const Item& item = items[i];
            // The staves' lines and the stems are the notes' own.
            if (!range_.has(item.measure) || item.role == Role::StaffLine ||
                item.role == Role::LedgerLine || item.role == Role::Stem) {
                continue;
            }
            const auto [from, right, what] = place(item);
            const SystemBox* system = systemOf(item.measure);
            const std::ptrdiff_t start = columnAt(system, from.x);
            into_.push_back({.drawn = {.kind = kind,
                                       .role = item.role,
                                       .voice = item.voice,
                                       .measure = item.measure,
                                       .what = what,
                                       .column = start - firstOf(item.measure),
                                       .columns = columnAt(system, right) - start},
                             .y = from.y - (system != nullptr ? system->y : 0.0),
                             .page = index_,
                             .item = i});
        }
    }

    [[nodiscard]] const SystemBox* systemOf(std::size_t measure) const {
        const auto at = std::ranges::find_if(page_.systems, [measure](const SystemBox& box) {
            return measure >= box.firstMeasure && measure < box.firstMeasure + box.measureCount;
        });
        return at == page_.systems.end() ? nullptr : std::to_address(at);
    }
    // The first column of `measure`, by its number on the page.
    [[nodiscard]] std::ptrdiff_t firstOf(std::size_t measure) const {
        return std::ranges::lower_bound(page_.columns, measure, {}, &ColumnBox::measure) -
               page_.columns.begin();
    }
    // The last column of `system` that starts by `x`, by its number on the
    // page; one before its first when none does.
    [[nodiscard]] std::ptrdiff_t columnAt(const SystemBox* system, double x) const {
        if (system == nullptr) {
            return 0;
        }
        const auto first = page_.columns.begin() + firstOf(system->firstMeasure);
        const auto last =
            page_.columns.begin() + firstOf(system->firstMeasure + system->measureCount);
        return std::ranges::upper_bound(first, last, x + kBeforeColumn, {}, &ColumnBox::x) -
               page_.columns.begin() - 1;
    }

    const DisplayList& page_;
    std::size_t index_;
    Range range_;
    std::vector<Placed>& into_;
};

std::vector<Placed> placed(const SharedPages& pages, Range range) {
    std::vector<Placed> items;
    for (std::size_t p = 0; p < pages.size(); ++p) {
        Reader(*pages[p], p, range, items).read();
    }
    std::ranges::stable_sort(items, {}, &Placed::drawn);
    return items;
}

// Of `after`, all drawn alike, more than `before` has: the ones farthest from
// any of those, as many as there are more.
void pickNew(std::span<const Placed> before, std::span<const Placed> after,
             std::vector<const Placed*>& news) {
    std::vector<std::pair<double, const Placed*>> far;
    far.reserve(after.size());
    for (const Placed& item : after) {
        double nearest = std::numeric_limits<double>::infinity();
        for (const Placed& old : before) {
            nearest = std::min(nearest, std::abs(old.y - item.y));
        }
        far.emplace_back(nearest, &item);
    }
    std::ranges::stable_sort(far, std::ranges::greater{}, &std::pair<double, const Placed*>::first);
    for (std::size_t i = 0; i < after.size() - before.size(); ++i) {
        news.push_back(far[i].second);
    }
}

void markItem(DisplayList& page, const Placed& item) {
    switch (item.drawn.kind) {
    case Kind::Glyph:
        page.glyphs[item.item].voice = kTriedVoice;
        break;
    case Kind::Line:
        page.lines[item.item].voice = kTriedVoice;
        break;
    case Kind::Text:
        page.texts[item.item].voice = kTriedVoice;
        break;
    case Kind::Curve:
        page.curves[item.item].voice = kTriedVoice;
        break;
    case Kind::Polygon:
        page.polygons[item.item].voice = kTriedVoice;
        break;
    }
}

} // namespace

SharedPages markTried(const SharedPages& before, SharedPages after, std::size_t first,
                      std::size_t last) {
    const Range range{.first = first, .last = last};
    const std::vector<Placed> old = placed(before, range);
    const std::vector<Placed> now = placed(after, range);
    std::vector<const Placed*> news;
    for (auto at = now.begin(); at != now.end();) {
        const auto alike = std::ranges::equal_range(old, at->drawn, {}, &Placed::drawn);
        const auto end = std::ranges::upper_bound(at, now.end(), at->drawn, {}, &Placed::drawn);
        if (std::ranges::distance(alike) < end - at) {
            pickNew({alike.begin(), alike.end()}, {at, end}, news);
        }
        at = end;
    }
    std::ranges::stable_sort(news, {}, &Placed::page);
    for (auto at = news.begin(); at != news.end();) {
        const std::size_t page = (*at)->page;
        auto marked = std::make_shared<DisplayList>(*after[page]);
        for (; at != news.end() && (*at)->page == page; ++at) {
            markItem(*marked, **at);
        }
        after[page] = std::move(marked);
    }
    return after;
}

} // namespace ghostnote::notation
