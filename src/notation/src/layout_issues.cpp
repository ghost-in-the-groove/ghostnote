// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/notation/display_geometry.hpp>
#include <ghostnote/notation/layout_issues.hpp>

#include "layout_common.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string_view>
#include <utility>
#include <vector>

namespace ghostnote::notation {

namespace {

// Roles whose ink is looked at, and the pairs among them that must never touch.
struct Pairs {
    std::array<bool, kRoleCount> looked{};
    std::array<std::array<bool, kRoleCount>, kRoleCount> apart{};

    constexpr void add(Role a, Role b) {
        const auto i = static_cast<std::size_t>(a);
        const auto j = static_cast<std::size_t>(b);
        looked[i] = true;
        looked[j] = true;
        apart[i][j] = true;
        apart[j][i] = true;
    }
};

// The marks written round the notes, each in a place of its own: none may go
// into another, nor into a notehead or a fret number (ADR-0478).
constexpr std::array kMarks{Role::Technique, Role::Articulation, Role::Dynamic,    Role::Navigation,
                            Role::Chord,     Role::BeatText,     Role::Fermata,    Role::Ornament,
                            Role::Fingering, Role::PalmMute,     Role::LetRing,    Role::Harmonic,
                            Role::Stroke,    Role::Whammy,       Role::OctaveLine, Role::Bend};

// What else is written on the staff and over it, which keeps off those marks,
// the notes and one another as well.
constexpr std::array kSigns{Role::Clef,     Role::KeySignature, Role::TimeSignature, Role::Rest,
                            Role::Dot,      Role::Parenthesis,  Role::Tuplet,        Role::Lyric,
                            Role::Pedal,    Role::Repeat,       Role::Volta,         Role::Tempo,
                            Role::Section,  Role::Tuning,       Role::Sound,         Role::Rig,
                            Role::Snapshot, Role::TrackName,    Role::MeasureNumber};

constexpr Pairs kPairs = [] {
    Pairs pairs;
    for (std::size_t i = 0; i < kMarks.size(); ++i) {
        for (std::size_t j = i; j < kMarks.size(); ++j) {
            pairs.add(kMarks[i], kMarks[j]);
        }
        pairs.add(kMarks[i], Role::Notehead);
        pairs.add(kMarks[i], Role::FretNumber);
    }
    for (std::size_t i = 0; i < kSigns.size(); ++i) {
        for (std::size_t j = i; j < kSigns.size(); ++j) {
            // Two ghost notes of a chord have theirs closer than they are high.
            if (kSigns[i] != Role::Parenthesis || kSigns[j] != Role::Parenthesis) {
                pairs.add(kSigns[i], kSigns[j]);
            }
        }
        for (const Role mark : kMarks) {
            pairs.add(kSigns[i], mark);
        }
        pairs.add(kSigns[i], Role::Notehead);
        pairs.add(kSigns[i], Role::Accidental);
        pairs.add(kSigns[i], Role::FretNumber);
    }
    pairs.add(Role::Notehead, Role::Notehead);
    pairs.add(Role::Notehead, Role::Accidental);
    pairs.add(Role::Accidental, Role::Accidental);
    pairs.add(Role::FretNumber, Role::FretNumber);
    // Only a system taller than its page reaches the notice at its foot.
    pairs.add(Role::Credit, Role::Credit);
    return pairs;
}();

bool looked(Role role) noexcept {
    return kPairs.looked[static_cast<std::size_t>(role)];
}

// Whether the lines and curves of `stroke` may not cross what is written with
// `other`. Those that join two numbers of the tablature only keep off numbers.
constexpr bool strokeApart(Role stroke, Role other) noexcept {
    switch (stroke) {
    case Role::Slur:
    case Role::Tie:
    case Role::Slide:
        return other == Role::FretNumber;
    case Role::Technique: // the stem of a tremolo sign goes through its strokes
    case Role::Bend:      // and its arcs join the notes a bend goes to
        if (other == stroke) {
            return false;
        }
        [[fallthrough]];
    case Role::Whammy:
    case Role::Vibrato:
    case Role::Arpeggio:
    case Role::PalmMute:
    case Role::LetRing:
        return other == Role::FretNumber || std::ranges::find(kMarks, other) != kMarks.end();
    default:
        return false;
    }
}

// Strokes are looked at in points this far apart.
constexpr double kStrokeStep = 0.25;

// The sweep runs in horizontal bands this high: an item is in every band its
// ink reaches, and an overlap is reported in the band that holds its top, so
// that each item meets only the few others at its height (the staves of a
// system would otherwise all be open at once).
constexpr double kBand = 2.0;

// Two voices reach one place by different sums.
constexpr double kSamePlace = 1e-6;

constexpr std::uint32_t kNoGlyph = std::numeric_limits<std::uint32_t>::max();

// The ink of one item in one band, and what tells two drawings of one glyph
// apart.
struct Ink {
    Rect box;
    Point origin;
    std::size_t measure = 0;
    std::uint32_t system = 0;
    std::int32_t band = 0;
    std::uint32_t order = 0;        // in the page's lists, so that sorting is stable
    std::uint32_t glyph = kNoGlyph; // none for a text
    Role role{};
};

// The inks of one system and band: from `first` up to `last`.
struct Row {
    std::size_t system = 0;
    std::int32_t band = 0;
    std::size_t first = 0;
    std::size_t last = 0;
};

// A point of a line or a curve, by the system and band it is in.
struct StrokePoint {
    std::size_t system = 0;
    std::int32_t band = 0;
    Point at;
};

std::int32_t bandOf(double y) noexcept {
    return static_cast<std::int32_t>(std::floor(y / kBand));
}

// The system of `page` whose ink holds the middle of `box`, or none.
std::size_t systemOf(const DisplayList& page, const Rect& box) {
    const double middle = box.y + (box.height / 2.0);
    const double centre = box.x + (box.width / 2.0);
    for (std::size_t s = 0; s < page.systems.size(); ++s) {
        const SystemBox& system = page.systems[s];
        if (middle >= system.top && middle <= system.bottom && centre >= system.x - 1.0 &&
            centre <= system.x + system.width + 1.0) {
            return s;
        }
    }
    return page.systems.empty() ? 0 : std::numeric_limits<std::size_t>::max();
}

// What two boxes share, which may be empty.
Rect common(const Rect& a, const Rect& b) {
    const double left = std::max(a.x, b.x);
    const double top = std::max(a.y, b.y);
    const double right = std::min(a.x + a.width, b.x + b.width);
    const double bottom = std::min(a.y + a.height, b.y + b.height);
    return {.x = left, .y = top, .width = right - left, .height = bottom - top};
}

// Finds the overlaps of one page at a time, keeping its buffers.
class OverlapFinder {
public:
    explicit OverlapFinder(const EngravingFont& font) : font_(font) {}

