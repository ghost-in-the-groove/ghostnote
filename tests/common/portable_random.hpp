// SPDX-License-Identifier: AGPL-3.0-or-later
// Random choices for tests that must give the same song on every system.
#pragma once

#include <cstddef>
#include <random>

namespace ghostnote::test {

/// One of `count` things, from the generator's own output: the same on every
/// standard library (`std::uniform_int_distribution` is not), so a seed that
/// fails on one platform fails the same way on all.
inline std::size_t pick(std::mt19937& random, std::size_t count) {
    return static_cast<std::size_t>(random() % count);
}

/// An integer from `low` to `high`, both included.
inline int pick(std::mt19937& random, int low, int high) {
    return low + static_cast<int>(pick(random, static_cast<std::size_t>(high - low) + 1));
}

} // namespace ghostnote::test
