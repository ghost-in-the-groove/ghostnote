// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <atomic>
#include <cstdint>
#include <optional>

namespace ghostnote::audio::detail {

/// Requests from the control side of the test tone to the device callback.
class ToneRequest {
public:
    struct Parameters {
        double frequencyHz;
        double seconds;
    };

    void request(double frequencyHz, double seconds) noexcept {
        frequencyHz_.store(frequencyHz, std::memory_order_relaxed);
        seconds_.store(seconds, std::memory_order_relaxed);
        std::uint64_t before = state_.load(std::memory_order_relaxed);
        // Publish the next generation and its playing bit together.
        while (!state_.compare_exchange_weak(before, ((before & ~kPlaying) + 2) | kPlaying,
                                             std::memory_order_release,
                                             std::memory_order_relaxed)) {
        }
    }

    [[nodiscard]] std::optional<Parameters> take() noexcept {
        const std::uint64_t request = state_.load(std::memory_order_acquire);
        if ((request & kPlaying) == 0 || request == taken_) {
            return std::nullopt;
        }
        taken_ = request;
        return Parameters{frequencyHz_.load(std::memory_order_relaxed),
                          seconds_.load(std::memory_order_relaxed)};
    }

    void finish() noexcept {
        if (taken_ != 0) {
            std::uint64_t expected = taken_;
            state_.compare_exchange_strong(expected, taken_ & ~kPlaying, std::memory_order_release,
                                           std::memory_order_relaxed);
            taken_ = 0;
        }
    }

    void deviceStopped() noexcept { state_.fetch_and(~kPlaying, std::memory_order_release); }

    [[nodiscard]] bool isPlaying() const noexcept {
        return (state_.load(std::memory_order_acquire) & kPlaying) != 0;
    }

private:
    static constexpr std::uint64_t kPlaying = 1;
    static_assert(std::atomic<std::uint64_t>::is_always_lock_free);
    static_assert(std::atomic<double>::is_always_lock_free);
    std::atomic<double> frequencyHz_{440.0};
    std::atomic<double> seconds_{0.0};
    std::atomic<std::uint64_t> state_{0}; // generation and playing bit
    std::uint64_t taken_ = 0;             // audio thread
};

} // namespace ghostnote::audio::detail
