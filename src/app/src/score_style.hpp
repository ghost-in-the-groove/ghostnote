// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <ghostnote/notation/score_style.hpp>

#include <QPainterPath>

#include <array>
#include <optional>

namespace ghostnote::app {

/// Immutable per-face assets. Styles share a single set of paths across
/// pages, worker threads and zooms. The default uses the original painter.
struct ScoreArtwork {
    std::array<QPainterPath, notation::kGlyphCount> symbols;
    std::array<QPainterPath, 127> letters;
    std::optional<notation::ChordFont> chords;
    [[nodiscard]] static const ScoreArtwork* forFace(notation::ScoreFace face);
};

} // namespace ghostnote::app
