// SPDX-License-Identifier: AGPL-3.0-or-later
// Where the fretting hand is at a place in a staff, and how hard a chord is to
// play from there (ADR-0196, ADR-0503): what the staff and the piano roll both
// choose a string by. Defined in string_choice.cpp; private to ghostnote_core.
#pragma once

#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/measure.hpp>
#include <ghostnote/core/tuning.hpp>

#include "hand_model.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

namespace ghostnote::core::detail {

/// The hand at `offset` of measure `measure` in a voice, over the beat there:
/// as the last beats with stopped notes left it, else where the next one puts
/// it, else by the nut. `measureAt` gives each of the staff's `count` measures.
[[nodiscard]] HandWindow handAt(const std::function<const Measure&(std::size_t)>& measureAt,
                                std::size_t count, std::size_t measure, std::size_t voice,
                                const Fraction& offset);

/// How hard `chord` with `added` is to play with the hand at `hand`; the
/// lower, the better.
[[nodiscard]] std::int64_t effortWith(std::vector<FretPosition> chord, const FretPosition& added,
                                      const HandWindow& hand);

/// The strings the voices of `measure` other than `voice` sound on from `from`
/// up to `until`, or at `from` alone.
[[nodiscard]] std::vector<int> stringsHeard(const Measure& measure, std::size_t voice,
                                            const Fraction& from, const Fraction& until);

} // namespace ghostnote::core::detail