    void page(const DisplayList& list, std::size_t index, std::vector<LayoutIssue>& issues) {
        const std::size_t found = issues.size();
        sweep(list, index, issues);
        // Bands found them from the top: put them system by system, from the left.
        std::stable_sort(issues.begin() + static_cast<std::ptrdiff_t>(found), issues.end(),
                         [&list](const LayoutIssue& a, const LayoutIssue& b) {
                             const std::size_t first = systemOf(list, a.box);
                             const std::size_t second = systemOf(list, b.box);
                             return first != second ? first < second : a.box.x < b.box.x;
                         });
    }

private:
    void sweep(const DisplayList& list, std::size_t index, std::vector<LayoutIssue>& issues) {
        inks_.clear();
        collect(list);
        // By system and band, then from the left: a sweep compares each box
        // only with the boxes of its band that still reach over its left edge.
        std::ranges::sort(inks_, [](const Ink& a, const Ink& b) {
            if (a.system != b.system) {
                return a.system < b.system;
            }
            if (a.band != b.band) {
                return a.band < b.band;
            }
            if (a.box.x != b.box.x) {
                return a.box.x < b.box.x;
            }
            return a.order < b.order;
        });
        open_.clear();
        rows_.clear();
        for (std::size_t i = 0; i < inks_.size(); ++i) {
            const Ink& ink = inks_[i];
            if (rows_.empty() || ink.system != inks_[i - 1].system ||
                ink.band != inks_[i - 1].band) {
                open_.clear();
                rows_.push_back({.system = ink.system, .band = ink.band, .first = i, .last = i});
            }
            rows_.back().last = i + 1;
            std::erase_if(open_, [this, &ink](std::size_t j) {
                const Rect& box = inks_[j].box;
                return box.x + box.width <= ink.box.x + kOverlapTolerance;
            });
            for (const std::size_t j : open_) {
                check(inks_[j], ink, index, issues);
            }
            open_.push_back(i);
        }
        strokes(list, index, issues);
    }

