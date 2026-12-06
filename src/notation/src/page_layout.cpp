// SPDX-License-Identifier: AGPL-3.0-or-later
// Line breaking, justification and pages (ADR-0014).
#include <ghostnote/core/parallel.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tempo.hpp>
#include <ghostnote/notation/page_layout.hpp>

#include "layout_common.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <iterator>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace ghostnote::notation {

namespace {

using detail::kMaxShrink;
using detail::MeasureWidth;

constexpr double kLinePenalty = 0.02; // per system, so that fewer win when spacing is alike
constexpr double kShrinkCost = 6.25; // tightening by kMaxShrink costs as much as stretching by half
constexpr double kOverfull = 1e6;    // a measure wider than the page
// A system starting at a measure kept with the one before (ADR-0152): more
// than any spacing costs, less than an overfull system.
constexpr double kKeepBroken = 1e5;
constexpr int kBisections = 60;
constexpr double kMaxSpread = 8.0; // added at most between systems to fill a page
constexpr std::size_t kParallelMeasures = 48;
// Items copied into pages before filling them on several threads pays: one
// track's 21 pages (40k items) copy faster than threads start.
constexpr std::size_t kParallelItems = 200'000;

constexpr double kTitleSize = 4.4;
constexpr double kSubtitleSize = 2.8;
constexpr double kArtistSize = 2.4;
constexpr double kCreditSize = 1.8;   // words, music, copyright and page numbers
constexpr double kCreditGap = 0.7;    // between lines of credits
constexpr double kCreditsBelow = 3.0; // between the credits and the first system

// A system: measures [first, last) of the laid out range, at `stretch`.
struct Line {
    std::size_t first = 0;
    std::size_t last = 0;
    double stretch = 0.0;
};

// The width of the system of measures [first, last) at `stretch`.
double lineWidth(std::span<const MeasureWidth> widths, std::size_t first, std::size_t last,
                 double stretch) {
    double width = widths[first].before(true) + detail::kFirstNoteGap;
    for (std::size_t m = first; m < last; ++m) {
        if (m > first) {
            width += widths[m].before(false) + detail::kBarlineGap;
        }
        width += widths[m].width(stretch) + widths[m].barline;
    }
    return width;
}

// Sums for one candidate system, grown a measure at a time.
struct Candidate {
    double room = 0.0; // the width it has to fill
    double natural = 0.0;
    double tightest = 0.0; // at -kMaxShrink
    double ideal = 0.0;
};

class LineBreaker {
public:
    // `indent` is taken from the width of the first system, `braces` from
    // the width of every system. `layouts` are the measure layouts of the
    // measures, one each, or none (ADR-0152).
    LineBreaker(std::span<const MeasureWidth> widths, double width, double indent, double braces,
                double lastFill, std::span<const core::MeasureLayout> layouts)
        : widths_(widths), layouts_(layouts), width_(width - braces), indent_(indent),
          lastFill_(lastFill) {
        natural_.reserve(widths.size());
        tightest_.reserve(widths.size());
        ideal_.reserve(widths.size());
        for (const MeasureWidth& measure : widths) {
            natural_.push_back(measure.width(0.0));
            tightest_.push_back(measure.width(-kMaxShrink));
            ideal_.push_back(measure.ideal());
        }
    }

    // The breaks that make the systems' spacing most even: the least sum of
    // squared stretches, tightening costing more than stretching. Stored
    // system and page breaks start a system, so no candidate runs over one
    // and the problem splits there; a system starting at a kept measure costs
    // kKeepBroken (ADR-0152).
    [[nodiscard]] std::vector<Line> best() const {
        const std::size_t count = widths_.size();
        std::vector<double> cost(count + 1, std::numeric_limits<double>::infinity());
        std::vector<std::size_t> from(count + 1, 0);
        cost[0] = 0.0;
        for (std::size_t first = 0; first < count; ++first) {
            Candidate line = start(first);
            const double keep =
                first > 0 && breakAt(first) == core::Break::Keep ? kKeepBroken : 0.0;
            for (std::size_t last = first + 1; last <= count; ++last) {
                add(line, first, last - 1);
                if (last > first + 1 && line.tightest > line.room) {
                    break;
                }
                const double total = cost[first] + keep + lineCost(line, endsAtBreak(last));
                if (total < cost[last]) {
                    cost[last] = total;
                    from[last] = first;
                }
                if (line.tightest > line.room || forced(last)) {
                    break;
                }
            }
        }
        std::vector<Line> lines;
        for (std::size_t last = count; last > 0; last = from[last]) {
            lines.push_back(Line{.first = from[last], .last = last});
        }
        std::ranges::reverse(lines);
        for (Line& line : lines) {
            line.stretch = stretchFor(line);
        }
        return lines;
    }

    // Systems of `perSystem` measures.
    [[nodiscard]] std::vector<Line> every(std::size_t perSystem) const {
        std::vector<Line> lines;
        for (std::size_t first = 0; first < widths_.size(); first += perSystem) {
            Line line{.first = first, .last = std::min(widths_.size(), first + perSystem)};
            line.stretch = stretchFor(line);
            lines.push_back(line);
        }
        return lines;
    }

private:
    [[nodiscard]] core::Break breakAt(std::size_t m) const {
        return m < layouts_.size() ? layouts_[m].breakBefore : core::Break::Auto;
    }

    // Whether a stored break starts a system at measure `m`.
    [[nodiscard]] bool forced(std::size_t m) const {
        const core::Break kind = breakAt(m);
        return kind == core::Break::System || kind == core::Break::Page;
    }

    // Whether a system ending before measure `last` ends where one must: at
    // the end, or at a stored break. It is then justified as the last system.
    [[nodiscard]] bool endsAtBreak(std::size_t last) const {
        return last == widths_.size() || forced(last);
    }

    [[nodiscard]] Candidate start(std::size_t first) const {
        const double fixed =
            widths_[first].before(true) + detail::kFirstNoteGap - detail::kBarlineGap;
        return Candidate{.room = first == 0 ? width_ - indent_ : width_,
                         .natural = fixed,
                         .tightest = fixed,
                         .ideal = 0.0};
    }

    void add(Candidate& line, std::size_t first, std::size_t m) const {
        const double around =
            (m > first ? widths_[m].before(false) : 0.0) + detail::kBarlineGap + widths_[m].barline;
        line.natural += natural_[m] + around;
        line.tightest += tightest_[m] + around;
        line.ideal += ideal_[m];
    }

