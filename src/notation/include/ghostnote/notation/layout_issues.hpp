// SPDX-License-Identifier: AGPL-3.0-or-later
// What a laid-out score could not keep: ink that overlaps where it never may,
// and a measure wider than its system (ADR-0150).
#pragma once

#include <ghostnote/core/measure_layout.hpp>
#include <ghostnote/notation/caret.hpp>
#include <ghostnote/notation/display_list.hpp>
#include <ghostnote/notation/page_layout.hpp>
#include <ghostnote/notation/smufl.hpp>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace ghostnote::notation {

enum class LayoutIssueKind : std::uint8_t {
    Overlap,        ///< the ink of two items that must never touch overlaps
    MeasureTooWide, ///< a measure reaches past the right margin of its page
    KeepBroken,     ///< a system starts at a measure kept with the one before (ADR-0152)
};

/// The kind's name in JSON: "overlap", "measureTooWide", "keepBroken".
[[nodiscard]] std::string_view issueKindName(LayoutIssueKind kind) noexcept;

/// One thing the layout could not keep.
struct LayoutIssue {
    LayoutIssueKind kind{};
    std::size_t page = 0;    ///< index of the page in the span checked
    std::size_t measure = 0; ///< the measure it belongs to (of an overlap, the earlier)
    Role first{};            ///< an overlap's roles, in the order they stand from the left
    Role second{};
    Rect box; ///< where the ink overlaps, or the part of the system past the margin

    friend bool operator==(const LayoutIssue&, const LayoutIssue&) = default;
};

/// How far two inks may reach into each other, in staff spaces, before they
/// overlap: neighbours drawn to touch (the noteheads of a second, a stem
/// between them) go into each other by about a stem's thickness.
inline constexpr double kOverlapTolerance = 0.15;

/// Whether the ink of `a` and `b` must never overlap: noteheads, accidentals,
/// fret numbers and syllables of lyrics, among themselves; noteheads with
/// accidentals; and the marks written round the notes (techniques,
/// articulations, dynamics, ornaments, fingerings, chord names, texts and the
/// like) with each other, with noteheads and with fret numbers (ADR-0478); and
/// what else is written on the staff and over it (clefs, signatures, rests,
/// dots, repeats, endings, tempos, sections, names, numbers) with all of them.
[[nodiscard]] bool mustNotTouch(Role a, Role b) noexcept;

/// The overlaps of `pages`: items of roles that must never touch whose ink goes
/// into each other by more than kOverlapTolerance in both directions. Items are
/// compared only within the system that holds them. A glyph drawn twice at one
/// place (a notehead two voices share) is one glyph. Glyphs are where the
/// font's metrics put their ink; texts where layout assumes they are, digits
/// from their baseline up to their cap height. The lines and curves of the marks
/// round the notes (bends, vibratos, the whammy bar, strums and the like) may not
/// cross those marks nor a fret number, and what joins two fret numbers may not
/// cross a third (ADR-0478). In page order, then from left to right in each
/// system.
[[nodiscard]] std::vector<LayoutIssue> overlaps(std::span<const DisplayList> pages,
                                                const EngravingFont& font);

/// overlaps(), the systems that reach past the right margin of pages laid
/// out with `options` (a measure wider than the page has a system of its own
/// that does not fit), and the systems that start at a measure `layouts`
/// (the measure layouts the pages were laid out with, by measure, as
/// layoutScope() picks them) keeps with the one before. Page by page, system
/// by system its broken keep and its measures too wide, then its overlaps.
[[nodiscard]] std::vector<LayoutIssue>
layoutIssues(std::span<const DisplayList> pages, const EngravingFont& font,
             const PageLayoutOptions& options, std::span<const core::MeasureLayout> layouts = {});

} // namespace ghostnote::notation
