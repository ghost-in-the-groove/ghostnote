// SPDX-License-Identifier: AGPL-3.0-or-later
// The song's layout settings (ADR-0153): what a writer would otherwise adjust
// in many places. Their defaults are what the layout used before they existed.
#pragma once

#include <cstdint>
#include <optional>

namespace ghostnote::core {

/// Paper, staff size, margins, spacing and the least distances of the song's
/// pages. Lengths of the paper are in millimetres, distances between staves
/// and systems in staff spaces.
struct LayoutSettings {
    static constexpr double kMinPaper = 50.0; ///< mm, either side
    static constexpr double kMaxPaper = 1000.0;
    static constexpr double kMinStaffSpace = 0.5; ///< mm
    static constexpr double kMaxStaffSpace = 5.0;
    static constexpr int kMinDensity = 70; ///< percent of every ideal space
    static constexpr int kMaxDensity = 150;
    static constexpr int kDefaultDensity = 100;  ///< for a reader who chose none
    static constexpr double kMaxDistance = 20.0; ///< staff spaces, any of the four

    double paperWidth = 210.0; ///< A4
    double paperHeight = 297.0;
    double staffSpace = 1.75; ///< mm between two lines of a staff
    double margin = 15.0;     ///< mm on every side, less than a third of either side
    /// How wide its measures are; none leaves it to who reads the song (ADR-0505).
    std::optional<std::uint8_t> density{};
    double staffDistance = 4.0;  ///< at least between the lines of neighbouring staves
    double staffInkGap = 1.0;    ///< at least between their ink
    double systemDistance = 6.0; ///< at least between the lines of neighbouring systems
    double systemInkGap = 2.0;   ///< at least between their ink
    /// The last system is stretched to the full width only when its natural
    /// width is at least this share of it, 0 to 1.
    double lastSystemFill = 0.6;

    friend bool operator==(const LayoutSettings&, const LayoutSettings&) = default;
};

/// Throws std::invalid_argument, naming the setting, for a value outside its
/// range (a NaN included).
void checkLayoutSettings(const LayoutSettings& settings);

} // namespace ghostnote::core