    [[nodiscard]] bool ragged(const Candidate& line, bool last) const {
        return last && line.natural <= line.room && line.natural < lastFill_ * line.room;
    }

    [[nodiscard]] double lineCost(const Candidate& line, bool last) const {
        if (line.tightest > line.room) {
            return kOverfull + line.tightest - line.room;
        }
        if (ragged(line, last)) {
            return kLinePenalty;
        }
        if (line.natural <= line.room) {
            const double stretch = (line.room - line.natural) / line.ideal;
            return stretch * stretch + kLinePenalty;
        }
        const double shrink =
            kMaxShrink * (line.natural - line.room) / (line.natural - line.tightest);
        return kShrinkCost * shrink * shrink + kLinePenalty;
    }

    // The stretch that makes the system exactly as wide as the page, 0 for a
    // short last system and -kMaxShrink for one that cannot fit.
    [[nodiscard]] double stretchFor(const Line& line) const {
        Candidate sums = start(line.first);
        for (std::size_t m = line.first; m < line.last; ++m) {
            add(sums, line.first, m);
        }
        if (sums.tightest >= sums.room) {
            return sums.natural <= sums.room ? 0.0 : -kMaxShrink;
        }
        if (sums.natural <= sums.room) {
            return ragged(sums, endsAtBreak(line.last)) ? 0.0
                                                        : (sums.room - sums.natural) / sums.ideal;
        }
        // Tightening is not linear (springs stop at their ink): bisect.
        double low = -kMaxShrink;
        double high = 0.0;
        for (int i = 0; i < kBisections; ++i) {
            const double middle = (low + high) / 2;
            if (lineWidth(widths_, line.first, line.last, middle) > sums.room) {
                high = middle;
            } else {
                low = middle;
            }
        }
        return low;
    }

    std::span<const MeasureWidth> widths_;
    std::span<const core::MeasureLayout> layouts_;
    double width_;
    double indent_;
    double lastFill_;
    std::vector<double> natural_;
    std::vector<double> tightest_;
    std::vector<double> ideal_;
};

TextItem creditText(std::string text, Point origin, double size, TextAlign align,
                    std::size_t measure) {
    TextItem item;
    item.text = std::move(text);
    item.origin = origin;
    item.size = size;
    item.align = align;
    item.role = Role::Credit;
    item.measure = measure;
    return item;
}

// Title, subtitle and artist centred at the top of the first page, words by on
// the left and music by on the right under them. Returns where they end.
double addCredits(DisplayList& page, const core::SongInfo& info, const PageLayoutOptions& options,
                  std::size_t measure) {
    double y = options.margin;
    double below = 0.0; // descent of the line above
    bool any = false;
    const auto line = [&](const std::string& text, double size) {
        if (text.empty()) {
            return;
        }
        y += below + (any ? kCreditGap : 0.0) + detail::kTextAscent * size;
        page.texts.push_back(
            creditText(text, {options.width / 2, y}, size, TextAlign::Centre, measure));
        below = detail::kTextDescent * size;
        any = true;
    };
    line(info.title, kTitleSize);
    line(info.subtitle, kSubtitleSize);
    line(info.artist, kArtistSize);
    if (!info.words.empty() || !info.music.empty()) {
        y += below + (any ? kCreditGap : 0.0) + detail::kTextAscent * kCreditSize;
        if (!info.words.empty()) {
            page.texts.push_back(creditText("Words by " + info.words, {options.margin, y},
                                            kCreditSize, TextAlign::Left, measure));
        }
        if (!info.music.empty()) {
            page.texts.push_back(creditText("Music by " + info.music,
                                            {options.width - options.margin, y}, kCreditSize,
                                            TextAlign::Right, measure));
        }
        below = detail::kTextDescent * kCreditSize;
        any = true;
    }
    return any ? y + below + kCreditsBelow : options.margin;
}

DisplayList blankPage(const PageLayoutOptions& options) {
    DisplayList page;
    page.width = options.width;
    page.top = 0.0;
    page.bottom = options.height;
    return page;
}

} // namespace

core::LayoutScope layoutScope(std::span<const StaffSelection> staves) {
    const auto oneTrack = [&](const StaffSelection& staff) {
        return staff.track == staves.front().track;
    };
    if (!staves.empty() && std::ranges::all_of(staves, oneTrack)) {
        return core::LayoutScope::ofTrack(staves.front().track);
    }
    return core::LayoutScope::song();
}

namespace {

const DisplayList& pageOf(const DisplayList& page) noexcept {
    return page;
}

const DisplayList& pageOf(const std::shared_ptr<const DisplayList>& page) noexcept {
    return *page;
}

template <class Page>
std::vector<std::pair<std::size_t, core::Break>>
breaksOf(std::span<const Page> pages, std::size_t first, std::size_t last,
         std::span<const core::MeasureLayout> current) {
    std::vector<std::pair<std::size_t, core::Break>> breaks;
    for (const Page& page : pages) {
        for (const SystemBox& system : pageOf(page).systems) {
            const std::size_t end = std::min(system.firstMeasure + system.measureCount, last);
            for (std::size_t m = std::max(system.firstMeasure, first); m < end; ++m) {
                const bool pageBreak =
                    m < current.size() && current[m].breakBefore == core::Break::Page;
                if (m == 0 || pageBreak) {
                    continue;
                }
                breaks.emplace_back(m, m == system.firstMeasure ? core::Break::System
                                                                : core::Break::Keep);
            }
        }
    }
    return breaks;
}

} // namespace

std::vector<std::pair<std::size_t, core::Break>>
lockedBreaks(std::span<const DisplayList> pages, std::size_t first, std::size_t last,
             std::span<const core::MeasureLayout> current) {
    return breaksOf(pages, first, last, current);
}

std::vector<std::pair<std::size_t, core::Break>>
lockedBreaks(std::span<const std::shared_ptr<const DisplayList>> pages, std::size_t first,
             std::size_t last, std::span<const core::MeasureLayout> current) {
    return breaksOf(pages, first, last, current);
}

PageLayoutOptions pageOptions(const Paper& paper, double staffSpace, double margin) {
    PageLayoutOptions options;
    options.width = paper.width / staffSpace;
    options.height = paper.height / staffSpace;
    options.margin = margin / staffSpace;
    return options;
}

