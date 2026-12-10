// SPDX-License-Identifier: AGPL-3.0-or-later
// The staff size that lets the staves shown fit a page (ADR-0171), and its
// widest measure fit the page's width (ADR-0176), and the pages laid out at it;
// a view laid out on pages or strips through one entry (ADR-0243).
#pragma once

#include <ghostnote/core/layout_settings.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/notation/display_list.hpp>
#include <ghostnote/notation/page_layout.hpp>
#include <ghostnote/notation/smufl.hpp>
#include <ghostnote/notation/staff_layout.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace ghostnote::notation {

/// The least share of the staff space asked for that fittedStaffSpace() gives
/// while it makes room for two systems on a page.
inline constexpr double kLeastStaffShare = 0.6;
/// The least staff space fittedStaffSpace() gives, in millimetres.
inline constexpr double kLeastStaffSpace = 0.5;

/// How high a system of `staves` stands, in staff spaces: the height of each
/// staff (four spaces for notation, 1.5 between the string lines of
/// tablature), a usual distance between neighbouring staves and room for the
/// ink above and below. It depends only on which staves are shown, so that
/// editing the music never changes it. Throws std::out_of_range for a missing
/// track or staff.
[[nodiscard]] double typicalSystemHeight(const core::Song& song,
                                         std::span<const StaffSelection> staves);

/// The staff space, in millimetres, to lay `staves` out with on `paper` with
/// margins of `margin` mm, so that the score shows more of itself as more
/// staves are shown at once (ADR-0171): `staffSpace` while two systems of
/// typicalSystemHeight() fit between the margins; smaller as the systems grow,
/// so that two still fit, down to kLeastStaffShare of `staffSpace`; below
/// that only as far as one system a page needs, and never under
/// kLeastStaffSpace. Rounded down to a hundredth of a millimetre. Throws like
/// typicalSystemHeight(), and std::invalid_argument when the margins leave no
/// room or `staffSpace` is not positive.
[[nodiscard]] double fittedStaffSpace(const core::Song& song,
                                      std::span<const StaffSelection> staves, const Paper& paper,
                                      double staffSpace = 1.75, double margin = 15.0);

/// The system of `pages` that runs furthest past the right margin of
/// `options`, the pages' own: a measure wider than the page between its
/// margins gets a system of its own that does (ADR-0150).
struct WidthOverflow {
    double amount = 0.0;     ///< staff spaces past the margin; 0 when no system runs past it
    std::size_t measure = 0; ///< the first measure of that system
};
[[nodiscard]] WidthOverflow widthOverflow(std::span<const DisplayList> pages,
                                          const PageLayoutOptions& options);

/// The same for pages a layout shares (ADR-0244).
[[nodiscard]] WidthOverflow widthOverflow(std::span<const std::shared_ptr<const DisplayList>> pages,
                                          const PageLayoutOptions& options);

/// The staff space, in millimetres, at which a system fits `paper` between
/// margins of `margin` mm when it ran `overflow` staff spaces past the right
/// margin of pages laid out with staff spaces `laidOut` mm apart (ADR-0176):
/// the page is as many millimetres wide, so it is wider in smaller staff
/// spaces. Rounded down to a hundredth of a millimetre; never below
/// kLeastStaffShare of `asked`, the staff space of a part, nor below
/// kLeastStaffSpace, where a system still too wide stays so. `laidOut` when
/// `overflow` is not positive or `laidOut` is at that least already. Throws
/// std::invalid_argument when the margins leave no room or a staff space is
/// not positive.
[[nodiscard]] double narrowedStaffSpace(const Paper& paper, double asked, double laidOut,
                                        double overflow, double margin = 15.0);

/// The paper pages are laid out on, and whether their staff space is fitted.
struct PaperFit {
    Paper paper = kA4;
    double staffSpace = 1.75; ///< mm asked for: a part's
    double margin = 15.0;     ///< mm on every side
    /// The staff space fitted to the staves shown (fittedStaffSpace()) and
    /// narrowed for a measure wider than the page (narrowedStaffSpace());
    /// otherwise `staffSpace`.
    bool fit = true;

    friend bool operator==(const PaperFit&, const PaperFit&) = default;
};

/// The paper of the song's layout settings (ADR-0153): its size, staff space
/// and margin, the staff space fitted to the staves shown.
[[nodiscard]] PaperFit paperFit(const core::LayoutSettings& settings);

/// Pages laid out at the staff space that fits them.
struct FittedPages {
    std::vector<DisplayList> pages;
    double staffSpace = 0.0;   ///< mm the pages have
    PageLayoutOptions options; ///< they were laid out with
};

