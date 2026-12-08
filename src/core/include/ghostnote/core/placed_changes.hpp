// SPDX-License-Identifier: AGPL-3.0-or-later
// Changes placed in the score: a list in order of measure and offset of values
// that change during the song, a track's mix changes (ADR-0191) or an
// effect's (ADR-0342). The questions both ask of their list, and how both move
// with their measures, written once over the change (ADR-0297).
#pragma once

#include <ghostnote/core/fraction.hpp>

#include <algorithm>
#include <concepts>
#include <cstddef>
#include <iterator>
#include <optional>
#include <span>
#include <vector>

namespace ghostnote::core {

/// A change at a place in the score: `offset` whole notes into `measure`, of
/// one of its owner's `parameter`s.
template <class Change>
concept PlacedChange = requires(const Change& change) {
    { change.measure } -> std::convertible_to<std::size_t>;
    { change.offset } -> std::convertible_to<Fraction>;
    change.parameter == change.parameter;
};

/// The changes of `changes` (in order by measure) in measure `measure`, in
/// order: a part of the list, nothing copied.
template <PlacedChange Change>
[[nodiscard]] std::span<const Change> placedIn(std::span<const Change> changes,
                                               std::size_t measure) noexcept {
    const auto [first, last] = std::ranges::equal_range(changes, measure, {}, &Change::measure);
    return {first, last};
}

/// Calls `visit(k, change)` for each of `changes` (in order by measure) every
/// time its measure is played, `order` being the measures as played
/// (Song::playOrder()) and `k` the index in it of that time: in order of
/// play, then of place.
template <PlacedChange Change, class Visit>
void forEachPlayedChange(std::span<const Change> changes, std::span<const std::size_t> order,
                         Visit&& visit) {
    if (changes.empty()) {
        return;
    }
    for (std::size_t k = 0; k < order.size(); ++k) {
        for (const Change& change : placedIn(changes, order[k])) {
            visit(k, change);
        }
    }
}

/// Moves `changes` with their measures when `count` measures are inserted
/// before measure `at`.
template <PlacedChange Change>
void moveForInsertedMeasures(std::vector<Change>& changes, std::size_t at,
                             std::size_t count) noexcept {
    for (Change& change : changes) {
        if (change.measure >= at) {
            change.measure += count;
        }
    }
}

/// Moves `changes` with their measures when measures [at, end) are removed:
/// those in them go with them.
template <PlacedChange Change>
void moveForRemovedMeasures(std::vector<Change>& changes, std::size_t at, std::size_t end) {
    std::erase_if(changes, [&](const Change& change) {
        return change.measure >= at && change.measure < end;
    });
    for (Change& change : changes) {
        if (change.measure >= end) {
            change.measure -= end - at;
        }
    }
}

/// `changes` (in order by `before`) with the change of `wanted`'s parameter at
/// `wanted`'s place set to `wanted`, or taken away when not `keep`. Nothing
/// when that leaves the list as it is.
template <PlacedChange Change, class Before>
[[nodiscard]] std::optional<std::vector<Change>>
withChangeAt(std::span<const Change> changes, const Change& wanted, bool keep, Before&& before) {
    // The one change at this place, where it is or would go.
    const auto at = std::ranges::lower_bound(changes, wanted, before);
    const bool there = at != changes.end() && at->measure == wanted.measure &&
                       at->offset == wanted.offset && at->parameter == wanted.parameter;
    if (!keep && !there) {
        return std::nullopt;
    }
    if (keep && there && *at == wanted) {
        return std::nullopt;
    }
    std::vector<Change> result;
    result.reserve(changes.size() + 1);
    result.insert(result.end(), changes.begin(), at);
    if (keep) {
        result.push_back(wanted);
    }
    result.insert(result.end(), there ? std::next(at) : at, changes.end());
    return result;
}

/// `changes` (in order) kept inside their measures once measure lengths
/// change (ADR-0042, ADR-0191), `isPast(change)` saying which are at or past
/// their measure's new end: of the changes of one parameter in a measure, the
/// last one past the end moves to the start of the next measure, unless one
/// of its parameter already starts it (that one comes later and wins); in the
/// last measure (`measures` being the song's count) it goes, as do the
/// others. The result is in order by `before`. Nothing when no change is past
/// its measure's end.
template <PlacedChange Change, class IsPast, class Before>
[[nodiscard]] std::optional<std::vector<Change>>
keptInsideMeasures(std::span<const Change> changes, std::size_t measures, IsPast&& isPast,
                   Before&& before) {
    if (std::ranges::none_of(changes, isPast)) {
        return std::nullopt;
    }
    std::vector<Change> kept;
    std::vector<Change> moved;
    for (std::size_t i = 0; i < changes.size(); ++i) {
        const Change& change = changes[i];
        if (!isPast(change)) {
            kept.push_back(change);
            continue;
        }
        // In order by measure, offset and parameter: a later one of its
        // parameter in the measure is past the end too.
        bool lastOfItsKind = true;
        for (std::size_t j = i + 1; j < changes.size() && changes[j].measure == change.measure;
             ++j) {
            lastOfItsKind = lastOfItsKind && !(changes[j].parameter == change.parameter);
        }
        if (lastOfItsKind && change.measure + 1 < measures) {
            Change next = change;
            next.measure = change.measure + 1;
            next.offset = Fraction{};
            moved.push_back(next);
        }
    }
    for (const Change& change : moved) {
        const bool taken = std::ranges::any_of(kept, [&change](const Change& other) {
            return other.measure == change.measure && other.offset == change.offset &&
                   other.parameter == change.parameter;
        });
        if (!taken) {
            kept.push_back(change);
        }
    }
    std::ranges::sort(kept, before);
    return kept;
}

} // namespace ghostnote::core
