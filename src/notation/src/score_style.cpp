// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/notation/score_style.hpp>

#include <algorithm>
#include <cmath>

namespace ghostnote::notation {

std::optional<ScoreStyle> ScoreStyle::named(std::string_view face,
                                            std::string_view stroke) noexcept {
    const auto f = std::ranges::find(kScoreFaces, face, &FaceSpec::name);
    const auto s = std::ranges::find(kStaffStrokes, stroke);
    if (f == kScoreFaces.end() || s == kStaffStrokes.end()) {
        return std::nullopt;
    }
    return ScoreStyle{static_cast<ScoreFace>(f - kScoreFaces.begin()),
                      static_cast<StaffStroke>(s - kStaffStrokes.begin())};
}

double ScoreStyle::width(const LineItem& line) const noexcept {
    if (*this == ScoreStyle{}) {
        return line.thickness;
    }
    const auto& preset = spec();
    switch (line.role) {
    case Role::StaffLine:
        switch (stroke) {
        case StaffStroke::Straight:
            return line.thickness;
        case StaffStroke::Fine:
            return line.thickness * (.082 / .13);
        case StaffStroke::Heavy:
            return line.thickness * (.185 / .13);
        case StaffStroke::Automatic:
            return line.thickness * (preset.staff / .13);
        }
        break;
    case Role::Stem:
        return line.thickness * (preset.stem / .12);
    case Role::Barline:
        return line.thickness * (line.thickness > .32 ? 1.0 : preset.bar / .16);
    case Role::Hairpin:
        return line.thickness * (preset.hairpin / .16);
    default:
        break;
    }
    return line.thickness;
}

double ScoreStyle::width(const LineItem& line, bool lightPaper) const noexcept {
    if (lightPaper && *this == ScoreStyle{} && line.role == Role::StaffLine &&
        line.thickness == spec().staff) {
        return line.thickness * (0.11 / 0.13);
    }
    return width(line);
}

std::array<Point, 2> ScoreStyle::staffControls(const LineItem& line) noexcept {
    const double span = line.to.x - line.from.x;
    const double bend = std::min(.15, std::abs(span) * .012);
    return {Point{line.from.x + span * .28, line.from.y + bend},
            Point{line.from.x + span * .70, line.to.y - bend}};
}

std::optional<ChordRun> chordRun(const TextItem& text, const ChordFont& font) noexcept {
    if (text.role != Role::Chord || text.knockout) {
        return std::nullopt;
    }
    const double width = font.width(text.text);
    if (width <= 0 || font.capitalHeight <= 0) {
        return std::nullopt;
    }
    const double height = capHeight(text.size) / font.capitalHeight;
    const double scale = std::min(height, textWidth(text) / width);
    const double align = text.align == TextAlign::Left    ? 0.0
                         : text.align == TextAlign::Right ? 1.0
                                                          : 0.5;
    return ChordRun{text.origin.x - width * scale * align, scale, height};
}

} // namespace ghostnote::notation