    void collect(const DisplayList& list) {
        std::uint32_t order = 0;
        for (const GlyphItem& glyph : list.glyphs) {
            ++order;
            if (!looked(glyph.role)) {
                continue;
            }
            const Rect box = glyphInk(glyph, font_);
            if (box.width <= 0.0 || box.height <= 0.0) {
                continue;
            }
            add(list, Ink{.box = box,
                          .origin = glyph.origin,
                          .measure = glyph.measure,
                          .order = order,
                          .glyph = static_cast<std::uint32_t>(glyph.glyph),
                          .role = glyph.role});
        }
        for (const TextItem& text : list.texts) {
            ++order;
            // Of spaces alone: what clears a string under a mark on it.
            if (!looked(text.role) || text.text.find_first_not_of(' ') == std::string::npos) {
                continue;
            }
            add(list, Ink{.box = textInk(text),
                          .origin = text.origin,
                          .measure = text.measure,
                          .order = order,
                          .role = text.role});
        }
    }

    // The lines and curves over the marks they must keep off.
    void strokes(const DisplayList& list, std::size_t page, std::vector<LayoutIssue>& issues) {
        for (const LineItem& line : list.lines) {
            if (strokeApart(line.role, Role::FretNumber)) {
                const auto [left, right] = std::minmax(line.from.x, line.to.x);
                const auto [top, bottom] = std::minmax(line.from.y, line.to.y);
                stroke(
                    list, page, line,
                    {.x = left, .y = top, .width = right - left, .height = bottom - top},
                    std::hypot(line.to.x - line.from.x, line.to.y - line.from.y),
                    [&line](double t) {
                        return Point{std::lerp(line.from.x, line.to.x, t),
                                     std::lerp(line.from.y, line.to.y, t)};
                    },
                    issues);
            }
        }
        for (const CurveItem& curve : list.curves) {
            if (strokeApart(curve.role, Role::FretNumber)) {
                // It never leaves the box of its four points.
                const auto [left, right] =
                    std::minmax({curve.from.x, curve.control1.x, curve.control2.x, curve.to.x});
                const auto [top, bottom] =
                    std::minmax({curve.from.y, curve.control1.y, curve.control2.y, curve.to.y});
                stroke(
                    list, page, curve,
                    {.x = left, .y = top, .width = right - left, .height = bottom - top},
                    std::hypot(curve.to.x - curve.from.x, curve.to.y - curve.from.y) +
                        std::abs(curve.control1.y - curve.from.y),
                    [&curve](double t) {
                        const double s = 1 - t;
                        const double a = s * s * s;
                        const double b = 3 * s * s * t;
                        const double c = 3 * s * t * t;
                        const double d = t * t * t;
                        return Point{a * curve.from.x + b * curve.control1.x +
                                         c * curve.control2.x + d * curve.to.x,
                                     a * curve.from.y + b * curve.control1.y +
                                         c * curve.control2.y + d * curve.to.y};
                    },
                    issues);
            }
        }
    }

