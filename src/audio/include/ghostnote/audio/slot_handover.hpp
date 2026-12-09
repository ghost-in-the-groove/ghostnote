// SPDX-License-Identifier: AGPL-3.0-or-later
// Preallocated payloads handed from one writer to the audio thread without
// locks (ADR-0403).
#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace ghostnote::audio::detail {

/// The seam a SlotHandover calls between the reader's pin and its
/// confirmation. Production code calls nothing; a test passes a type whose
/// `beforeConfirm()` runs the writer there, to drive the interleavings that
/// make confirmations fail without relying on timing.
struct NoHandoverSeam {
    static void beforeConfirm() noexcept {}
};

/// Hands payloads from one writer thread to one reader thread (the audio
/// thread) through three preallocated slots, without locks, waits or
/// allocations on either side (ADR-0403). `RecordingStream` hands its ring
/// slots to the audio thread through one, `RecordingPlayback` its sync maps.
///
/// The writer fills a slot that is neither published nor pinned
/// (`freeSlot()`), then publishes it with a generation. The reader pins the
/// published slot and confirms it is still the published one; the slot stays
/// the reader's until the pin is let go, so the writer never refills it
/// meanwhile. Three slots suffice: the writer avoids at most two, the
/// published one and the pinned one.
///
/// When the writer publishes between every pin and its confirmation, the
/// reader gives up after `kPinAttempts` and its pin holds nothing: a reader
/// never reads a slot it has not confirmed.
///
/// One writer at a time (one thread, or several taking turns under a lock)
/// and one reader at a time. A writer may keep writing a published slot only
/// through what the payload itself shares safely (the stream's ring
/// positions are atomics).
template <typename Payload, typename Seam = NoHandoverSeam>
class SlotHandover {
public:
    static constexpr std::size_t kSlotCount = 3;
    static constexpr int kPinAttempts = 4;

    /// The reader's hold on a published slot, let go when destroyed. Holds
    /// nothing when no slot could be confirmed.
    template <typename View>
    class BasicPin {
    public:
        BasicPin(const BasicPin&) = delete;
        BasicPin& operator=(const BasicPin&) = delete;
        BasicPin(BasicPin&&) = delete;
        BasicPin& operator=(BasicPin&&) = delete;
        ~BasicPin() { pinned_.store(kNoSlot, std::memory_order_seq_cst); }

        explicit operator bool() const noexcept { return payload_ != nullptr; }
        [[nodiscard]] View& operator*() const noexcept { return *payload_; }
        [[nodiscard]] View* operator->() const noexcept { return payload_; }
        /// The generation the slot was published with; 0 when holding nothing.
        [[nodiscard]] std::uint64_t generation() const noexcept { return generation_; }

    private:
        friend class SlotHandover;
        BasicPin(std::atomic<std::size_t>& pinned, View* payload,
                 std::uint64_t pinnedGeneration) noexcept
            : pinned_(pinned), payload_(payload), generation_(pinnedGeneration) {}

        std::atomic<std::size_t>& pinned_;
        View* payload_;
        std::uint64_t generation_;
    };

    using Pin = BasicPin<Payload>;
    using ConstPin = BasicPin<const Payload>;

    SlotHandover() = default;
    SlotHandover(const SlotHandover&) = delete;
    SlotHandover& operator=(const SlotHandover&) = delete;
    SlotHandover(SlotHandover&&) = delete;
    SlotHandover& operator=(SlotHandover&&) = delete;
    ~SlotHandover() = default;

    /// Writer: a slot the reader cannot be reading, neither the published one
    /// nor the pinned one.
    [[nodiscard]] std::size_t freeSlot() const noexcept {
        const std::uint64_t word = published_.load(std::memory_order_acquire);
        const std::size_t published =
            (word >> kIndexBits) == 0 ? kNoSlot : static_cast<std::size_t>(word & kIndexMask);
        const std::size_t pinned = pinned_.load(std::memory_order_seq_cst);
        for (std::size_t index = 0; index < kSlotCount; ++index) {
            if (index != published && index != pinned) {
                return index;
            }
        }
        return 0; // unreachable: three slots, at most two taken
    }

    /// Writer: slot `index`, to fill one from freeSlot() (or every slot before
    /// the reader starts).
    [[nodiscard]] Payload& slot(std::size_t index) noexcept { return slots_[index]; }

    /// Writer: makes slot `index` the one the reader pins next, tagged with
    /// `newGeneration` (not 0, below 2^62).
    void publish(std::size_t index, std::uint64_t newGeneration) noexcept {
        published_.store((newGeneration << kIndexBits) | static_cast<std::uint64_t>(index),
                         std::memory_order_seq_cst);
    }

    /// Writer: the payload published last, or null before the first publish.
    /// The reader may be reading it too, so the writer only reads it.
    [[nodiscard]] const Payload* latest() const noexcept {
        const std::uint64_t word = published_.load(std::memory_order_acquire);
        return (word >> kIndexBits) == 0 ? nullptr : &slots_[word & kIndexMask];
    }

    /// Any thread: the generation published last, 0 before the first publish.
    [[nodiscard]] std::uint64_t generation() const noexcept {
        return published_.load(std::memory_order_acquire) >> kIndexBits;
    }

    /// Reader: pins the published slot.
    [[nodiscard]] Pin pin() noexcept {
        const Acquired got = acquire();
        return Pin(pinned_, got.generation == 0 ? nullptr : &slots_[got.index], got.generation);
    }

    /// Reader: pins the published slot, to read it only.
    [[nodiscard]] ConstPin pin() const noexcept {
        const Acquired got = acquire();
        return ConstPin(pinned_, got.generation == 0 ? nullptr : &slots_[got.index],
                        got.generation);
    }

private:
    static_assert(std::atomic<std::uint64_t>::is_always_lock_free);
    static_assert(std::atomic<std::size_t>::is_always_lock_free);

    static constexpr std::size_t kNoSlot = kSlotCount;
    static constexpr unsigned kIndexBits = 2;
    static constexpr std::uint64_t kIndexMask = (std::uint64_t{1} << kIndexBits) - 1;

    struct Acquired {
        std::uint64_t generation = 0; // 0: nothing confirmed
        std::size_t index = 0;
    };

    // Pins the published slot, then confirms it is still the published one:
    // the pin is stored before the writer's next freeSlot() reads it, or the
    // confirmation sees that writer's publish (both seq_cst).
    [[nodiscard]] Acquired acquire() const noexcept {
        std::uint64_t seen = published_.load(std::memory_order_acquire);
        for (int attempt = 0; attempt < kPinAttempts; ++attempt) {
            const std::uint64_t seenGeneration = seen >> kIndexBits;
            const auto index = static_cast<std::size_t>(seen & kIndexMask);
            if (seenGeneration == 0 || index >= kSlotCount) {
                return {};
            }
            pinned_.store(index, std::memory_order_seq_cst);
            Seam::beforeConfirm();
            const std::uint64_t confirmed = published_.load(std::memory_order_seq_cst);
            if (confirmed == seen) {
                return {.generation = seenGeneration, .index = index};
            }
            seen = confirmed;
        }
        // The writer published between every pin and its confirmation. The
        // slot seen last was never pinned, so the writer may refill it: hold
        // nothing rather than read it.
        return {};
    }

    std::array<Payload, kSlotCount> slots_{};
    // (generation << 2) | slot index of the slot published last; generation 0
    // until the first publish.
    std::atomic<std::uint64_t> published_{0};
    // The slot the reader pinned, kNoSlot when it holds none.
    mutable std::atomic<std::size_t> pinned_{kNoSlot};
};

} // namespace ghostnote::audio::detail
