// SPDX-License-Identifier: AGPL-3.0-or-later
#include "layout_memories.hpp"

#include <ghostnote/core/parallel.hpp>

#include <algorithm>
#include <exception>
#include <span>
#include <utility>

namespace ghostnote::app {

namespace {

// Checking a page for layout issues takes about 0.2 ms in an optimised build;
// handing pages to the worker pool costs about 30 us. Two pages pay for it.
constexpr std::size_t kParallelPages = 2;

// Finds the layout issues of the pages of `result` (ADR-0150), laid out with
// `options`: a page the last layout laid out the same keeps the list found
// then, so that an edit checks only the pages it changed. A page the layout
// handed back as it was is the same page (ADR-0244); one laid out again is
// compared item by item. The pages checked are checked on every core: a view
// shown for the first time checks them all.
void findIssues(ViewLaidOut& result, const notation::EngravingFont& font,
                const notation::PageLayoutOptions& options, LayoutMemory& memory) {
    static const PageIssues none = std::make_shared<const std::vector<notation::LayoutIssue>>();
    const notation::SharedPages& pages = *result.pages;
    const notation::SharedPages* before = memory.pages.get();
    result.issues.assign(pages.size(), nullptr);
    std::vector<std::size_t> changed;
    for (std::size_t p = 0; p < pages.size(); ++p) {
        if (before != nullptr && p < before->size() && p < memory.issues.size() &&
            ((*before)[p] == pages[p] || *(*before)[p] == *pages[p])) {
            result.issues[p] = memory.issues[p];
        } else {
            changed.push_back(p);
        }
    }
    core::forEachIndex(
        0, changed.size(), core::threadsFor(0, changed.size(), kParallelPages, changed.size()),
        [&](std::size_t k) {
            const std::size_t p = changed[k];
            std::vector<notation::LayoutIssue> found =
                notation::layoutIssues(std::span(pages[p].get(), 1), font, options);
            result.issues[p] =
                found.empty()
                    ? none
                    : std::make_shared<const std::vector<notation::LayoutIssue>>(std::move(found));
        });
    for (const PageIssues& page : result.issues) {
        result.issueCount += static_cast<int>(page->size());
    }
    memory.pages = result.pages;
    memory.issues = result.issues;
    memory.issueCount = result.issueCount;
}

// Finds the voices of `tracks` that do not fill their measure, again only in
// the measures `song` does not share with the song the memory checked last;
// hands back the same list when they are the same, so that the interface sees
// no change.
void findMeasureIssues(ViewLaidOut& result, const std::shared_ptr<const core::Song>& song,
                       std::span<const std::size_t> tracks, LayoutMemory& memory) {
    static const auto none = std::make_shared<const std::vector<core::Issue>>();
    const std::vector<core::Issue>* before = memory.measureIssues.get();
    std::vector<core::Issue> found = core::voiceLengthIssues(
        *song, tracks, memory.checked.get(),
        before != nullptr ? std::span(*before) : std::span<const core::Issue>{});
    if (before != nullptr && found == *before) {
        result.measureIssues = memory.measureIssues;
    } else {
        result.measureIssues =
            found.empty() ? none
                          : std::make_shared<const std::vector<core::Issue>>(std::move(found));
    }
    memory.checked = song;
    memory.measureIssues = result.measureIssues;
}

} // namespace

std::expected<ViewLaidOut, std::string>
LayoutMemories::layOut(std::shared_ptr<const core::Song> song, const View& view,
                       const notation::EngravingFont& font) {
    LayoutMemory& memory = of(view);
    if (memory.song == song && memory.pages) {
        // The song as this view last laid it out: its pages are those.
        return ViewLaidOut{.pages = memory.pages,
                           .issues = memory.issues,
                           .issueCount = memory.issueCount,
                           .measureIssues = memory.measureIssues,
                           .staffSpace = memory.staffSpace,
                           .hasTablature = memory.hasTablature,
                           .kept = true};
    }
    // Until this layout is done the memory holds no song's pages.
    memory.song.reset();
    std::expected<ViewLaidOut, std::string> result;
    try {
        const auto tracks = shownTracks(*song, view.track, view.hiddenTracks);
        result->hasTablature = notation::hasTablature(*song, tracks);
        auto staves = notation::selectTracks(*song, tracks, viewsOf(tracks, view.views),
                                             tabRhythmsOf(tracks, view.tabRhythms));
        for (notation::StaffSelection& staff : staves) {
            staff.drawings = view.drawings;
        }
        core::LayoutSettings settings = song->layoutSettings();
        settings.density = settings.density.value_or(static_cast<std::uint8_t>(view.measureWidth));
        notation::ViewPages laidOut = memory.layout.layout(
            song, staves, font, settings,
            {.flow = view.continuous ? notation::Flow::Strips : notation::Flow::Pages});
        result->staffSpace = laidOut.staffSpace;
        result->pages = std::make_shared<const notation::SharedPages>(std::move(laidOut.pages));
        findIssues(*result, font, laidOut.options, memory);
        findMeasureIssues(*result, song, tracks, memory);
        memory.staffSpace = result->staffSpace;
        memory.hasTablature = result->hasTablature;
        memory.song = std::move(song);
    } catch (const std::exception& error) {
        result = std::unexpected(std::string(error.what()));
    }
    trim(); // within the budget, now that this view holds what it holds
    return result;
}

std::size_t LayoutMemory::heldBytes() const {
    return sizeof(LayoutMemory) +
           (pages ? layout.heldBytes(std::span(*pages)) : layout.heldBytes());
}

LayoutMemory& LayoutMemories::of(const View& view) {
    const auto found = std::ranges::find(kept_, view, &Kept::view);
    if (found != kept_.end()) {
        std::rotate(kept_.begin(), found, found + 1); // the latest first
    } else {
        if (kept_.size() >= kMost) {
            kept_.pop_back();
        }
        kept_.insert(kept_.begin(), Kept{.view = view, .memory = std::make_unique<LayoutMemory>()});
    }
    return *kept_.front().memory;
}

void LayoutMemories::trim() {
    if (kept_.empty()) {
        return;
    }
    kept_.front().bytes = kept_.front().memory->heldBytes();
    std::size_t total = heldBytes();
    while (kept_.size() > 1 && total > budget_) {
        total -= kept_.back().bytes;
        kept_.pop_back();
    }
}

std::size_t LayoutMemories::heldBytes() const noexcept {
    std::size_t total = 0;
    for (const Kept& kept : kept_) {
        total += kept.bytes;
    }
    return total;
}

bool LayoutMemories::keeps(const View& view) const noexcept {
    return std::ranges::find(kept_, view, &Kept::view) != kept_.end();
}

std::vector<std::size_t> shownTracks(const core::Song& song, int track,
                                     std::span<const std::size_t> hidden) {
    std::vector<std::size_t> tracks;
    if (track == LayoutMemories::kAllTracks) {
        for (std::size_t t = 0; t < song.trackCount(); ++t) {
            if (std::ranges::find(hidden, t) == hidden.end()) {
                tracks.push_back(t);
            }
        }
        if (tracks.empty() && song.trackCount() > 0) {
            tracks.push_back(0);
        }
    } else {
        tracks.push_back(static_cast<std::size_t>(track));
    }
    return tracks;
}

std::vector<notation::TrackView> viewsOf(std::span<const std::size_t> tracks,
                                         std::span<const notation::TrackView> views) {
    std::vector<notation::TrackView> shown;
    shown.reserve(tracks.size());
    for (const std::size_t t : tracks) {
        shown.push_back(t < views.size() ? views[t] : notation::TrackView::Both);
    }
    return shown;
}

std::vector<notation::TabRhythm> tabRhythmsOf(std::span<const std::size_t> tracks,
                                              std::span<const notation::TabRhythm> tabRhythms) {
    std::vector<notation::TabRhythm> shown;
    shown.reserve(tracks.size());
    for (const std::size_t t : tracks) {
        shown.push_back(t < tabRhythms.size() ? tabRhythms[t] : notation::TabRhythm::Auto);
    }
    return shown;
}

} // namespace ghostnote::app
