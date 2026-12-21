// SPDX-License-Identifier: AGPL-3.0-or-later
// Layout of staves in standard notation and tablature (ADR-0012).
#pragma once

#include <ghostnote/core/song.hpp>
#include <ghostnote/notation/display_list.hpp>
#include <ghostnote/notation/smufl.hpp>
#include <ghostnote/notation/symbol_drawings.hpp>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <vector>

namespace ghostnote::notation {

inline constexpr std::size_t kAllMeasures = std::numeric_limits<std::size_t>::max();

struct StaffLayoutOptions {
    std::size_t firstMeasure = 0;
    std::size_t measureCount = kAllMeasures; ///< clipped to the end of the song
};

/// Whether rhythm (stems, beams, flags, dots, rests and tuplets) is shown on
/// tablature (SE-21):
/// - Auto: shown only when the system shows no standard notation of the same
///   staff (ADR-0041).
/// - Show: shown even when standard notation is above the tablature.
/// - Hide: suppressed even when tablature stands alone.
enum class TabRhythm : std::uint8_t { Auto, Show, Hide };

/// One staff of a system and how it is shown.
struct StaffSelection {
    std::size_t track = 0;
    std::size_t staff = 0;
    StaffView view = StaffView::Standard;
    TabRhythm tabRhythm = TabRhythm::Auto;
    SymbolDrawings drawings{}; ///< the reader's (ADR-0476), one for every staff they see
    friend bool operator==(const StaffSelection&, const StaffSelection&) = default;
};

/// How whole tracks are shown: their staves in standard notation, as tablature,
/// or both (notation above tablature).
enum class TrackView : std::uint8_t { Standard, Tablature, Both };

/// Whether `selection` shows rhythm under tablature within `staves`: false for
/// standard notation, and for tablature resolved from `selection.tabRhythm`
/// (`Auto` shows rhythm when `staves` has no standard notation of the same
/// track and staff, ADR-0041).
[[nodiscard]] bool showsTabRhythm(const StaffSelection& selection,
                                  std::span<const StaffSelection> staves) noexcept;

/// Every staff of `tracks`, in order, shown as `view` with `tabRhythm` for
/// tablature staves. Staves without a tuning have no tablature, so they show
/// standard notation in every view. Throws std::out_of_range for a missing
/// track.
[[nodiscard]] std::vector<StaffSelection> selectTracks(const core::Song& song,
                                                       std::span<const std::size_t> tracks,
                                                       TrackView view,
                                                       TabRhythm tabRhythm = TabRhythm::Auto);

/// Every staff of `tracks`, in order, shown as `view`, each track's tablature
/// using the rhythm choice at the same place in `tabRhythms`. Throws
/// std::invalid_argument when `tabRhythms` is not as long as `tracks`, and
/// std::out_of_range for a missing track.
[[nodiscard]] std::vector<StaffSelection> selectTracks(const core::Song& song,
                                                       std::span<const std::size_t> tracks,
                                                       TrackView view,
                                                       std::span<const TabRhythm> tabRhythms);

/// Every staff of `tracks`, in order, each track shown as the view at the same
/// place in `views` (ADR-0418), as selectTracks() above shows them, with
/// `tabRhythm` for tablature staves. Throws std::invalid_argument when `views`
/// is not as long as `tracks`, and std::out_of_range for a missing track.
[[nodiscard]] std::vector<StaffSelection> selectTracks(const core::Song& song,
                                                       std::span<const std::size_t> tracks,
                                                       std::span<const TrackView> views,
                                                       TabRhythm tabRhythm = TabRhythm::Auto);

/// Every staff of `tracks`, in order, each track shown as the view and
/// tablature rhythm choice at the same place in `views` and `tabRhythms`
/// (ADR-0418, SE-21). Throws std::invalid_argument when `views` or
/// `tabRhythms` is not as long as `tracks`, and std::out_of_range for a
/// missing track.
[[nodiscard]] std::vector<StaffSelection> selectTracks(const core::Song& song,
                                                       std::span<const std::size_t> tracks,
                                                       std::span<const TrackView> views,
                                                       std::span<const TabRhythm> tabRhythms);

/// Whether a staff of `tracks` has a tuning, so that it can be shown as
/// tablature. Throws std::out_of_range for a missing track.
[[nodiscard]] bool hasTablature(const core::Song& song, std::span<const std::size_t> tracks);

/// Lays out measures of several staves on a single line, top to bottom in the
/// order given, with notes that start together aligned and barlines shared.
///
/// Standard notation: clef, key and time signatures, notes and rests with
/// accidentals, dots, ledger lines, stems, flags, beams, ties and articulations,
/// and dynamics marks under the staff where the loudness changes.
/// Notes are drawn at their written pitch (the sounding pitch moved by the
/// instrument's written offset); a percussion staff places General MIDI keys with
/// the default drum map (docs/instruments.md).
///
/// Tablature of a fretted staff: fret numbers on the string lines, with dead,
/// ghost, tied and harmonic notes, hammer-ons and pull-offs, slides and bends.
/// Palm mutes, let ring, vibrato, harmonics and pick strokes go in lanes above
/// the tablature, or above the standard notation when the system has no
/// tablature of that staff. Dynamics marks show in tablature only without
/// standard notation of the same staff; rests and rhythm show when
/// showsTabRhythm() holds (`Auto`: only without standard notation; `Show`: even
/// under standard notation; `Hide`: suppressed).
///
/// Throws std::out_of_range for a missing track, staff or first measure and
/// std::invalid_argument for no staves or tablature of a staff without tuning.
[[nodiscard]] DisplayList layoutSystem(const core::Song& song,
                                       std::span<const StaffSelection> staves,
                                       const EngravingFont& font,
                                       const StaffLayoutOptions& options = {});

/// layoutSystem() with the standard notation of one staff.
[[nodiscard]] DisplayList layoutStaff(const core::Song& song, std::size_t track, std::size_t staff,
                                      const EngravingFont& font,
                                      const StaffLayoutOptions& options = {});

} // namespace ghostnote::notation