    // Reports the marks that `item`, a line or a curve inside `box` and about
    // `length` long, crosses, each once. Most cross none: their points are only
    // looked at where a mark is near.
    template <typename Item, typename At>
    void stroke(const DisplayList& list, std::size_t page, const Item& item, const Rect& box,
                double length, const At& at, std::vector<LayoutIssue>& issues) {
        near_.clear();
        const std::int32_t first = bandOf(box.y);
        const std::int32_t last = bandOf(box.y + box.height);
        for (std::size_t s = 0; s < std::max<std::size_t>(list.systems.size(), 1); ++s) {
            if (s < list.systems.size() &&
                (box.y > list.systems[s].bottom || box.y + box.height < list.systems[s].top)) {
                continue;
            }
            auto row =
                std::ranges::lower_bound(rows_, std::pair(s, first), {}, [](const Row& each) {
                    return std::pair(each.system, each.band);
                });
            for (; row != rows_.end() && row->system == s && row->band <= last; ++row) {
                for (std::size_t i = row->first; i < row->last; ++i) {
                    const Ink& mark = inks_[i];
                    if (mark.box.x > box.x + box.width) {
                        break; // they go from the left
                    }
                    if (mark.box.x + mark.box.width >= box.x && strokeApart(item.role, mark.role)) {
                        near_.push_back(i);
                    }
                }
            }
        }
        if (near_.empty()) {
            return;
        }
        points_.clear();
        const int steps = std::max(1, static_cast<int>(std::ceil(length / kStrokeStep)));
        for (int i = 0; i <= steps; ++i) {
            const Point point = at(static_cast<double>(i) / steps);
            points_.push_back({.system = systemOf(list, {.x = point.x, .y = point.y}),
                               .band = bandOf(point.y),
                               .at = point});
        }
        for (const std::size_t i : near_) {
            const Ink& mark = inks_[i];
            // The first of them from the left, well inside the mark.
            const StrokePoint* inside = nullptr;
            for (const StrokePoint& point : points_) {
                if (point.system == mark.system && point.band == mark.band &&
                    wellInside(mark.box, point.at) &&
                    (inside == nullptr || point.at.x < inside->at.x)) {
                    inside = &point;
                }
            }
            // A mark is in several bands: the first one says it.
            if (inside == nullptr || std::ranges::find(crossed_, mark.order) != crossed_.end()) {
                continue;
            }
            crossed_.push_back(mark.order);
            issues.push_back(
                LayoutIssue{.kind = LayoutIssueKind::Overlap,
                            .page = page,
                            .measure = std::min<std::size_t>(mark.measure, item.measure),
                            .first = mark.role,
                            .second = item.role,
                            .box = {.x = inside->at.x - kOverlapTolerance / 2,
                                    .y = inside->at.y - kOverlapTolerance / 2,
                                    .width = kOverlapTolerance,
                                    .height = kOverlapTolerance}});
        }
        crossed_.clear();
    }

    static bool wellInside(const Rect& box, const Point& at) noexcept {
        return at.x > box.x + kOverlapTolerance && at.x < box.x + box.width - kOverlapTolerance &&
               at.y > box.y + kOverlapTolerance && at.y < box.y + box.height - kOverlapTolerance;
    }

    // `ink` once for every band it reaches, in the system that holds it.
    void add(const DisplayList& list, Ink ink) {
        const std::size_t system = systemOf(list, ink.box);
        if (system == std::numeric_limits<std::size_t>::max()) {
            return;
        }
        ink.system = static_cast<std::uint32_t>(system);
        const std::int32_t last = bandOf(ink.box.y + ink.box.height);
        for (ink.band = bandOf(ink.box.y); ink.band <= last; ++ink.band) {
            inks_.push_back(ink);
        }
    }

