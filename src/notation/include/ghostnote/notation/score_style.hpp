// SPDX-License-Identifier: AGPL-3.0-or-later
// Engraving choices applied to finished display lists (ADR-0455).
#pragma once

#include <ghostnote/notation/display_list.hpp>
#include <ghostnote/notation/font_outlines.hpp>

#include <array>
#include <optional>
#include <string_view>

namespace ghostnote::notation {

enum class ScoreFace : std::uint8_t { Bravura, Leland, Maestro, Petaluma, MuseJazz, Broadway };
enum class StaffStroke : std::uint8_t { Automatic, Straight, Fine, Heavy };

struct FaceSpec {
    std::string_view name;
    std::string_view chords;
    double staff, stem, bar, beam, slur, hairpin;
};

// Stroke widths in staff spaces. These presets deliberately keep layout,
// including stem centres and the space reserved for every symbol, unchanged.
inline constexpr std::array<FaceSpec, 6> kScoreFaces{
    {{"Bravura", "", .13, .12, .16, .50, .22, .16},
     {"Leland", "", .11, .10, .18, .50, .21, .12},
     {"FinaleMaestro", "", .091, .091, .10, .50, .25, .10},
     {"Petaluma", "PetalumaScript", .134, .164, .19, .52, .27, .15},
     {"MuseJazz", "MuseJazzText", .155, .20, .30, .58, .32, .20},
     {"FinaleBroadway", "FinaleBroadwayText", .12, .15, .15, .47, .33, .15}}};
inline constexpr std::array<std::string_view, 4> kStaffStrokes{"auto", "straight", "fine", "heavy"};

struct ScoreStyle {
    ScoreFace face = ScoreFace::Bravura;
    StaffStroke stroke = StaffStroke::Automatic;

    [[nodiscard]] constexpr const FaceSpec& spec() const noexcept {
        return kScoreFaces[static_cast<std::size_t>(face)];
    }
    [[nodiscard]] constexpr std::string_view strokeName() const noexcept {
        return kStaffStrokes[static_cast<std::size_t>(stroke)];
    }
    [[nodiscard]] static std::optional<ScoreStyle> named(std::string_view face,
                                                         std::string_view stroke) noexcept;
    [[nodiscard]] double width(const LineItem& line) const noexcept;
    /// Line width in staff spaces for screen rendering: default automatic staff
    /// lines thin slightly on light paper (0.13 to 0.11).
    [[nodiscard]] double width(const LineItem& line, bool lightPaper) const noexcept;
    [[nodiscard]] double beamWidth(double width) const noexcept {
        return width * (spec().beam / .5);
    }
    [[nodiscard]] double curveWidth(const CurveItem& curve) const noexcept {
        return curve.role == Role::Slur || curve.role == Role::Tie
                   ? curve.thickness * (spec().slur / .22)
                   : curve.thickness;
    }
    /// A restrained pen stroke with fixed endpoints, identical on every repaint.
    [[nodiscard]] bool handStaff() const noexcept {
        return stroke == StaffStroke::Automatic && !spec().chords.empty();
    }
    [[nodiscard]] static std::array<Point, 2> staffControls(const LineItem& line) noexcept;
    friend bool operator==(const ScoreStyle&, const ScoreStyle&) = default;
};

/// Places a complete chord within the same box used for picking and spacing.
/// Falls back as a unit when the text cannot be shown in the companion font.
struct ChordRun {
    double left;
    double xScale;
    double yScale;
};

[[nodiscard]] std::optional<ChordRun> chordRun(const TextItem& text,
                                               const ChordFont& font) noexcept;

} // namespace ghostnote::notation
