// SPDX-License-Identifier: AGPL-3.0-or-later
// A lock-free queue of samples between two threads (ADR-0029).
#pragma once

#include <atomic>
#include <cstddef>
#include <span>
#include <vector>

namespace ghostnote::audio {

/// Carries samples from one producer thread (an audio input callback, the
/// player's audio thread) to one consumer thread (the tuner, a meter,
/// ADR-0386). Neither side ever allocates, locks or blocks; when the consumer
/// falls behind, the samples that do not fit are dropped and counted.
class SampleRing {
public:
    /// Room for at least `capacity` samples (rounded up to a power of two).
    explicit SampleRing(std::size_t capacity);

    [[nodiscard]] std::size_t capacity() const noexcept { return buffer_.size(); }

    /// Producer: appends what fits of `samples` and returns how many.
    std::size_t write(std::span<const float> samples) noexcept;

    /// Producer: appends what fits of stereo frames, left then right, and
    /// returns how many frames: `left` on both sides when `right` is empty,
    /// silence when both are (`frames` of it). The ring then holds whole
    /// frames as long as it was only ever written so; its capacity is even.
    std::size_t writeFrames(std::span<const float> left, std::span<const float> right,
                            std::size_t frames) noexcept;

    /// Producer: the samples it has ever written (dropped ones not counted).
    [[nodiscard]] std::size_t written() const noexcept {
        return written_.load(std::memory_order_relaxed);
    }

    /// Consumer: takes up to `out.size()` samples, oldest first, and returns
    /// how many.
    std::size_t read(std::span<float> out) noexcept;

    /// Consumer: discards the samples waiting to be read that came before the
    /// producer's written() was `total`.
    void skipTo(std::size_t total) noexcept;

    /// Consumer: discards every sample waiting to be read.
    void clear() noexcept {
        read_.store(written_.load(std::memory_order_acquire), std::memory_order_release);
    }

    /// Consumer: samples waiting to be read.
    [[nodiscard]] std::size_t available() const noexcept;

    /// Samples dropped so far because the ring was full.
    [[nodiscard]] std::size_t dropped() const noexcept {
        return dropped_.load(std::memory_order_relaxed);
    }

private:
    std::vector<float> buffer_;
    std::size_t mask_;
    std::atomic<std::size_t> written_{0}; // samples ever written; only the producer stores
    std::atomic<std::size_t> read_{0};    // samples ever read; only the consumer stores
    std::atomic<std::size_t> dropped_{0};
};

} // namespace ghostnote::audio
