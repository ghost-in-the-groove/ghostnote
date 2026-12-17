// SPDX-License-Identifier: AGPL-3.0-or-later
// The outlines of the music font's glyphs, read from its OpenType file, for
// renderers that draw glyphs as shapes instead of text: the PDF writer
// (ADR-0074).
#pragma once

#include <ghostnote/notation/smufl.hpp>

#include <array>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

namespace ghostnote::notation {

/// One step of a glyph's outline, in staff spaces from the glyph's origin, y up
/// (as SMuFL measures).
struct OutlineStep {
    enum class Kind : std::uint8_t {
        Move,  ///< starts a contour at `to`
        Line,  ///< a straight line to `to`
        Curve, ///< a cubic Bézier curve to `to` through `control1` and `control2`
        Close, ///< closes the contour
    };
    Kind kind = Kind::Move;
    Point to{};
    Point control1{};
    Point control2{};
    friend bool operator==(const OutlineStep&, const OutlineStep&) = default;
};

/// The outlines of the glyphs Ghostnote draws (`Glyph`), read once from an
/// OpenType font with CFF outlines, such as Bravura.otf: its `cmap` table maps
/// each glyph's code point to the font's glyph, whose Type 2 charstring gives
/// the outline. One em is four staff spaces.
class FontOutlines {
public:
    /// Reads the font at `path`; an error message when it cannot be read, has
    /// no CFF outlines or is a CID-keyed font.
    [[nodiscard]] static std::expected<FontOutlines, std::string>
    fromFile(const std::filesystem::path& path);

    /// The same from the bytes of the font file.
    [[nodiscard]] static std::expected<FontOutlines, std::string>
    fromBytes(std::span<const std::uint8_t> bytes);

    /// The closed contours of `glyph`; empty when the font has no glyph for its
    /// code point.
    [[nodiscard]] const std::vector<OutlineStep>& outline(Glyph glyph) const noexcept {
        return outlines_[static_cast<std::size_t>(glyph)];
    }

    /// Fit alternative outlines into the geometry the display list was laid out with.
    /// Missing outlines stay empty for the renderer to take from its base font.
    void fitTo(const EngravingFont& source, const EngravingFont& target);

private:
    std::array<std::vector<OutlineStep>, kGlyphCount> outlines_{};
};

/// Printable ASCII of a companion chord font. Other chord names keep the
/// regular text face as a whole, including any non-Latin characters.
struct ChordFont {
    struct Letter {
        std::vector<OutlineStep> outline;
        double advance = 0;
    };
    std::array<Letter, 127> letters{};
    double capitalHeight = 0;

    [[nodiscard]] static std::expected<ChordFont, std::string>
    fromBytes(std::span<const std::uint8_t> bytes);
    [[nodiscard]] static std::expected<ChordFont, std::string>
    fromFile(const std::filesystem::path& path);
    /// Zero if any letter is missing.
    [[nodiscard]] double width(std::string_view text) const noexcept;
};

} // namespace ghostnote::notation