/// `staves` laid out on pages of `fit.paper` at the staff space that fits
/// them: the staves' (ADR-0171), and when a measure is wider than the page
/// there, laid out again once at the narrowed one (ADR-0176). `rest` gives
/// the other layout options; the page's width, height and margin are the
/// paper's at that staff space, but a height of 0 keeps one endless page.
/// Throws like fittedStaffSpace() and layoutPages().
[[nodiscard]] FittedPages layoutFitted(const core::Song& song,
                                       std::span<const StaffSelection> staves,
                                       const EngravingFont& font, const PaperFit& fit,
                                       const PageLayoutOptions& rest = {});

/// How a view sets its systems out (ADR-0057, ADR-0243).
enum class Flow : std::uint8_t {
    Pages,  ///< on pages of the paper
    Strips, ///< in strips as high as a page, stacked straight (ADR-0245)
    Scroll, ///< on one endless page
};

/// What a view is laid out with besides its staves and the song's layout
/// settings (ADR-0243): how its systems flow, whether its staff space is
/// fitted, and what the command line narrows.
struct ViewOptions {
    Flow flow = Flow::Pages;
    /// The staff space fitted to the staves shown and narrowed for a measure
    /// wider than the page, as PaperFit::fit.
    bool fit = true;
    std::size_t firstMeasure = 0;
    std::size_t measureCount = kAllMeasures; ///< clipped to the end of the song
    std::size_t measuresPerSystem = 0;       ///< 0 picks the breaks
    bool credits = true;
    /// Staff spaces wide the endless page of strips or a scroll is, at the
    /// staff space the settings ask for; 0 for the paper's width.
    double width = 0.0;
    /// Staff spaces high a strip is; 0 for a page's height at the staff space
    /// laid out.
    double stripHeight = 0.0;
    unsigned threads = 0; ///< as PageLayoutOptions::threads

    friend bool operator==(const ViewOptions&, const ViewOptions&) = default;
};

/// `staves` laid out as `view` asks on the paper of `settings` (ADR-0153,
/// ADR-0243): the page options of the settings, the staff space fitted like
/// layoutFitted() when `view.fit`, for a scroll one endless page, and for
/// strips the strips of layoutPages() (ADR-0245). `pages` holds the pages, the
/// strips or the one endless page; `options` what the systems
/// were laid out with, which layoutIssues() reads. Throws like layoutFitted().
[[nodiscard]] FittedPages layoutView(const core::Song& song, std::span<const StaffSelection> staves,
                                     const EngravingFont& font,
                                     const core::LayoutSettings& settings,
                                     const ViewOptions& view = {});

/// What a view layout gives: like FittedPages, but the pages are shared with
/// the layout, which keeps them for the next one (ADR-0244), so that a page an
/// edit left alone comes back as the same page.
struct ViewPages {
    SharedPages pages;
    double staffSpace = 0.0;   ///< mm the pages have
    PageLayoutOptions options; ///< they were laid out with
};

/// Lays out the versions of a song in one view, each like layoutView(),
/// through a PageLayoutCache, so that an edit lays out again only what it
/// changed (ADR-0052) and hands back the pages it left alone as they were
/// (ADR-0244). The staff space a measure wider than the page needed is kept
/// while that measure is as it was, so that an edit elsewhere costs one
/// layout; an edit of that measure, other staves or another fit start again
/// from the staves' staff space (ADR-0176). One call at a time.
class ViewLayout {
public:
    /// Throws like layoutView(); the next layout then starts again.
    [[nodiscard]] ViewPages layout(std::shared_ptr<const core::Song> song,
                                   std::span<const StaffSelection> staves,
                                   const EngravingFont& font, const core::LayoutSettings& settings,
                                   const ViewOptions& view = {});

    /// What the last layout of the cache reused.
    [[nodiscard]] PageLayoutCache::Reuse lastReuse() const { return cache_.lastReuse(); }

    /// The bytes kept for the next layout and those of `shown` besides, as
    /// PageLayoutCache::heldBytes() says.
    [[nodiscard]] std::size_t
    heldBytes(std::span<const std::shared_ptr<const DisplayList>> shown = {}) const {
        return cache_.heldBytes(shown);
    }

private:
    PageLayoutCache cache_;
    std::shared_ptr<const core::Song> song_; // laid out last; none after a failure
    std::vector<StaffSelection> staves_;     // of song_
    PaperFit fit_;                           // of song_
    PageLayoutOptions rest_;                 // of song_, but the page's size
    double narrowed_ = 0.0;                  // the staff space narrowed to; 0 when not
    std::size_t narrowedBy_ = 0;             // the measure that needed it
};

} // namespace ghostnote::notation
