// SPDX-License-Identifier: AGPL-3.0-or-later
// The outline of a song: its named sections and where its tempo, time
// signature or key signature changes (ADR-0499).
#pragma once

#include <ghostnote/core/signature.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tempo.hpp>

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace ghostnote::core {

/// A line of the outline: a named section, or a measure inside one (or before
/// the first) where something changes, or both at once.
struct OutlineRow {
    std::size_t measure = 0;
    /// The last measure of the section; `measure` for a row with no name.
    std::size_t last = 0;
    std::string section{}; ///< empty where no section starts
    /// What becomes something else at the measure, from what the song had just
    /// before it; what the first measure starts with is no change. Of several
    /// tempos in a measure, the last, which goes on.
    std::optional<Tempo> tempo{};
    std::optional<TimeSignature> time{};
    std::optional<KeySignature> key{};

    friend bool operator==(const OutlineRow&, const OutlineRow&) = default;
};

/// The outline of `song`, by measure, in one pass over its measures.
[[nodiscard]] std::vector<OutlineRow> songOutline(const Song& song);

} // namespace ghostnote::core
