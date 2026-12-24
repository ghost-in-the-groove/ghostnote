// SPDX-License-Identifier: AGPL-3.0-or-later
// Where a row of the lyric sheet (ADR-0480) puts its notes and its syllables:
// each note as wide as it lasts, or as its words need. No Qt: tests read it.
#pragma once

#include <cstddef>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace ghostnote::app {

/// The music and the words of a row. Times are in whole notes from its first
/// note, widths in pixels with the words at their full size.
struct LyricRowContent {
    std::vector<double> starts{}; ///< of each note
    double length = 0.0;          ///< of the row, past its last note
    std::vector<double> bars{};   ///< barlines inside the row
    /// The words over the notes that have a place of their own, chord names:
    /// when each stands and how wide it is.
    std::vector<std::pair<double, double>> marks{};

    /// The note each syllable is on, in order; those from starts.size() on
    /// have none.
    std::vector<std::size_t> notes{};
    std::vector<double> widths{}; ///< of each syllable
    /// Whether each syllable starts a word, and ends one.
    std::vector<char> wordStart{};
    std::vector<char> wordEnd{};
};

struct LyricRowStyle {
    double width = 0.0;      ///< what the row may take
    double size = 24.0;      ///< of the words, in pixels
    double leastSize = 15.0; ///< and the smallest they shrink to before the row wraps
    double leastNote = 12.0; ///< the narrowest note
    double barRoom = 14.0;   ///< left before a barline between two notes
    /// The words run on as in a text: a note is as wide as what it sings.
    bool flowing = false;
};

struct LyricRowGeometry {
    /// A note's place: `x` to `x + width` lasts to the next one.
    struct Column {
        double x = 0.0;
        double width = 0.0;
        std::size_t line = 0;
    };
    /// A syllable's place.
    struct Spot {
        double x = 0.0;
        double width = 0.0;
        std::size_t line = 0;
    };

    std::vector<Column> columns{};
    std::vector<Spot> spots{};
    double scale = 1.0; ///< of the words' size
    std::size_t lines = 1;

    /// Where the time `at` of `content` stands: between two notes, part of the
    /// way from one to the next.
    [[nodiscard]] Spot at(const LyricRowContent& content, double at) const;
    /// The note whose start is nearest to `x` on line `line`, from note
    /// `least` on.
    [[nodiscard]] std::size_t noteNear(double x, std::size_t line, std::size_t least) const;
    /// The syllable nearest to `x` on line `line`; none without any.
    [[nodiscard]] std::optional<std::size_t> syllableNear(double x, std::size_t line) const;
};

/// Lays the row out: one line when its words fit, smaller if need be, and as
/// many as they take otherwise, broken at barlines where they can be.
[[nodiscard]] LyricRowGeometry layOutLyricRow(const LyricRowContent& content,
                                              const LyricRowStyle& style);

/// The places of the syllables when they are on `notes`, the notes staying
/// where `geometry` has them: a syllable being moved.
[[nodiscard]] std::vector<LyricRowGeometry::Spot> lyricSpots(const LyricRowGeometry& geometry,
                                                             const LyricRowContent& content,
                                                             std::span<const std::size_t> notes,
                                                             const LyricRowStyle& style);

} // namespace ghostnote::app
