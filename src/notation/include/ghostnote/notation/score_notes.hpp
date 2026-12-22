// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <ghostnote/core/piano_roll.hpp>
#include <ghostnote/notation/display_list.hpp>

namespace ghostnote::notation {
struct ScoreNote {
    core::RollNoteRef ref;
    Point centre;
    double space = 1.0;
    int key = 0;
    core::Fraction offset;
    core::Fraction length;
};

/// One target per written note and view on this page. Rebuild only for gestures
/// and selection changes, without keeping another index in the display list.
[[nodiscard]] std::vector<ScoreNote> scoreNotes(const DisplayList& page, const core::Song& song);

/// Those of measure `measure` alone; none when the page does not show it.
[[nodiscard]] std::vector<ScoreNote> scoreNotes(const DisplayList& page, const core::Song& song,
                                                std::size_t measure);

/// Whether `note` sounds `offset` whole notes into its measure: from its beat
/// until the beat ends. A note tied to it lights in its own beat.
[[nodiscard]] bool soundsAt(const ScoreNote& note, double offset) noexcept;
} // namespace ghostnote::notation
