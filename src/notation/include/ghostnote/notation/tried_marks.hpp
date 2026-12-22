// SPDX-License-Identifier: AGPL-3.0-or-later
// What an edit would draw that the score does not have yet (ADR-0477): how a
// symbol shows in its place before it is put on.
#pragma once

#include <ghostnote/notation/display_list.hpp>

#include <cstddef>
#include <cstdint>

namespace ghostnote::notation {

/// The voice of the items only tried, which are of no voice of the song: a
/// painter gives them an ink of their own.
inline constexpr std::uint8_t kTriedVoice = 5;

/// `after`, the pages of the song `before` shows once edited, with the items
/// of the measures `first` to `last` that `before` does not have in
/// kTriedVoice. An item is the same one as before when it is drawn alike at the
/// same column of notes, wherever the edit moved that to. The pages without any
/// are those of `after`, shared.
[[nodiscard]] SharedPages markTried(const SharedPages& before, SharedPages after, std::size_t first,
                                    std::size_t last);

} // namespace ghostnote::notation
