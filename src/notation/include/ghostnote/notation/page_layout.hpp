// SPDX-License-Identifier: AGPL-3.0-or-later
// Measures broken into systems and systems stacked into pages (ADR-0014).
#pragma once

#include <ghostnote/core/song.hpp>
#include <ghostnote/notation/display_list.hpp>
#include <ghostnote/notation/smufl.hpp>
#include <ghostnote/notation/staff_layout.hpp>

#include <cstddef>
#include <memory>
#include <mutex>
#include <span>
#include <utility>
#include <vector>

namespace ghostnote::notation {

/// Page geometry and line breaking. Lengths are in staff spaces.
struct PageLayoutOptions {
    std::size_t firstMeasure = 0;
    std::size_t measureCount = kAllMeasures; ///< clipped to the end of the song
    double width = 120.0;                    ///< of the page: A4 with staff spaces 1.75 mm apart
    double height = 169.7;                   ///< of the page; 0 gives one page as long as the music
    /// With `height` 0, the music in strips at most this high, cut halfway
    /// between systems (unless a system is higher), instead of one page; each
    /// strip holds its systems moved down from its own top (ADR-0245).
    double stripHeight = 0.0;
    double margin = 8.6; ///< on every side of the page
    /// Measures in every system; 0 picks the breaks that space the systems most
    /// evenly.
    std::size_t measuresPerSystem = 0;
    /// The last system is stretched to the full width only when its natural
    /// width is at least this share of it.
    double lastSystemFill = 0.6;
    // The song's layout settings (ADR-0153); pageOptions() gives them all.
    double density = 1.0;        ///< every ideal space times this
    double staffDistance = 4.0;  ///< at least between the lines of neighbouring staves
    double staffInkGap = 1.0;    ///< at least between their ink
    double systemDistance = 6.0; ///< at least between the lines of neighbouring systems
    double systemInkGap = 2.0;   ///< at least between their ink
    bool credits = true;  ///< title and credits on the first page, page numbers on the others
    unsigned threads = 0; ///< 0 lays out on every core when the song is long enough

    friend bool operator==(const PageLayoutOptions&, const PageLayoutOptions&) = default;
};

/// Paper sizes in millimetres.
struct Paper {
    double width = 210.0;
    double height = 297.0;