    static void check(const Ink& left, const Ink& right, std::size_t page,
                      std::vector<LayoutIssue>& issues) {
        if (!kPairs.apart[static_cast<std::size_t>(left.role)]
                         [static_cast<std::size_t>(right.role)]) {
            return;
        }
        // One glyph drawn twice in one place, as a notehead two voices share.
        if (left.glyph == right.glyph && left.glyph != kNoGlyph &&
            std::abs(left.origin.x - right.origin.x) < kSamePlace &&
            std::abs(left.origin.y - right.origin.y) < kSamePlace) {
            return;
        }
        // The waves of a trill, each drawn into the next as one line.
        if (left.glyph == right.glyph &&
            left.glyph == static_cast<std::uint32_t>(Glyph::WiggleTrill) &&
            left.origin.y == right.origin.y) {
            return;
        }
        const Rect shared = common(left.box, right.box);
        // Both reach every band the overlap does: it is reported in its top's.
        if (shared.width <= kOverlapTolerance || shared.height <= kOverlapTolerance ||
            bandOf(shared.y) != left.band) {
            return;
        }
        issues.push_back(LayoutIssue{.kind = LayoutIssueKind::Overlap,
                                     .page = page,
                                     .measure = std::min(left.measure, right.measure),
                                     .first = left.role,
                                     .second = right.role,
                                     .box = shared});
    }

    const EngravingFont& font_;
    std::vector<Ink> inks_;
    std::vector<Row> rows_;              // the systems and bands of inks_, in order
    std::vector<std::size_t> open_;      // of inks_
    std::vector<std::size_t> near_;      // of inks_, the marks a stroke may cross
    std::vector<StrokePoint> points_;    // of that stroke
    std::vector<std::uint32_t> crossed_; // the marks it was reported with, by order
};

constexpr double kEpsilon = 1e-6;

} // namespace

std::string_view issueKindName(LayoutIssueKind kind) noexcept {
    switch (kind) {
    case LayoutIssueKind::Overlap:
        return "overlap";
    case LayoutIssueKind::MeasureTooWide:
        return "measureTooWide";
    case LayoutIssueKind::KeepBroken:
        return "keepBroken";
    }
    return "overlap";
}

bool mustNotTouch(Role a, Role b) noexcept {
    return kPairs.apart[static_cast<std::size_t>(a)][static_cast<std::size_t>(b)];
}

std::vector<LayoutIssue> overlaps(std::span<const DisplayList> pages, const EngravingFont& font) {
    std::vector<LayoutIssue> issues;
    OverlapFinder finder(font);
    for (std::size_t p = 0; p < pages.size(); ++p) {
        finder.page(pages[p], p, issues);
    }
    return issues;
}

std::vector<LayoutIssue> layoutIssues(std::span<const DisplayList> pages, const EngravingFont& font,
                                      const PageLayoutOptions& options,
                                      std::span<const core::MeasureLayout> layouts) {
    std::vector<LayoutIssue> issues;
    OverlapFinder finder(font);
    const double limit = options.width - options.margin;
    for (std::size_t p = 0; p < pages.size(); ++p) {
        const DisplayList& page = pages[p];
        for (const SystemBox& system : page.systems) {
            const std::size_t first = system.firstMeasure;
            if (first > 0 && first < layouts.size() &&
                layouts[first].breakBefore == core::Break::Keep) {
                // Kept with the measure before, yet a system starts there.
                issues.push_back(LayoutIssue{
                    .kind = LayoutIssueKind::KeepBroken,
                    .page = p,
                    .measure = first,
                    .box = {.x = system.x, .y = system.y, .width = 0.0, .height = system.height}});
            }
            const double right = system.x + system.width;
            if (right <= limit + kEpsilon) {
                continue;
            }
            // The first of its measures that reaches past the margin.
            std::size_t measure = system.firstMeasure;
            for (const MeasureBox& box : page.measures) {
                if (box.index >= system.firstMeasure &&
                    box.index < system.firstMeasure + system.measureCount &&
                    box.x + box.width > limit + kEpsilon) {
                    measure = box.index;
                    break;
                }
            }
            issues.push_back(LayoutIssue{
                .kind = LayoutIssueKind::MeasureTooWide,
                .page = p,
                .measure = measure,
                .box = {
                    .x = limit, .y = system.y, .width = right - limit, .height = system.height}});
        }
        finder.page(page, p, issues);
    }
    return issues;
}

} // namespace ghostnote::notation
