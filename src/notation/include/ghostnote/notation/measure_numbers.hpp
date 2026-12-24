// SPDX-License-Identifier: AGPL-3.0-or-later
// Where a view writes the number of every measure (ADR-0491).
#pragma once

#include <ghostnote/notation/display_list.hpp>
#include <ghostnote/notation/smufl.hpp>

#include <cstddef>
#include <vector>

namespace ghostnote::notation {

/// The font size of a measure's number, in staff spaces.
inline constexpr double kMeasureNumberText = 1.45;

/// The number of a measure: centred on `foot`, on its baseline.
struct MeasureNumber {
    std::size_t measure = 0;
    Point foot;
    friend bool operator==(const MeasureNumber&, const MeasureNumber&) = default;
};

/// A place for the number of each measure of `page`, in their order: over the
/// barline the measure starts at, or, for the first of a system, over the room
/// before its first note. All stand at one height right over the staff; one
/// goes higher only where the page has ink in its place.
[[nodiscard]] std::vector<MeasureNumber> measureNumbers(const DisplayList& page,
                                                        const EngravingFont& font);

} // namespace ghostnote::notation