    friend bool operator==(const Paper&, const Paper&) = default;
};
inline constexpr Paper kA4{.width = 210.0, .height = 297.0};
inline constexpr Paper kLetter{.width = 215.9, .height = 279.4};

/// Page options for `paper` with staff spaces `staffSpace` mm apart and margins
/// of `margin` mm.
[[nodiscard]] PageLayoutOptions pageOptions(const Paper& paper, double staffSpace = 1.75,
                                            double margin = 15.0);

/// Page options for the song's layout settings (ADR-0153): its paper, staff
/// space and margin, density, least distances and last system's fill.
[[nodiscard]] PageLayoutOptions pageOptions(const core::LayoutSettings& settings);

/// Whose measure layouts the staves shown read (ADR-0152): the track's when
/// every staff is of one track, the song's otherwise.
[[nodiscard]] core::LayoutScope layoutScope(std::span<const StaffSelection> staves);

/// The breaks that keep the systems of laid-out `pages` as they are, for the
/// measures of [first, last) the pages show (ADR-0152): a system break at the
/// first measure of each system and a keep at every other measure, for
/// core::changeBreaks(). Measure 0 is left out, and so is a measure `current`
/// (the measure layouts the pages were laid out with, by measure) breaks a
/// page before, so that locking keeps it. Reads the system boxes only.
[[nodiscard]] std::vector<std::pair<std::size_t, core::Break>>
lockedBreaks(std::span<const DisplayList> pages, std::size_t first, std::size_t last,
             std::span<const core::MeasureLayout> current = {});

/// The same for pages a layout shares (ADR-0244).
[[nodiscard]] std::vector<std::pair<std::size_t, core::Break>>
lockedBreaks(std::span<const std::shared_ptr<const DisplayList>> pages, std::size_t first,
             std::size_t last, std::span<const core::MeasureLayout> current = {});

/// Lays out the selected staves on pages: the measures are broken into systems
/// as wide as the page between its margins and stacked from the top margin to
/// the bottom one. Notes keep the spacing of layoutSystem(), stretched or
/// tightened (never below what their ink needs) so that every system but a
/// short last one fills the width. Each system starts with clef and key
/// signature (and the time signature where it changes) and, after the first,
/// the number of its first measure. Ties that cross from one system to the next
/// are drawn in two halves.
///
/// The breaks stored in the measure layouts of layoutScope() (ADR-0152) are
/// kept: a system or page break starts a system there (a page break a page too,
/// unless the page is as long as the music), and a system ending at one is left
/// at its natural width as a short last system is. A measure kept with the one
/// before starts a system only when keeping it would overfill one. Between
/// stored breaks the systems depend only on the measures between them.
/// `measuresPerSystem` wins over stored breaks.
///
/// Each page's display list has its origin at the page's top-left corner, its
/// width and bottom are the page's, and it holds a SystemBox per system. A page
/// starts with as many systems as fit; a system taller than a page gets a page
/// of its own.
///
/// With a `height` of 0 and a `stripHeight`, the systems are stacked as on one
/// endless page and come in strips, which is how a view shows the music as one
/// continuous scroll without one texture as long as the song (ADR-0057,
/// ADR-0245). A strip holds whole systems, cut halfway between the ink of one
/// system and the next, as many as fit in `stripHeight`; a system higher than
/// that gets a strip of its own. Each strip has its origin at its own top,
/// the width of the page and `bottom` at its height: stacked without gaps, the
/// strips are the endless page, to the rounding of the sums. The title is on
/// the first strip, the copyright on the last; strips have no numbers.
///
/// Throws like layoutSystem(), and std::invalid_argument when the margins leave
/// no room or strips are asked of pages, or with a negative height.
[[nodiscard]] std::vector<DisplayList> layoutPages(const core::Song& song,
                                                   std::span<const StaffSelection> staves,
                                                   const EngravingFont& font,
                                                   const PageLayoutOptions& options = {});

/// Lays out the versions of a song as it is edited, each like layoutPages(),
/// keeping what it laid out last so that the next version lays out again only
/// what an edit changed (ADR-0052): the measures that changed and the one after
/// each are measured again, the line breaks are found again, and a system whose
/// measures, neighbours and context (the tempo and dynamics in force where it
/// starts) are as they were is reused. Other staves, a font, density, span,
/// tracks whose names, instruments or tunings differ, or another number of
/// measures measure again; other page or system options keep the widths and lay
/// out the systems and pages again.
///
/// The cache keeps the pages it hands back, shared with whoever shows them,
/// and of each system only where it is on them, so the geometry is held once
/// (ADR-0244). A page whose systems are all reused at the places they had,
/// with its credits or number as they were, is handed back as the same page.
/// A reused system copies its items from its page when it lands where it was,
/// and is laid out again when stacking moves it.
///
/// Calls from several threads run one at a time.
class PageLayoutCache {
public:
    /// What the last layout() did: measures measured of those laid out,
    /// systems laid out of those on its pages, besides those reused but laid
    /// out again where stacking moved them (`moved`), and pages handed back as
    /// they were of those it gave.
    struct Reuse {
        std::size_t measures = 0;
        std::size_t measured = 0;
        std::size_t systems = 0;
        std::size_t laidOut = 0;
        std::size_t moved = 0;
        std::size_t pages = 0;
        std::size_t kept = 0;
    };

    PageLayoutCache();
    ~PageLayoutCache();
    PageLayoutCache(const PageLayoutCache&) = delete;
    PageLayoutCache& operator=(const PageLayoutCache&) = delete;
    PageLayoutCache(PageLayoutCache&&) = delete;
    PageLayoutCache& operator=(PageLayoutCache&&) = delete;

    /// The pages layoutPages() gives `song`, shared with the cache. Keeps
    /// `song` and the pages until the next call. Throws like layoutPages();
    /// the cache then starts again.
    [[nodiscard]] SharedPages layout(std::shared_ptr<const core::Song> song,
                                     std::span<const StaffSelection> staves,
                                     const EngravingFont& font,
                                     const PageLayoutOptions& options = {});

    [[nodiscard]] Reuse lastReuse() const;

    /// The bytes the cache keeps for the next layout: the pages it handed
    /// back last, each as heldBytes() counts a display list, where its systems
    /// are on them and their measures' widths; and those of the pages of
    /// `shown` it does not keep, so that a page shared with it counts once.
    /// Only `shown`'s before a layout and after one that threw.
    [[nodiscard]] std::size_t
    heldBytes(std::span<const std::shared_ptr<const DisplayList>> shown = {}) const;

private:
    struct State;
    mutable std::mutex mutex_;
    std::unique_ptr<State> state_;
    Reuse reuse_;
};

} // namespace ghostnote::notation
