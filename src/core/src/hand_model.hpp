// SPDX-License-Identifier: AGPL-3.0-or-later
// The ADR-0196 4-fret hand-window, shift, and stretch cost model shared by
// fretting (`fretting.cpp`) and chord ranking (`chord_rank.cpp`). Private to
// ghostnote_core.
#pragma once

#include <algorithm>
#include <cstdint>
#include <span>
#include <utility>

namespace ghostnote::core::detail {

/// Frets the hand covers above the index finger's fret (4 frets total: index..index + 3).
inline constexpr int kHandCoverSpan = 3;
/// Base cost of a hand position shift (ADR-0196).
inline constexpr std::int64_t kShiftBase = 160;
/// Quadratic (or linear when released) per-fret shift penalty (ADR-0196).
inline constexpr std::int64_t kShiftQuad = 40;

/// Where the index finger can sit to cover a moment's or chord's fretted notes.
struct HandWindow {
    int low = 0;
    int high = 0;
    bool known = false;
    bool free = false; // no fretted note is held: the hand is carried

    friend constexpr bool operator==(const HandWindow&, const HandWindow&) noexcept = default;
};

/// Index-finger fret window `[low, high]` able to reach fretted notes in `[lowFret, highFret]`.
/// Returns an unknown window when `highFret <= 0` or the range is empty/invalid.
[[nodiscard]] constexpr HandWindow handWindowForRange(int lowFret, int highFret) noexcept {
    if (highFret <= 0 || lowFret <= 0 || lowFret > highFret) {
        return {};
    }
    if (highFret - lowFret > kHandCoverSpan) {
        return HandWindow{.low = lowFret, .high = lowFret, .known = true};
    }
    return HandWindow{
        .low = std::max(1, highFret - kHandCoverSpan),
        .high = lowFret,
        .known = true,
    };
}

/// Index-finger fret window for a chord shape's per-string relative frets (`<= 0` = open/muted).
[[nodiscard]] constexpr HandWindow handWindowForShape(std::span<const int> relativeFrets) noexcept {
    int minStopped = 0;
    int maxStopped = 0;
    bool anyStopped = false;
    for (const int fret : relativeFrets) {
        if (fret > 0) {
            if (!anyStopped) {
                minStopped = fret;
                maxStopped = fret;
                anyStopped = true;
            } else {
                minStopped = std::min(minStopped, fret);
                maxStopped = std::max(maxStopped, fret);
            }
        }
    }
    if (!anyStopped) {
        return {};
    }
    return handWindowForRange(minStopped, maxStopped);
}

/// Minimum frets the index finger must shift between `a` and `b` (0 if either is unknown or they
/// overlap).
[[nodiscard]] constexpr int handShiftDistance(const HandWindow& a, const HandWindow& b) noexcept {
    if (!a.known || !b.known) {
        return 0;
    }
    const int low = std::max(a.low, b.low);
    const int high = std::min(a.high, b.high);
    if (low <= high) {
        return 0;
    }
    return std::max(b.low - a.high, a.low - b.high);
}

/// Hand window and shift distance (in frets) after following `before` with a moment needing
/// `need`.
[[nodiscard]] constexpr std::pair<HandWindow, int> followHand(const HandWindow& before,
                                                              const HandWindow& need) noexcept {
    if (!need.known) {
        HandWindow carried = before;
        carried.free = true;
        return {carried, 0};
    }
    if (!before.known) {
        return {need, 0};
    }
    const int low = std::max(before.low, need.low);
    const int high = std::min(before.high, need.high);
    if (low <= high) {
        return {HandWindow{.low = low, .high = high, .known = true}, 0};
    }
    return {need, std::max(need.low - before.high, before.low - need.high)};
}

/// Cost of shifting `frets` frets; linear in distance when the hand held nothing (`released`).
[[nodiscard]] constexpr std::int64_t handShiftCost(int frets, bool released = false) noexcept {
    if (frets <= 0) {
        return 0;
    }
    const auto d = static_cast<std::int64_t>(frets);
    // A hand that holds nothing has time to go: as far costs as little as near.
    return kShiftBase + kShiftQuad * d * (released ? std::int64_t{1} : d);
}

/// Penalty for fretted notes spanning more than `kHandCoverSpan` frets (ADR-0196).
[[nodiscard]] constexpr std::int64_t handStretchCost(int span) noexcept {
    if (span <= kHandCoverSpan) {
        return 0;
    }
    if (span == kHandCoverSpan + 1) {
        return 160;
    }
    if (span == kHandCoverSpan + 2) {
        return 480;
    }
    return 1920 + std::int64_t{960} * (span - kHandCoverSpan - 3);
}

} // namespace ghostnote::core::detail
