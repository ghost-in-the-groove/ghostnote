// SPDX-License-Identifier: AGPL-3.0-or-later
// What a measure's layout reads from other measures, answered in one place
// (ADR-0396): the staff writers read it here, and the incremental layouts
// (ADR-0052, ADR-0176) compare it here.
#pragma once

#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/measure.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tempo.hpp>
#include <ghostnote/notation/staff_layout.hpp>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <vector>

namespace ghostnote::notation::detail {

/// What the layout of measure m on a staff reads beyond m and the measures
/// next to it, which the caches compare whole, and what its width reads of
/// the measure after. A writer reads it through StaffContext; LayoutChanges
/// compares it, so a read added here is one the caches see.
struct MeasureContext {
    core::Clef clef = core::Clef::Treble; ///< in force (ADR-0087)
    /// The clef the next measure changes to, which m closes with (ADR-0087).
    std::optional<core::Clef> closingClef;
    /// In force (ADR-0201): automatic frets are found on it. Null off strings.
    const core::Tuning* tuning = nullptr;
    /// In force in the measure before: a tuning change in m is labelled with
    /// the strings it tunes to other notes than this (ADR-0201).
    const core::Tuning* tuningBefore = nullptr;
    /// The measure repeat sign m shows (ADR-0102): its own when the meter of
    /// the measure it repeats, up to two back, is its own.
    core::MeasureRepeat repeat = core::MeasureRepeat::None;
    /// Whether the next measure opens with a start repeat, which a double
    /// barline closing m gives way to (ADR-0103).
    bool repeatStartAfter = false;

    /// Tunings compare by value.
    friend bool operator==(const MeasureContext& a, const MeasureContext& b);
};

/// The contexts of the measures of one staff, as a writer reads them: a
/// measure's from the one asked for before it when it follows it, otherwise
/// worked out from the measures before.
class StaffContext {
public:
    StaffContext(const core::Song& song, const core::Staff& staff) : song_(song), staff_(staff) {}

    /// The context of measure m. Throws std::out_of_range for a missing measure.
    const MeasureContext& at(std::size_t m);

private:
    const core::Song& song_;
    const core::Staff& staff_;
    MeasureContext context_;
    std::size_t measure_ = std::numeric_limits<std::size_t>::max(); // of context_
};

// ---- What the first measure of a system reads from before it -------------------------
// Read only where a system starts: within a system the writers carry them on
// from measure to measure. Defined with the rows that draw them.

/// The dynamic in force at the start of measure m of `staff`: the loudest of
/// the last notes struck together before it, mf before the first (ADR-0044).
[[nodiscard]] core::Dynamic dynamicBefore(const core::Staff& staff, std::size_t m);

/// Where a held syllable's notes end: the start of the last of them.
struct HeldEnd {
    std::size_t measure = 0;
    core::Fraction start;
    friend bool operator==(const HeldEnd&, const HeldEnd&) = default;
};

/// A syllable of `verse` held over notes from a measure before into another.
struct HeldSyllable {
    std::size_t verse = 0;
    HeldEnd to{};
    friend bool operator==(const HeldSyllable&, const HeldSyllable&) = default;
};

/// The syllables of `staff` held over notes from the measures before m into
/// it, from at most 16 measures back (ADR-0084).
[[nodiscard]] std::vector<HeldSyllable> heldInto(const core::Staff& staff, std::size_t m);

// ---- What two versions of a song change of a layout ----------------------------------

/// What differs between two versions of a song for the layout of `staves`
/// (ADR-0052, ADR-0396): measure by measure, the measure itself (its header,
/// its content on a staff, its spacing, a sound change in it) and its
/// context; and where a system starts, what it reads from before it. Holds
/// the songs and `staves`: they must outlive it.
class LayoutChanges {
public:
    LayoutChanges(const core::Song& before, const core::Song& now,
                  std::span<const StaffSelection> staves);

    /// Whether the two can be compared measure by measure: as many measures,
    /// and the same tracks as far as the writers read them (names,
    /// instruments, clefs, tunings, capos). When not, everything differs.
    [[nodiscard]] bool related() const noexcept { return related_; }

    /// Whether measure m's width may differ: it, the measure before it (whose
    /// signatures it changes) or its context differ.
    [[nodiscard]] bool measureAgain(std::size_t m) const;

    /// Whether the system of measures [first, last) may lay out otherwise: its
    /// measures, the one before or after them, their contexts or what the
    /// system reads from before it differ.
    [[nodiscard]] bool layOutAgain(std::size_t first, std::size_t last) const;

private:
    static constexpr std::size_t kNone = std::numeric_limits<std::size_t>::max();
    static constexpr std::uint8_t kOwn = 1;     // the measure itself
    static constexpr std::uint8_t kContext = 2; // its context

    void compareStaff(std::size_t i, std::vector<bool>& differs);
    void markTempoRamps();
    [[nodiscard]] bool sameStart(std::size_t first) const;

    const core::Song& before_;
    const core::Song& now_;
    std::span<const StaffSelection> staves_;
    bool related_ = false;
    std::vector<std::uint8_t> flags_;  // kOwn and kContext, by measure
    std::size_t firstHeader_ = kNone;  // the first measure whose header differs
    std::vector<std::size_t> firstOn_; // the first measure whose content differs, by staff
    mutable std::vector<core::Tempo> temposWere_; // in force before each measure, once asked
    mutable std::vector<core::Tempo> temposAre_;
};

} // namespace ghostnote::notation::detail
