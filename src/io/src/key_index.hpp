// SPDX-License-Identifier: AGPL-3.0-or-later
// Internal: lazy open-addressed hash index preserving insertion order and zero
// heap allocations for empty or tiny collections.
#pragma once

#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/song.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

namespace ghostnote::io::detail {

[[nodiscard]] inline std::size_t mixHash(std::size_t value) noexcept {
    if constexpr (sizeof(std::size_t) >= 8) {
        value ^= value >> 30U;
        value *= std::size_t{0xbf58476d1ce4e5b9ULL};
        value ^= value >> 27U;
        value *= std::size_t{0x94d049bb133111ebULL};
        value ^= value >> 31U;
        return value;
    } else {
        value ^= value >> 16U;
        value *= std::size_t{0x45d9f3bU};
        value ^= value >> 16U;
        value *= std::size_t{0x45d9f3bU};
        value ^= value >> 16U;
        return value;
    }
}

[[nodiscard]] inline std::size_t hashCombine(std::size_t seed, std::size_t value) noexcept {
    if constexpr (sizeof(std::size_t) >= 8) {
        seed ^= mixHash(value) + std::size_t{0x9e3779b97f4a7c15ULL} + (seed << 6U) + (seed >> 2U);
    } else {
        seed ^= mixHash(value) + std::size_t{0x9e3779b9U} + (seed << 6U) + (seed >> 2U);
    }
    return seed;
}

[[nodiscard]] inline std::size_t hashFraction(const core::Fraction& value) noexcept {
    std::size_t seed = mixHash(static_cast<std::size_t>(value.numerator()));
    return hashCombine(seed, static_cast<std::size_t>(value.denominator()));
}

[[nodiscard]] inline std::size_t hashText(std::string_view text) noexcept {
    return std::hash<std::string_view>{}(text);
}

[[nodiscard]] inline std::size_t hashPlace(std::size_t measure,
                                           const core::Fraction& offset) noexcept {
    return hashCombine(mixHash(measure), hashFraction(offset));
}

[[nodiscard]] inline std::size_t hashMixKey(std::size_t measure, const core::Fraction& offset,
                                            core::MixParameter parameter) noexcept {
    return hashCombine(hashPlace(measure, offset), static_cast<std::size_t>(parameter));
}

/// Indexes elements stored in an external contiguous container by integer index.
/// Scans linearly up to `kLinearLimit` items with zero hash-table allocations,
/// then builds an open-addressed table for O(1) amortized lookups.
class KeyIndex {
public:
    static constexpr std::size_t kNotFound = static_cast<std::size_t>(-1);
    static constexpr std::size_t kLinearLimit = 8;

    template <typename HashKey, typename EqualsAt>
    [[nodiscard]] std::size_t find(std::size_t count, HashKey&& hashKey,
                                   EqualsAt&& equalsAt) const {
        if (buckets_.empty()) {
            for (std::size_t i = 0; i < count; ++i) {
                if (equalsAt(i)) {
                    return i;
                }
            }
            return kNotFound;
        }
        const std::size_t hash = hashKey();
        const std::size_t mask = buckets_.size() - 1;
        std::size_t slot = hash & mask;
        for (;;) {
            const std::size_t entry = buckets_[slot];
            if (entry == kNotFound) {
                return kNotFound;
            }
            if (hashes_[entry] == hash && equalsAt(entry)) {
                return entry;
            }
            slot = (slot + 1) & mask;
        }
    }

    /// Records the newly appended item at `newSize - 1`, building the hash table
    /// once `newSize` exceeds `kLinearLimit`.
    template <typename HashAt>
    void record(std::size_t newSize, HashAt&& hashAt) {
        if (buckets_.empty()) {
            if (newSize <= kLinearLimit) {
                return;
            }
            hashes_.reserve(32);
            for (std::size_t i = 0; i < newSize; ++i) {
                hashes_.push_back(hashAt(i));
            }
            rehash(32);
            return;
        }
        const std::size_t index = newSize - 1;
        const std::size_t hash = hashAt(index);
        hashes_.push_back(hash);
        if (hashes_.size() * 2 > buckets_.size()) {
            rehash(buckets_.size() * 2);
            return;
        }
        place(index, hash);
    }

    /// Builds an index for `count` already-stored items when `count > kLinearLimit`.
    template <typename HashAt>
    void build(std::size_t count, HashAt&& hashAt) {
        clear();
        if (count <= kLinearLimit) {
            return;
        }
        hashes_.reserve(count);
        for (std::size_t i = 0; i < count; ++i) {
            hashes_.push_back(hashAt(i));
        }
        std::size_t capacity = 32;
        while (count * 2 > capacity) {
            capacity *= 2;
        }
        rehash(capacity);
    }

    void clear() noexcept {
        hashes_.clear();
        buckets_.clear();
    }

private:
    void place(std::size_t index, std::size_t hash) noexcept {
        const std::size_t mask = buckets_.size() - 1;
        std::size_t slot = hash & mask;
        while (buckets_[slot] != kNotFound) {
            slot = (slot + 1) & mask;
        }
        buckets_[slot] = index;
    }

    void rehash(std::size_t capacity) {
        buckets_.assign(capacity, kNotFound);
        for (std::size_t i = 0; i < hashes_.size(); ++i) {
            place(i, hashes_[i]);
        }
    }

    std::vector<std::size_t> hashes_;
    std::vector<std::size_t> buckets_;
};

} // namespace ghostnote::io::detail
