// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <ghostnote/notation/caret.hpp>

#include <span>

namespace ghostnote::notation::detail {

/// Fit the numbered bars beside the gaps without moving the printed music.
void placeGapBars(std::span<GapMark> marks, const DisplayList& page, const EngravingFont& font);

} // namespace ghostnote::notation::detail