PageLayoutOptions pageOptions(const core::LayoutSettings& settings) {
    PageLayoutOptions options =
        pageOptions(Paper{.width = settings.paperWidth, .height = settings.paperHeight},
                    settings.staffSpace, settings.margin);
    options.density = settings.density / 100.0;
    options.staffDistance = settings.staffDistance;
    options.staffInkGap = settings.staffInkGap;
    options.systemDistance = settings.systemDistance;
    options.systemInkGap = settings.systemInkGap;
    options.lastSystemFill = settings.lastSystemFill;
    return options;
}

namespace {

// The measures a page layout lays out: [first, last), on lines `width` wide.
struct Span {
    std::size_t first = 0;
    std::size_t last = 0;
    double width = 0.0;
};

Span checkedSpan(const core::Song& song, std::span<const StaffSelection> staves,
                 const PageLayoutOptions& options) {
    if (staves.empty()) {
        throw std::invalid_argument("layoutPages: no staves");
    }
    if (options.firstMeasure >= song.measureCount()) {
        throw std::out_of_range("layoutPages: no measure " + std::to_string(options.firstMeasure));
    }
    const double width = options.width - 2 * options.margin;
    if (width <= 0.0 || (options.height > 0.0 && options.height <= 2 * options.margin)) {
        throw std::invalid_argument("layoutPages: the margins leave no room");
    }
    if (!(options.density > 0.0)) {
        throw std::invalid_argument("layoutPages: the density must be more than 0");
    }
    if (options.stripHeight < 0.0 || (options.stripHeight > 0.0 && options.height > 0.0)) {
        throw std::invalid_argument(
            "layoutPages: strips need a positive height, and a page height of 0");
    }
    const std::size_t first = options.firstMeasure;
    return Span{.first = first,
                .last = first + std::min(options.measureCount, song.measureCount() - first),
                .width = width};
}

unsigned threadsFor(const PageLayoutOptions& options, const Span& span) {
    return core::threadsFor(options.threads, span.last - span.first, kParallelMeasures,
                            span.last - span.first);
}

// The measure layouts of the span's measures in the scope the staves read
// (ADR-0152), or none.
std::span<const core::MeasureLayout>
layoutsOf(const core::Song& song, std::span<const StaffSelection> staves, const Span& span) {
    const core::MeasureLayouts& layouts = song.measureLayouts(layoutScope(staves));
    if (!layouts) {
        return {};
    }
    return std::span(*layouts).subspan(span.first, span.last - span.first);
}

std::vector<Line> breakLines(const core::Song& song, std::span<const StaffSelection> staves,
                             std::span<const MeasureWidth> widths, const Span& span,
                             const PageLayoutOptions& options) {
    const LineBreaker breaker(widths, span.width, detail::nameIndent(song, staves),
                              detail::braceRoom(staves), options.lastSystemFill,
                              layoutsOf(song, staves, span));
    return options.measuresPerSystem > 0 ? breaker.every(options.measuresPerSystem)
                                         : breaker.best();
}

// One system: the first carries the track names, the others the
// number of their first measure.
DisplayList layOutLine(const core::Song& song, std::span<const StaffSelection> staves,
                       const EngravingFont& font, const Span& span, const Line& line,
                       const PageLayoutOptions& options) {
    return detail::layoutLine(song, staves, font, span.first + line.first, span.first + line.last,
                              {.stretch = line.stretch,
                               .numbered = line.first > 0,
                               .named = line.first == 0,
                               .density = options.density,
                               .staffDistance = options.staffDistance,
                               .staffInkGap = options.staffInkGap});
}

// How many items each list of a display list holds, in the order
// forEachItemList() gives the lists: where the items of a system start or end
// on its page.
constexpr std::size_t kItemLists = 10;
using ItemCounts = std::array<std::size_t, kItemLists>;

// Calls `each` with every item list of a display list, as a member pointer, in
// the order of ItemCounts.
template <class Each>
void forEachItemList(const Each& each) {
    each(&DisplayList::systems);
    each(&DisplayList::staves);
    each(&DisplayList::measures);
    each(&DisplayList::columns);
    each(&DisplayList::glyphs);
    each(&DisplayList::lines);
    each(&DisplayList::beams);
    each(&DisplayList::texts);
    each(&DisplayList::curves);
    each(&DisplayList::polygons);
}

ItemCounts countsOf(const DisplayList& list) {
    ItemCounts counts{};
    std::size_t i = 0;
    forEachItemList([&](auto member) { counts.at(i++) = (list.*member).size(); });
    return counts;
}

// The items worth filling pages on several threads for: the glyphs, lines,
// beams, texts and curves.
std::size_t drawnItems(const ItemCounts& counts) {
    return counts[4] + counts[5] + counts[6] + counts[7] + counts[8];
}

// Where the items of a system are on its page: from `first` to `last` in each
// list.
struct ItemRange {
    ItemCounts first{};
    ItemCounts last{};
};

// Where the items of a system come from when its page is filled: laid out now
// (`list`), moved to where stacking puts it; or already on a page filled
// before (`page`, at `range`), at the very place it goes, copied as they are.
struct SystemItems {
    const DisplayList* list = nullptr;
    const DisplayList* page = nullptr;
    ItemRange range;
};

ItemCounts countsOf(const SystemItems& from) {
    if (from.list != nullptr) {
        return countsOf(*from.list);
    }
    ItemCounts counts{};
    for (std::size_t i = 0; i < kItemLists; ++i) {
        counts.at(i) = from.range.last.at(i) - from.range.first.at(i);
    }
    return counts;
}

// Appends the items of `from` in `range` to `to`, as they are.
void copyItems(DisplayList& to, const DisplayList& from, const ItemRange& range) {
    std::size_t i = 0;
    forEachItemList([&](auto member) {
        const auto& items = from.*member;
        auto& into = to.*member;
        into.insert(into.end(), items.begin() + static_cast<std::ptrdiff_t>(range.first.at(i)),
                    items.begin() + static_cast<std::ptrdiff_t>(range.last.at(i)));
        ++i;
    });
}

// Where stacking puts the systems, worked out from their boxes alone: page p
// holds systems [first, first + count), each moved down by its offset. The
// first page is blank but for the credits.
struct Placement {
    struct Page {
        std::size_t first = 0;
        std::size_t count = 0;
        double bottom = 0.0; // of the page
    };
    DisplayList firstPage;
    std::vector<Page> pages;
    std::vector<double> offsets; // of each system
};

// Whether `options` ask for strips (ADR-0245).
bool inStrips(const PageLayoutOptions& options) {
    return options.height <= 0.0 && options.stripHeight > 0.0;
}

// Systems stacked as on one endless page, cut into strips at most
// `options.stripHeight` high halfway between the ink of two systems, each
// strip holding as many as fit and a system higher than a strip one of its own
// (ADR-0245, as ADR-0057 cut the page). Each strip's systems are moved down
// from its own top: the first strip's like the page's, under the credits; a
// later strip's first system as far under its top as it was under the cut. So
// a strip depends on its systems and the one before it alone, and comes out
// the same whatever an edit did to the strips before it.
Placement placeStrips(const core::Song& song, std::span<const SystemBox> boxes, std::size_t first,
                      const PageLayoutOptions& options) {
    Placement placement;
    placement.firstPage = blankPage(options);
    placement.offsets.resize(boxes.size());
    const double top = options.credits
                           ? addCredits(placement.firstPage, song.info(), options, first)
                           : options.margin;
    if (boxes.empty()) {
        placement.pages.push_back({.first = 0, .count = 0, .bottom = options.margin});
        return placement;
    }
    // Where system s goes under system s - 1 at `y`, as on a page.
    const auto under = [&](std::size_t s, double y) {
        return std::max(y + boxes[s - 1].height + options.systemDistance,
                        y + boxes[s - 1].bottom + options.systemInkGap - boxes[s].top);
    };
    // Halfway between the ink of system s - 1 at `y` and of system s under it.
    const auto cutAbove = [&](std::size_t s, double y) {
        return (y + boxes[s - 1].bottom + under(s, y) + boxes[s].top) / 2;
    };
    std::vector<double>& ys = placement.offsets;
    std::size_t opened = 0; // the first system of the strip being filled
    ys[0] = top - boxes[0].top;
    for (std::size_t s = 1; s < boxes.size(); ++s) {
        const double y = under(s, ys[s - 1]);
        // Where the strip would end with system s in it: halfway to the next
        // system, or a margin under the last.
        const double end =
            s + 1 < boxes.size() ? cutAbove(s + 1, y) : y + boxes[s].bottom + options.margin;
        if (end > options.stripHeight) {
            const double cut = cutAbove(s, ys[s - 1]);
            placement.pages.push_back({.first = opened, .count = s - opened, .bottom = cut});
            opened = s;
            ys[s] = (under(s, 0.0) - boxes[s - 1].bottom - boxes[s].top) / 2;
        } else {
            ys[s] = y;
        }
    }
    const std::size_t last = boxes.size() - 1;
    placement.pages.push_back({.first = opened,
                               .count = boxes.size() - opened,
                               .bottom = ys[last] + boxes[last].bottom + options.margin});
    return placement;
}

// Systems stacked from the top margin down; a full page spreads them to its
// bottom margin, each gap growing at most kMaxSpread. A stored page break (in
// `layouts`, from measure `first` on) starts a page, not spread to the bottom
// margin, unless the page is as long as the music (ADR-0152). Strips are
// placeStrips()'.
Placement placeSystems(const core::Song& song, std::span<const SystemBox> boxes, std::size_t first,
                       std::span<const core::MeasureLayout> layouts,
                       const PageLayoutOptions& options) {
    if (inStrips(options)) {
        return placeStrips(song, boxes, first, options);
    }
    Placement placement;
    placement.firstPage = blankPage(options);
    placement.offsets.resize(boxes.size());
    double top = options.credits ? addCredits(placement.firstPage, song.info(), options, first)
                                 : options.margin;
    const double bottom = options.height > 0.0 ? options.height - options.margin
                                               : std::numeric_limits<double>::infinity();
    std::vector<double> ys(boxes.size());
    std::size_t opened = 0; // the first system of the page being filled
    const auto flush = [&](std::size_t end, bool full) {
        const std::size_t count = end - opened;
        double extra = 0.0; // added to each gap
        if (full && count > 1) {
            const double room = bottom - ys[end - 1] - boxes[end - 1].bottom;
            extra = std::clamp(room / static_cast<double>(count - 1), 0.0, kMaxSpread);
        }
        for (std::size_t k = 0; k < count; ++k) {
            placement.offsets[opened + k] = ys[opened + k] + extra * static_cast<double>(k);
        }
        placement.pages.push_back({.first = opened, .count = count, .bottom = options.height});
        opened = end;
    };
    double previousY = 0.0;
    double previousHeight = 0.0;
    double previousBottom = 0.0;
    for (std::size_t s = 0; s < boxes.size(); ++s) {
        const SystemBox& box = boxes[s];
        double y = top - box.top;
        if (s > opened) {
            y = std::max(previousY + previousHeight + options.systemDistance,
                         previousBottom + options.systemInkGap - box.top);
            const std::size_t at = box.firstMeasure - first;
            const bool pageBreak = options.height > 0.0 && at < layouts.size() &&
                                   layouts[at].breakBefore == core::Break::Page;
            if (pageBreak || y + box.bottom > bottom) {
                flush(s, !pageBreak);
                top = options.margin;
                y = top - box.top;
            }
        }
        ys[s] = y;
        previousY = y;
        previousHeight = box.height;
        previousBottom = y + box.bottom;
    }
    flush(boxes.size(), false);
    if (options.height <= 0.0) {
        placement.pages.front().bottom = previousBottom + options.margin;
    }
    return placement;
}

// Page `p` of `placement`: the items of its systems as `from` gives them, then
// its number, or on the first page the copyright; a strip has no number, and
// the last strip the copyright. When `at` is not empty, sets `at[s]` to where
// the items of each system s of the page went.
DisplayList fillPage(const core::Song& song, Placement& placement, std::size_t p,
                     std::span<const SystemItems> from, std::size_t first,
                     const PageLayoutOptions& options, std::span<ItemRange> at) {
    const Placement::Page& layout = placement.pages[p];
    DisplayList page = p == 0 ? std::move(placement.firstPage) : blankPage(options);
    page.bottom = layout.bottom;
    const std::size_t end = layout.first + layout.count;
    ItemCounts room = countsOf(page);
    for (std::size_t s = layout.first; s < end; ++s) {
        const ItemCounts counts = countsOf(from[s]);
        for (std::size_t i = 0; i < kItemLists; ++i) {
            room.at(i) += counts.at(i);
        }
    }
    std::size_t list = 0;
    forEachItemList([&](auto member) { (page.*member).reserve(room.at(list++)); });
    for (std::size_t s = layout.first; s < end; ++s) {
        const ItemCounts start = at.empty() ? ItemCounts{} : countsOf(page);
        if (from[s].list != nullptr) {
            detail::appendShifted(page, *from[s].list, options.margin, placement.offsets[s]);
        } else {
            copyItems(page, *from[s].page, from[s].range);
        }
        if (!at.empty()) {
            at[s] = {.first = start, .last = countsOf(page)};
        }
    }
    if (options.credits) {
        const double baseline = page.bottom - options.margin / 2;
        const bool strips = inStrips(options);
        if (p > 0 && !strips) {
            page.texts.push_back(creditText(std::to_string(p + 1), {options.width / 2, baseline},
                                            kCreditSize, TextAlign::Centre,
                                            page.systems.front().firstMeasure));
        } else if ((!strips || p + 1 == placement.pages.size()) && !song.info().copyright.empty()) {
            page.texts.push_back(creditText(song.info().copyright, {options.width / 2, baseline},
                                            kCreditSize, TextAlign::Centre, first));
        }
    }
    return page;
}

// The threads to fill pages on: one below kParallelItems items to copy, since
// threads cost more than one track's items.
unsigned fillThreads(std::size_t items, unsigned threads, std::size_t pages) {
    return items < kParallelItems ? 1U : std::min<unsigned>(threads, static_cast<unsigned>(pages));
}

// The systems stacked into pages, with the credits and page numbers. The
// systems are copied, so they can be kept; the pages are filled on `threads`.
std::vector<DisplayList> stackPages(const core::Song& song, std::span<const DisplayList> systems,
                                    std::size_t first, std::span<const core::MeasureLayout> layouts,
                                    const PageLayoutOptions& options, unsigned threads) {
    std::vector<SystemBox> boxes;
    boxes.reserve(systems.size());
    std::vector<SystemItems> from(systems.size());
    std::size_t items = 0;
    for (std::size_t s = 0; s < systems.size(); ++s) {
        boxes.push_back(systems[s].systems.front());
        from[s].list = &systems[s];
        items += drawnItems(countsOf(systems[s]));
    }
    Placement placement = placeSystems(song, boxes, first, layouts, options);
    std::vector<DisplayList> pages(placement.pages.size());
    core::forEachIndex(
        0, pages.size(), fillThreads(items, threads, pages.size()),
        [&](std::size_t p) { pages[p] = fillPage(song, placement, p, from, first, options, {}); });
    return pages;
}

} // namespace

