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
};

/// One target per written note and view on this page. Rebuild only for gestures
/// and selection changes, without keeping another index in the display list.
[[nodiscard]] std::vector<ScoreNote> scoreNotes(const DisplayList& page, const core::Song& song);
} // namespace ghostnote::notation
