// SPDX-License-Identifier: AGPL-3.0-or-later
// What the layout worker keeps of the views of a song shown last (ADR-0175),
// bounded by the bytes their geometry holds (ADR-0242).
#pragma once

#include <ghostnote/core/song.hpp>
#include <ghostnote/core/validation.hpp>
#include <ghostnote/notation/display_list.hpp>
#include <ghostnote/notation/layout_issues.hpp>
#include <ghostnote/notation/smufl.hpp>
#include <ghostnote/notation/staff_layout.hpp>
#include <ghostnote/notation/staff_size.hpp>
#include <ghostnote/notation/symbol_drawings.hpp>

#include <cstddef>
#include <expected>
#include <memory>
#include <string>
#include <vector>

namespace ghostnote::app {

/// The layout issues of one page (ADR-0150): a layout that leaves the page as
/// it was keeps the same list.
using PageIssues = std::shared_ptr<const std::vector<notation::LayoutIssue>>;

/// What the layout worker keeps of one view from one layout to the next: where
/// the systems it laid out are and the staff space it fitted (ADR-0052,
/// ADR-0176), and the pages it laid out last, shared with `layout` (ADR-0244),
/// with their layout issues (ADR-0150), so that the next layout checks only
/// the pages it changed. Used by one layout at a time: the layout lane runs
/// one job at once.
struct LayoutMemory {
    notation::ViewLayout layout;
    /// The song `pages` are the layout of; empty until a layout succeeds.
    std::shared_ptr<const core::Song> song;
    std::shared_ptr<const notation::SharedPages> pages;
    std::vector<PageIssues> issues; ///< of each of pages
    int issueCount = 0;
    /// The song whose short and long voices `measureIssues` are, kept so that
    /// the next layout compares its measures with those (ADR-0051).
    std::shared_ptr<const core::Song> checked;
    std::shared_ptr<const std::vector<core::Issue>> measureIssues;
    double staffSpace = 0.0;
    bool hasTablature = false;

    /// The bytes of geometry it holds: what `layout` keeps and the pages, as
    /// notation::heldBytes() counts them, a page they share counted once. The
    /// songs are not counted: they share their measures with the song shown
    /// (ADR-0129).
    [[nodiscard]] std::size_t heldBytes() const;
};

/// What a layout of one view gives (ADR-0175): its pages, their layout issues
/// and the measure issues of the tracks shown, each list the same object as
/// the last layout's when it is the same, so that the window sees no change.
struct ViewLaidOut {
    std::shared_ptr<const notation::SharedPages> pages{};
    std::vector<PageIssues> issues{}; ///< of each of pages (ADR-0150)
    int issueCount = 0;
    /// The voices of the tracks shown that do not fill their measure.
    std::shared_ptr<const std::vector<core::Issue>> measureIssues{};
    double staffSpace = 0.0; ///< mm the staves were laid out with (ADR-0171)
    bool hasTablature = false;
    bool kept = false; ///< the pages are those this view laid out before
};

/// The memories of the views of a song shown last (ADR-0175): a track or every
/// track, each as notation, tablature or both, on pages or as one continuous
/// page.
/// Going back to a view shown before lays out only what was edited since, and
/// nothing when nothing was. The views used longest ago are let go past
/// `kMost`, and while the memories hold more bytes than the budget (ADR-0242),
/// so that a song of many tracks does not keep a layout of each, and a large
/// score not six layouts of every track.
class LayoutMemories {
public:
    struct View {
        int track = 0; ///< from 0, or kAllTracks
        /// How each track of the song shows, by index (ADR-0418); a track
        /// past its end shows both notation and tablature.
        std::vector<notation::TrackView> views{};
        /// How each track draws rhythm on tablature (SE-21); a track past its
        /// end uses TabRhythm::Auto.
        std::vector<notation::TabRhythm> tabRhythms{};
        bool continuous = false;
        /// Hidden track indices (sorted) when `track == kAllTracks`.
        std::vector<std::size_t> hiddenTracks{};
        /// How the symbols of a guitar are drawn (ADR-0476).
        notation::SymbolDrawings drawings{};
        /// The density of a song that sets none (ADR-0505).
        int measureWidth = core::LayoutSettings::kDefaultDensity;
        friend bool operator==(const View&, const View&) = default;
    };

    /// `View::track` for every track of the song at once
    /// (ScoreDocument::kAllTracks).
    static constexpr int kAllTracks = -1;
    /// The most views kept, however small.
    static constexpr std::size_t kMost = 6;
    /// The bytes the views kept may hold together, the one shown last
    /// excepted (ADR-0242).
    static constexpr std::size_t kBudget = std::size_t{128} << 20U;

    explicit LayoutMemories(std::size_t budget = kBudget) noexcept : budget_(budget) {}

    /// Lays out `view` of `song` with `font` through the memory of that view,
    /// now the one used last. The song this view was last laid out for gives
    /// the pages kept, laid out again for nothing. Another song lays out only
    /// what changed since (ADR-0052), finds the layout issues of the pages it
    /// changed, on every core, and the measure issues of the measures it
    /// changed (ADR-0051), keeps them for the next layout and trims the
    /// memories to the budget. What the layout throws is the error given, and
    /// the memory then holds no song's pages. One layout at a time, on the
    /// layout lane.
    [[nodiscard]] std::expected<ViewLaidOut, std::string>
    layOut(std::shared_ptr<const core::Song> song, const View& view,
           const notation::EngravingFont& font);

    /// The memory of `view`, now the one used last: a new one when it was not
    /// kept. layOut() is what uses it; tests fill it as a layout would.
    [[nodiscard]] LayoutMemory& of(const View& view);

    /// Counts the bytes of the memory used last, once its layout is done, and
    /// lets go of the views used longest ago while the memories hold more than
    /// the budget. The view used last stays, however large.
    void trim();

    /// The bytes the memories held when each was last counted.
    [[nodiscard]] std::size_t heldBytes() const noexcept;

    [[nodiscard]] std::size_t size() const noexcept { return kept_.size(); }

    /// Whether a memory of `view` is kept.
    [[nodiscard]] bool keeps(const View& view) const noexcept;

    /// Another song is shown: nothing kept is of use.
    void clear() noexcept { kept_.clear(); }

private:
    struct Kept {
        View view;
        std::unique_ptr<LayoutMemory> memory;
        std::size_t bytes = 0; ///< counted when its layout was last done
    };
    std::vector<Kept> kept_; // the view used last first
    std::size_t budget_;
};

/// The tracks of `song` that `track` shows: that one, or every track not in
/// `hidden` for LayoutMemories::kAllTracks.
[[nodiscard]] std::vector<std::size_t> shownTracks(const core::Song& song, int track,
                                                   std::span<const std::size_t> hidden = {});

/// How each of `tracks` shows, given how each track of the song does by index
/// (`views`, ADR-0418): a track past its end shows both notation and
/// tablature.
[[nodiscard]] std::vector<notation::TrackView> viewsOf(std::span<const std::size_t> tracks,
                                                       std::span<const notation::TrackView> views);

/// How each of `tracks` draws rhythm on tablature, given each track's choice by
/// index (`tabRhythms`, SE-21): a track past its end uses `TabRhythm::Auto`.
[[nodiscard]] std::vector<notation::TabRhythm>
tabRhythmsOf(std::span<const std::size_t> tracks, std::span<const notation::TabRhythm> tabRhythms);

} // namespace ghostnote::app