std::vector<DisplayList> layoutPages(const core::Song& song, std::span<const StaffSelection> staves,
                                     const EngravingFont& font, const PageLayoutOptions& options) {
    const Span span = checkedSpan(song, staves, options);
    const unsigned threads = threadsFor(options, span);
    const std::vector<MeasureWidth> widths =
        detail::measureWidths(song, staves, font, span.first, span.last, threads, options.density);
    const std::vector<Line> lines = breakLines(song, staves, widths, span, options);

    // Every system on its own: they share nothing but the song.
    std::vector<DisplayList> systems(lines.size());
    core::forEachIndex(0, lines.size(),
                       std::min<unsigned>(threads, static_cast<unsigned>(lines.size())),
                       [&](std::size_t s) {
                           systems[s] = layOutLine(song, staves, font, span, lines[s], options);
                       });
    return stackPages(song, systems, span.first, layoutsOf(song, staves, span), options, threads);
}

// ---- PageLayoutCache (ADR-0052) -------------------------------------------------------

namespace {

// The tempo in force before each measure, as a system starting there reads it:
// the start tempo, then the last change of the measures before.
std::vector<core::Tempo> temposBefore(const core::Song& song) {
    std::vector<core::Tempo> tempos;
    tempos.reserve(song.measureCount());
    core::Tempo current = song.startTempo();
    for (std::size_t m = 0; m < song.measureCount(); ++m) {
        tempos.push_back(current);
        for (const core::TempoChange& change : song.measureHeader(m).tempoChanges) {
            current = change.tempo;
        }
    }
    return tempos;
}

// Whether what the staves' writers read of their tracks besides the measures
// is the same in both songs: names (the first system's, and its indent),
// instruments, clefs, tunings and capos.
bool sameTracks(const core::Song& before, const core::Song& now,
                std::span<const StaffSelection> staves) {
    for (const StaffSelection& selection : staves) {
        if (selection.track >= before.trackCount() || selection.track >= now.trackCount()) {
            return false;
        }
        const core::Track& was = before.track(selection.track);
        const core::Track& is = now.track(selection.track);
        if (was.name() != is.name() || was.instrument() != is.instrument() ||
            was.staffCount() != is.staffCount()) {
            return false;
        }
        for (std::size_t s = 0; s < is.staffCount(); ++s) {
            const core::Staff& a = was.staff(s);
            const core::Staff& b = is.staff(s);
            if (a.clef() != b.clef() || a.tuning() != b.tuning() || a.capo() != b.capo()) {
                return false;
            }
        }
    }
    return true;
}

constexpr std::size_t kNone = std::numeric_limits<std::size_t>::max();

// Marks in `measures` those where the sound changes of two versions of a
// track differ (ADR-0208): one added, taken away or to another program. The
// lists are in order of place, so one walk compares them.
void markSoundChanges(const core::Track& was, const core::Track& is, std::vector<bool>& measures) {
    const std::vector<core::MixChange>& a = was.mixChanges();
    const std::vector<core::MixChange>& b = is.mixChanges();
    if (a == b) {
        return;
    }
    const auto next = [](auto it, auto end) {
        return std::ranges::find(it, end, core::MixParameter::Program, &core::MixChange::parameter);
    };
    const auto mark = [&measures](std::size_t m) {
        if (m < measures.size()) {
            measures[m] = true;
        }
    };
    auto i = next(a.begin(), a.end());
    auto j = next(b.begin(), b.end());
    while (i != a.end() || j != b.end()) {
        if (j == b.end() || (i != a.end() && core::mixChangeBefore(*i, *j))) {
            mark(i->measure);
            i = next(i + 1, a.end());
        } else if (i == a.end() || core::mixChangeBefore(*j, *i)) {
            mark(j->measure);
            j = next(j + 1, b.end());
        } else {
            if (i->value != j->value) {
                mark(i->measure);
            }
            i = next(i + 1, a.end());
            j = next(j + 1, b.end());
        }
    }
}

// What differs between two versions of a song with as many measures.
struct Changes {
    struct StaffChanges {
        std::size_t content = kNone;
        std::size_t tuning = kNone;
    };

