// SPDX-License-Identifier: AGPL-3.0-or-later
// Where a tuplet group closes: the one rule the score's brackets, the MusicXML
// export and every other writer of tuplet groups share (ADR-0461).
#pragma once

#include <ghostnote/core/duration.hpp>
#include <ghostnote/core/fraction.hpp>

#include <algorithm>
#include <cstdint>

namespace ghostnote::core {

/// Feed it the beats of one tuplet, in order. A group closes once the written
/// lengths, divided by `actual`, make a unit of exactly 1/2^k whole notes that
/// is at least the shortest undotted note value seen (three triplet eighths, a
/// triplet quarter and an eighth, a dotted quarter and an eighth in a 3:2).
/// The caller decides what a change of tuplet or a non-tuplet beat does: it
/// calls reset(). O(1) per beat, no allocation.
class TupletGroupCloser {
public:
    /// Adds the next beat of the group; true when the group closes with it
    /// (the closer is then empty again, ready for the next group).
    [[nodiscard]] bool add(const Duration& duration) {
        const Fraction value = noteValueLength(duration.value());
        shortest_ = started_ ? std::min(shortest_, value) : value;
        written_ = (started_ ? written_ : Fraction()) +
                   Duration(duration.value(), duration.dots()).length();
        started_ = true;
        const Fraction unit = written_ / Fraction(duration.tuplet().actual());
        const std::int64_t den = unit.denominator();
        if (unit.numerator() == 1 && (den & (den - 1)) == 0 && unit >= shortest_) {
            reset();
            return true;
        }
        return false;
    }

    /// Forgets the open group.
    void reset() noexcept { started_ = false; }

private:
    Fraction written_;
    Fraction shortest_;
    bool started_ = false;
};

} // namespace ghostnote::core
