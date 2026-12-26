// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <ghostnote/core/piano_roll.hpp>
#include <ghostnote/notation/display_list.hpp>

#include <cstddef>
#include <optional>
#include <vector>

namespace ghostnote::notation {
struct ScoreNote {
    core::RollNoteRef ref;
    Point centre;
    double space = 1.0;
    int key = 0;
    core::Fraction offset;
    core::Fraction length;
    /// Its number on a tablature, not its head.
    bool tablature = false;
};

/// One target per written note and view on this page. Rebuild only for gestures
/// and selection changes, without keeping another index in the display list.
[[nodiscard]] std::vector<ScoreNote> scoreNotes(const DisplayList& page, const core::Song& song);

/// Those of measure `measure` alone; none when the page does not show it.
[[nodiscard]] std::vector<ScoreNote> scoreNotes(const DisplayList& page, const core::Song& song,
                                                std::size_t measure);

/// The step of the staff `note` is written on, from C0 (C4 is 28), as
/// NotePlace::written counts them; none on a percussion staff or for a note the
/// song does not have.
[[nodiscard]] std::optional<int> writtenStep(const core::Song& song, const core::RollNoteRef& note);

/// Whether `note` sounds `offset` whole notes into its measure: from its beat
/// until the beat ends. A note tied to it lights in its own beat.
[[nodiscard]] bool soundsAt(const ScoreNote& note, double offset) noexcept;
} // namespace ghostnote::notation