    std::vector<bool> measures;        // a header or a staff's content
    std::size_t firstHeader = kNone;   // the first measure whose header differs
    std::vector<StaffChanges> firstOn; // the first changes on each displayed staff
    // What the measure before reads of a measure to close: a staff's clef
    // change (ADR-0087), a repeat start that a double barline gives way to.
    std::vector<bool> closing;

    // Whether any of measures [from, to) differs, clipped to the song.
    [[nodiscard]] bool any(std::size_t from, std::size_t to) const {
        to = std::min(to, measures.size());
        for (std::size_t m = from; m < to; ++m) {
            if (measures[m]) {
                return true;
            }
        }
        return false;
    }
};

// Measures the two songs share compare by address.
Changes changesBetween(const core::Song& before, const core::Song& now,
                       std::span<const StaffSelection> staves) {
    Changes changes;
    changes.measures.assign(now.measureCount(), false);
    changes.firstOn.resize(staves.size());
    changes.closing.assign(now.measureCount(), false);
    if (&before == &now) {
        return changes;
    }
    // Measure 0 draws the start tempo, and every system after it reads it.
    if (before.startTempo() != now.startTempo()) {
        changes.measures.front() = true;
        changes.firstHeader = 0;
    }
    for (std::size_t m = 0; m < now.measureCount(); ++m) {
        if (before.measureHeader(m) != now.measureHeader(m)) {
            changes.measures[m] = true;
            changes.firstHeader = std::min(changes.firstHeader, m);
            changes.closing[m] =
                before.measureHeader(m).repeatStart != now.measureHeader(m).repeatStart;
            // Either half of a two-measure simile reads the meter two measures back.
            if (m + 2 < now.measureCount() &&
                before.measureHeader(m).timeSignature.measureLength() !=
                    now.measureHeader(m).timeSignature.measureLength()) {
                for (const StaffSelection& selection : staves) {
                    const auto repeat =
                        now.track(selection.track).staff(selection.staff).measure(m + 2).repeat;
                    if (repeat == core::MeasureRepeat::TwoFirst ||
                        repeat == core::MeasureRepeat::TwoSecond) {
                        changes.measures[m + 2] = true;
                        break;
                    }
                }
            }
        }
        for (std::size_t i = 0; i < staves.size(); ++i) {
            const StaffSelection& selection = staves[i];
            const core::Measure& a =
                before.track(selection.track).staff(selection.staff).measure(m);
            const core::Measure& b = now.track(selection.track).staff(selection.staff).measure(m);
            if (&a != &b && a != b) {
                changes.measures[m] = true;
                changes.firstOn[i].content = std::min(changes.firstOn[i].content, m);
                changes.closing[m] = changes.closing[m] || a.clef != b.clef;
                if (selection.view == StaffView::Tablature && a.tuning != b.tuning) {
                    changes.firstOn[i].tuning = std::min(changes.firstOn[i].tuning, m);
                }
            }
        }
    }
    // A track's sound changes are drawn above its first staff, not held in
    // its measures (ADR-0208). The staves of a track come together.
    for (std::size_t i = 0; i < staves.size(); ++i) {
        if (i == 0 || staves[i].track != staves[i - 1].track) {
            markSoundChanges(before.track(staves[i].track), now.track(staves[i].track),
                             changes.measures);
        }
    }
    // A gradual tempo change draws its word and dashed line on to the next
    // change, which picks the word (ADR-0082): where a measure's changes
    // differ, so do the measures of a ramp running into it or out of it.
    if (changes.firstHeader != kNone) {
        const auto changesIn = [](const core::Song& song, std::size_t m) -> const auto& {
            return song.measureHeader(m).tempoChanges;
        };
        const auto rampsOut = [&](std::size_t m) {
            return (!changesIn(before, m).empty() && changesIn(before, m).back().gradual) ||
                   (!changesIn(now, m).empty() && changesIn(now, m).back().gradual);
        };
        const auto hasChanges = [&](std::size_t m) {
            return !changesIn(before, m).empty() || !changesIn(now, m).empty();
        };
        const std::size_t count = now.measureCount();
        const auto mark = [&changes](std::size_t from, std::size_t to) { // [from, to)
            std::fill(changes.measures.begin() + static_cast<std::ptrdiff_t>(from),
                      changes.measures.begin() + static_cast<std::ptrdiff_t>(to), true);
        };
        for (std::size_t m = changes.firstHeader; m < count; ++m) {
            if (changesIn(before, m) == changesIn(now, m)) {
                continue;
            }
            std::size_t from = m; // just after the measure with changes before m
            while (from > 0 && !hasChanges(from - 1)) {
                --from;
            }
            std::size_t to = m + 1; // the measure with changes after m
            while (to < count && !hasChanges(to)) {
                ++to;
            }
            const bool rampIn = from > 0 && rampsOut(from - 1);
            if (rampIn) {
                mark(from - 1, m);
            }
            // A ramp out of m, or one that ran on through m without a change.
            const bool through =
                rampIn && (changesIn(before, m).empty() || changesIn(now, m).empty());
            if ((rampsOut(m) || through) && to < count) {
                mark(m, to + 1);
            }
        }
    }
    // The measures whose clef in force differs (ADR-0087): a clef change moves
    // the notes of every measure up to the next change.
    for (std::size_t i = 0; i < staves.size(); ++i) {
        if (changes.firstOn[i].content == kNone) {
            continue;
        }
        const core::Staff& was = before.track(staves[i].track).staff(staves[i].staff);
        const core::Staff& is = now.track(staves[i].track).staff(staves[i].staff);
        std::size_t m = changes.firstOn[i].content;
        core::Clef a = was.clefAt(m);
        core::Clef b = is.clefAt(m);
        while (true) {
            if (a != b) {
                changes.measures[m] = true;
            }
            if (++m == now.measureCount()) {
                break;
            }
            a = was.measure(m).clef.value_or(a);
            b = is.measure(m).clef.value_or(b);
        }
    }
    // Notes without positions get their frets from the effective tuning (ADR-0201).
    for (std::size_t i = 0; i < staves.size(); ++i) {
        std::size_t m = changes.firstOn[i].tuning;
        if (m == kNone) {
            continue;
        }
        const core::Staff& was = before.track(staves[i].track).staff(staves[i].staff);
        const core::Staff& is = now.track(staves[i].track).staff(staves[i].staff);
        const core::Tuning* a = was.tuningAt(m);
        const core::Tuning* b = is.tuningAt(m);
        bool differs = *a != *b;
        for (; m < now.measureCount(); ++m) {
            const auto& from = was.measure(m).tuning;
            const auto& to = is.measure(m).tuning;
            if (from || to) {
                a = from ? &*from : a;
                b = to ? &*to : b;
                differs = *a != *b;
            }
            changes.measures[m] = changes.measures[m] || differs;
        }
    }
    // The measures whose spacing differs (ADR-0152). A stored break changes
    // only where the systems break, which is worked out again anyway.
    const core::LayoutScope scope = layoutScope(staves);
    const core::MeasureLayouts& layoutsWere = before.measureLayouts(scope);
    const core::MeasureLayouts& layoutsAre = now.measureLayouts(scope);
    if (layoutsWere != layoutsAre) {
        const auto spacing = [](const core::MeasureLayouts& layouts, std::size_t m) {
            return layouts ? (*layouts)[m].spacing : core::MeasureLayout::kDefaultSpacing;
        };
        for (std::size_t m = 0; m < now.measureCount(); ++m) {
            if (spacing(layoutsWere, m) != spacing(layoutsAre, m)) {
                changes.measures[m] = true;
            }
        }
    }
    return changes;
}

} // namespace

