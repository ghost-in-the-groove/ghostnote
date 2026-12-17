// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <ghostnote/notation/pdf.hpp>

#include <QPainterPath>

#include <array>
#include <optional>

namespace ghostnote::app {

/// Load alternative outlines on the export worker. The default path needs
/// only the existing reference font. No per-document font state is retained.
[[nodiscard]] std::string scorePdf(std::span<const notation::DisplayList> pages,
                                   const notation::FontOutlines& reference,
                                   notation::PdfOptions options);

/// Immutable per-face assets. Styles share a single set of paths across
/// pages, worker threads and zooms. The default uses the original painter.
struct ScoreArtwork {
    std::array<QPainterPath, notation::kGlyphCount> symbols;
    std::array<QPainterPath, 127> letters;
    std::optional<notation::ChordFont> chords;
    [[nodiscard]] static const ScoreArtwork* forFace(notation::ScoreFace face);
};

} // namespace ghostnote::app
