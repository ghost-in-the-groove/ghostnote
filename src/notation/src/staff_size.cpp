// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/notation/staff_size.hpp>

#include "measure_context.hpp"

#include <algorithm>
#include <cmath>
#include <memory>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

namespace ghostnote::notation {

namespace {

constexpr double kStandardHeight = 4.0;  // five lines
constexpr double kTabLineSpace = 1.5;    // between string lines, as tablature draws them
constexpr double kTabRhythmHeight = 3.3; // rhythm gap and stems under tablature (SE-21)
constexpr double kUsualDistance = 5.0;   // between the lines of neighbouring staves
constexpr double kInkRoom = 8.0;         // above the first staff and below the last
constexpr double kSystemGap = 2.0;       // between the ink of two systems
constexpr int kSystemsPerPage = 2;
constexpr double kTolerance = 1e-6; // a system that ends on the margin is inside it

} // namespace

double typicalSystemHeight(const core::Song& song, std::span<const StaffSelection> staves) {
    if (staves.empty()) {
        return 0.0;
    }
    double height = kInkRoom + kUsualDistance * static_cast<double>(staves.size() - 1);
    for (const StaffSelection& selection : staves) {
        const core::Staff& staff = song.track(selection.track).staff(selection.staff);
        if (selection.view == StaffView::Tablature && staff.tuning()) {
            height += kTabLineSpace * static_cast<double>(staff.tuning()->stringCount() - 1);
            if (showsTabRhythm(selection, staves)) {
                height += kTabRhythmHeight;
            }
        } else {
            height += kStandardHeight;
        }
    }
    return height;
}

double fittedStaffSpace(const core::Song& song, std::span<const StaffSelection> staves,
                        const Paper& paper, double staffSpace, double margin) {
    if (!(staffSpace > 0.0)) {
        throw std::invalid_argument("the staff space must be positive");
    }
    const double room = paper.height - 2.0 * margin; // mm between the margins
    if (!(room > 0.0)) {
        throw std::invalid_argument("the margins leave no room on the page");
    }
    const double system = typicalSystemHeight(song, staves);
    if (system <= 0.0) {
        return staffSpace;
    }
    const double perPage = static_cast<double>(kSystemsPerPage);
    double space = room / (perPage * system + (perPage - 1.0) * kSystemGap);
    if (space >= staffSpace) {
        return staffSpace;
    }
    space = std::max(space, kLeastStaffShare * staffSpace);
    if (system * space > room) {
        space = room / system; // one system a page
    }
    space = std::max(space, kLeastStaffSpace);
    return std::min(staffSpace, std::floor(space * 100.0) / 100.0);
}

namespace {

const DisplayList& pageOf(const DisplayList& page) noexcept {
    return page;
}

const DisplayList& pageOf(const std::shared_ptr<const DisplayList>& page) noexcept {
    return *page;
}

template <class Page>
WidthOverflow widestOf(std::span<const Page> pages, const PageLayoutOptions& options) {
    WidthOverflow widest;
    for (const Page& each : pages) {
        const DisplayList& page = pageOf(each);
        const double limit = page.width - options.margin;
        for (const SystemBox& system : page.systems) {
            const double past = system.x + system.width - limit;
            if (past > widest.amount + kTolerance) {
                widest = {.amount = past, .measure = system.firstMeasure};
            }
        }
    }
    return widest;
}

} // namespace

WidthOverflow widthOverflow(std::span<const DisplayList> pages, const PageLayoutOptions& options) {
    return widestOf(pages, options);
}

WidthOverflow widthOverflow(std::span<const std::shared_ptr<const DisplayList>> pages,
                            const PageLayoutOptions& options) {
    return widestOf(pages, options);
}

double narrowedStaffSpace(const Paper& paper, double asked, double laidOut, double overflow,
                          double margin) {
    if (!(asked > 0.0) || !(laidOut > 0.0)) {
        throw std::invalid_argument("the staff space must be positive");
    }
    const double room = paper.width - 2.0 * margin; // mm between the margins
    if (!(room > 0.0)) {
        throw std::invalid_argument("the margins leave no room on the page");
    }
    const double least = std::max(kLeastStaffShare * asked, kLeastStaffSpace);
    if (!(overflow > 0.0) || laidOut <= least) {
        return laidOut;
    }
    // The system needs the staff spaces the page has and `overflow` more.
    const double space = room / (room / laidOut + overflow);
    return std::clamp(std::floor(space * 100.0) / 100.0, least, laidOut);
}

namespace {

// The options of a page of `fit.paper` at `staffSpace`, the rest from `rest`.
PageLayoutOptions optionsAt(const PaperFit& fit, double staffSpace, const PageLayoutOptions& rest) {
    const PageLayoutOptions size = pageOptions(fit.paper, staffSpace, fit.margin);
    PageLayoutOptions options = rest;
    options.width = size.width;
    options.height = rest.height == 0.0 ? 0.0 : size.height;
    options.margin = size.margin;
    return options;
}

// Lays out with `layOut` at `start` mm, with the options `optionsFor` gives
// that staff space, and, when fitting and a measure runs past the margin, once
// more at the narrowed staff space; sets `narrowedBy` to that measure.
template <class Result, class LayOut, class OptionsFor>
Result fitPages(const LayOut& layOut, const OptionsFor& optionsFor, const PaperFit& fit,
                double start, std::size_t& narrowedBy) {
    Result result;
    result.staffSpace = start;
    for (int pass = 0;; ++pass) {
        result.options = optionsFor(result.staffSpace);
        result.pages = layOut(result.options);
        if (!fit.fit || pass > 0) {
            return result;
        }
        const WidthOverflow over = widthOverflow(std::span(result.pages), result.options);
        const double narrower = narrowedStaffSpace(fit.paper, fit.staffSpace, result.staffSpace,
                                                   over.amount, fit.margin);
        if (narrower >= result.staffSpace) {
            return result;
        }
        result.staffSpace = narrower;
        narrowedBy = over.measure;
    }
}

double staffSpaceOf(const core::Song& song, std::span<const StaffSelection> staves,
                    const PaperFit& fit) {
    return fit.fit ? fittedStaffSpace(song, staves, fit.paper, fit.staffSpace, fit.margin)
                   : fit.staffSpace;
}

// The paper and the page options of `settings` for `view`: one endless page
// for strips and a scroll, as wide as asked.
std::pair<PaperFit, PageLayoutOptions> viewPaper(const core::LayoutSettings& settings,
                                                 const ViewOptions& view) {
    PaperFit fit = paperFit(settings);
    fit.fit = view.fit;
    PageLayoutOptions rest = pageOptions(settings);
    rest.firstMeasure = view.firstMeasure;
    rest.measureCount = view.measureCount;
    rest.measuresPerSystem = view.measuresPerSystem;
    rest.credits = view.credits;
    rest.threads = view.threads;
    if (view.flow != Flow::Pages) {
        rest.height = 0.0;
        if (view.width > 0.0) {
            fit.paper.width = view.width * settings.staffSpace;
        }
    }
    return {fit, rest};
}

// The options `view` lays out with at `staffSpace`: strips as high as a page
// at that staff space, or as asked (ADR-0245).
PageLayoutOptions viewOptionsAt(const PaperFit& fit, double staffSpace,
                                const PageLayoutOptions& rest, const ViewOptions& view) {
    PageLayoutOptions options = optionsAt(fit, staffSpace, rest);
    if (view.flow == Flow::Strips) {
        options.stripHeight = view.stripHeight > 0.0
                                  ? view.stripHeight
                                  : pageOptions(fit.paper, staffSpace, fit.margin).height;
    }
    return options;
}

} // namespace

PaperFit paperFit(const core::LayoutSettings& settings) {
    return {.paper = {.width = settings.paperWidth, .height = settings.paperHeight},
            .staffSpace = settings.staffSpace,
            .margin = settings.margin,
            .fit = true};
}

FittedPages layoutFitted(const core::Song& song, std::span<const StaffSelection> staves,
                         const EngravingFont& font, const PaperFit& fit,
                         const PageLayoutOptions& rest) {
    std::size_t narrowedBy = 0;
    return fitPages<FittedPages>(
        [&](const PageLayoutOptions& options) { return layoutPages(song, staves, font, options); },
        [&](double staffSpace) { return optionsAt(fit, staffSpace, rest); }, fit,
        staffSpaceOf(song, staves, fit), narrowedBy);
}

FittedPages layoutView(const core::Song& song, std::span<const StaffSelection> staves,
                       const EngravingFont& font, const core::LayoutSettings& settings,
                       const ViewOptions& view) {
    const auto [fit, rest] = viewPaper(settings, view);
    std::size_t narrowedBy = 0;
    return fitPages<FittedPages>(
        [&](const PageLayoutOptions& options) { return layoutPages(song, staves, font, options); },
        [&](double staffSpace) { return viewOptionsAt(fit, staffSpace, rest, view); }, fit,
        staffSpaceOf(song, staves, fit), narrowedBy);
}

ViewPages ViewLayout::layout(std::shared_ptr<const core::Song> song,
                             std::span<const StaffSelection> staves, const EngravingFont& font,
                             const core::LayoutSettings& settings, const ViewOptions& view) {
    const auto [fit, rest] = viewPaper(settings, view);
    // Until this layout is done nothing is kept: one that throws starts again.
    const std::shared_ptr<const core::Song> before = std::move(song_);
    song_.reset();
    const double byStaves = staffSpaceOf(*song, staves, fit);
    double start = byStaves;
    // The narrowed size holds while the measure that needed it is as wide as
    // it was: laid out with the same options, it and what it reads of other
    // measures as they were (ADR-0396).
    if (narrowed_ > 0.0 && narrowed_ < byStaves && before && fit == fit_ && rest == rest_ &&
        std::ranges::equal(staves, staves_) &&
        !detail::LayoutChanges(*before, *song, staves).measureAgain(narrowedBy_)) {
        start = narrowed_;
    }
    ViewPages result = fitPages<ViewPages>(
        [&](const PageLayoutOptions& options) {
            return cache_.layout(song, staves, font, options);
        },
        [&](double staffSpace) { return viewOptionsAt(fit, staffSpace, rest, view); }, fit, start,
        narrowedBy_);
    narrowed_ = result.staffSpace < byStaves ? result.staffSpace : 0.0;
    staves_.assign(staves.begin(), staves.end());
    fit_ = fit;
    rest_ = rest;
    song_ = std::move(song);
    return result;
}

} // namespace ghostnote::notation