struct PageLayoutCache::State {
    // A system laid out last: its line, its box as layoutLine() gave it, and
    // where stacking put it. Its items are held by its page alone (ADR-0244).
    struct System {
        Line line;
        SystemBox box;
        std::size_t page = 0;
        double offset = 0.0; // how far down it was moved onto the page
        ItemRange items;     // on the page
    };

    std::shared_ptr<const core::Song> song;
    std::vector<StaffSelection> staves;
    const EngravingFont* font = nullptr;
    PageLayoutOptions options;
    std::vector<MeasureWidth> widths; // of the measures laid out
    std::vector<System> systems;
    SharedPages pages; // handed back, and shared with whoever shows them
};

PageLayoutCache::PageLayoutCache() = default;
PageLayoutCache::~PageLayoutCache() = default;

PageLayoutCache::Reuse PageLayoutCache::lastReuse() const {
    const std::scoped_lock lock(mutex_);
    return reuse_;
}

std::size_t
PageLayoutCache::heldBytes(std::span<const std::shared_ptr<const DisplayList>> shown) const {
    const std::scoped_lock lock(mutex_);
    std::size_t bytes = 0;
    std::vector<const DisplayList*> kept;
    if (state_) {
        const State& state = *state_;
        bytes = sizeof(State) + (state.staves.capacity() * sizeof(StaffSelection)) +
                (state.widths.capacity() * sizeof(MeasureWidth)) +
                (state.systems.capacity() * sizeof(State::System)) +
                (state.pages.capacity() * sizeof(SharedPages::value_type)) +
                notation::heldBytes(std::span(state.pages));
        for (const MeasureWidth& width : state.widths) {
            bytes += width.springs.capacity() * sizeof(detail::Spring);
        }
        kept.reserve(state.pages.size());
        for (const auto& page : state.pages) {
            kept.push_back(page.get());
        }
        std::ranges::sort(kept);
    }
    for (const auto& page : shown) {
        if (page && !std::ranges::binary_search(kept, page.get())) {
            bytes += notation::heldBytes(*page);
        }
    }
    return bytes;
}

SharedPages PageLayoutCache::layout(std::shared_ptr<const core::Song> song,
                                    std::span<const StaffSelection> staves,
                                    const EngravingFont& font, const PageLayoutOptions& options) {
    if (!song) {
        throw std::invalid_argument("PageLayoutCache: no song");
    }
    const std::scoped_lock lock(mutex_);
    // Taken out while it lays out: an exception leaves the cache empty.
    std::unique_ptr<State> before = std::move(state_);
    const core::Song& now = *song;
    const Span span = checkedSpan(now, staves, options);
    const unsigned threads = threadsFor(options, span);

    const bool related = before && before->font == &font && before->options == options &&
                         std::ranges::equal(before->staves, staves) &&
                         before->song->measureCount() == now.measureCount() &&
                         sameTracks(*before->song, now, staves);
    Changes changes;
    if (related) {
        changes = changesBetween(*before->song, now, staves);
    }

    // Measure widths: a measure's own, and how it follows the one before.
    auto state = std::make_unique<State>();
    Reuse reuse{.measures = span.last - span.first};
    if (!related) {
        state->widths = detail::measureWidths(now, staves, font, span.first, span.last, threads,
                                              options.density);
        reuse.measured = reuse.measures;
    } else {
        state->widths = std::move(before->widths);
        // A measure's width depends on the one before (signature changes) and
        // on how the one after makes it close: the clef it changes to
        // (ADR-0087), a repeat start it opens with.
        const auto stale = [&changes](std::size_t m) {
            return changes.measures[m] || (m > 0 && changes.measures[m - 1]) ||
                   (m + 1 < changes.closing.size() && changes.closing[m + 1]);
        };
        for (std::size_t m = span.first; m < span.last;) {
            if (!stale(m)) {
                ++m;
                continue;
            }
            std::size_t end = m + 1;
            while (end < span.last && stale(end)) {
                ++end;
            }
            const std::vector<MeasureWidth> fresh =
                detail::measureWidths(now, staves, font, m, end, threads, options.density);
            std::ranges::copy(fresh,
                              state->widths.begin() + static_cast<std::ptrdiff_t>(m - span.first));
            reuse.measured += end - m;
            m = end;
        }
    }
    const std::vector<Line> lines = breakLines(now, staves, state->widths, span, options);

    // What a system reads from before its first measure: the tempo, if a
    // header before it changed, and on each staff whose notes before it
    // changed, the dynamic in force and the syllables held into it.
    std::optional<std::vector<core::Tempo>> temposWere;
    std::optional<std::vector<core::Tempo>> temposAre;
    const auto sameContext = [&](std::size_t first) {
        if (changes.firstHeader < first) {
            if (!temposWere) {
                temposWere = temposBefore(*before->song);
                temposAre = temposBefore(now);
            }
            if ((*temposWere)[first] != (*temposAre)[first]) {
                return false;
            }
        }
        for (std::size_t i = 0; i < staves.size(); ++i) {
            if (changes.firstOn[i].content < first) {
                const StaffSelection& selection = staves[i];
                const core::Staff& was =
                    before->song->track(selection.track).staff(selection.staff);
                const core::Staff& is = now.track(selection.track).staff(selection.staff);
                if (detail::dynamicBefore(was, first) != detail::dynamicBefore(is, first) ||
                    detail::heldInto(was, first) != detail::heldInto(is, first)) {
                    return false;
                }
            }
        }
        return true;
    };

    // Systems: one reused when it starts and ends where it did, at the same
    // stretch, and neither its measures nor their neighbours nor what it reads
    // from before it changed. Its items are on the page it was on.
    const std::size_t count = lines.size();
    state->systems.resize(count);
    std::vector<std::size_t> was(count, kNone); // the system before it reuses
    std::vector<std::size_t> fresh;
    std::size_t next = 0; // the first cached system that may still match
    for (std::size_t s = 0; s < count; ++s) {
        State::System& system = state->systems[s];
        system.line = lines[s];
        const std::size_t first = span.first + lines[s].first;
        const std::size_t last = span.first + lines[s].last;
        if (related) {
            while (next < before->systems.size() &&
                   before->systems[next].line.first < lines[s].first) {
                ++next;
            }
            if (next < before->systems.size()) {
                const State::System& old = before->systems[next];
                if (old.line.first == lines[s].first && old.line.last == lines[s].last &&
                    old.line.stretch == lines[s].stretch &&
                    !changes.any(first > 0 ? first - 1 : 0, last + 1) && sameContext(first)) {
                    system.box = old.box;
                    was[s] = next;
                }
            }
        }
        if (was[s] == kNone) {
            fresh.push_back(s);
        }
    }
    std::vector<DisplayList> lists(count); // of the systems laid out now
    std::vector<SystemItems> from(count);
    const auto layOut = [&](std::span<const std::size_t> which) {
        for (const std::size_t s : which) {
            from[s].list = &lists[s];
        }
        core::forEachIndex(
            0, which.size(), std::min<unsigned>(threads, static_cast<unsigned>(which.size())),
            [&](std::size_t k) {
                const std::size_t s = which[k];
                lists[s] = layOutLine(now, staves, font, span, state->systems[s].line, options);
                state->systems[s].box = lists[s].systems.front();
            });
    };
    layOut(fresh);

    std::vector<SystemBox> boxes;
    boxes.reserve(count);
    for (const State::System& system : state->systems) {
        boxes.push_back(system.box);
    }
    Placement placement =
        placeSystems(now, boxes, span.first, layoutsOf(now, staves, span), options);
    const std::size_t pageCount = placement.pages.size();
    std::vector<std::size_t> onPage(count);
    for (std::size_t p = 0; p < pageCount; ++p) {
        const Placement::Page& page = placement.pages[p];
        std::fill_n(onPage.begin() + static_cast<std::ptrdiff_t>(page.first), page.count, p);
    }

    // A page is handed back as it was (ADR-0244) when it holds the systems it
    // held, each reused at the place it had, and what is printed on it besides
    // them is as it was: the credits on the first page, the number on others,
    // the copyright on the last strip (ADR-0245).
    const bool strips = inStrips(options);
    const auto same = [&](std::size_t p) {
        const Placement::Page& page = placement.pages[p];
        const bool last = p + 1 == pageCount;
        if (!related || p >= before->pages.size() ||
            before->pages[p]->systems.size() != page.count ||
            before->pages[p]->bottom != page.bottom ||
            ((p == 0 || (strips && last)) && before->song->info() != now.info()) ||
            (strips && last != (p + 1 == before->pages.size()))) {
            return false;
        }
        for (std::size_t s = page.first; s < page.first + page.count; ++s) {
            if (was[s] == kNone || before->systems[was[s]].page != p ||
                before->systems[was[s]].offset != placement.offsets[s]) {
                return false;
            }
        }
        return true;
    };
    std::vector<char> kept(pageCount, 0);
    for (std::size_t p = 0; p < pageCount; ++p) {
        kept[p] = static_cast<char>(same(p));
    }
    // A reused system that lands elsewhere on a page filled again is laid out
    // again: its items are held moved to where it was. The others are copied
    // from where they are.
    std::vector<std::size_t> moved;
    for (std::size_t s = 0; s < count; ++s) {
        if (was[s] != kNone && kept[onPage[s]] == 0 &&
            before->systems[was[s]].offset != placement.offsets[s]) {
            moved.push_back(s);
        }
    }
    layOut(moved);
    for (std::size_t s = 0; s < count; ++s) {
        if (was[s] != kNone && from[s].list == nullptr) {
            const State::System& old = before->systems[was[s]];
            from[s].page = before->pages[old.page].get();
            from[s].range = old.items;
        }
    }

    // Pages: those left as they were handed back, the others filled again.
    state->pages.resize(pageCount);
    std::vector<std::size_t> filled;
    std::size_t items = 0;
    for (std::size_t p = 0; p < pageCount; ++p) {
        if (kept[p] != 0) {
            state->pages[p] = before->pages[p];
            continue;
        }
        filled.push_back(p);
        const Placement::Page& page = placement.pages[p];
        for (std::size_t s = page.first; s < page.first + page.count; ++s) {
            items += drawnItems(countsOf(from[s]));
        }
    }
    std::vector<ItemRange> at(count);
    core::forEachIndex(0, filled.size(), fillThreads(items, threads, filled.size()),
                       [&](std::size_t k) {
                           const std::size_t p = filled[k];
                           state->pages[p] = std::make_shared<const DisplayList>(
                               fillPage(now, placement, p, from, span.first, options, at));
                       });
    for (std::size_t s = 0; s < count; ++s) {
        State::System& system = state->systems[s];
        system.page = onPage[s];
        system.offset = placement.offsets[s];
        system.items = kept[onPage[s]] != 0 ? before->systems[was[s]].items : at[s];
    }
    reuse.systems = count;
    reuse.laidOut = fresh.size();
    reuse.moved = moved.size();
    reuse.pages = pageCount;
    reuse.kept = pageCount - filled.size();
    SharedPages pages = state->pages;

    state->song = std::move(song);
    state->staves.assign(staves.begin(), staves.end());
    state->font = &font;
    state->options = options;
    state_ = std::move(state);
    reuse_ = reuse;
    return pages;
}

} // namespace ghostnote::notation
