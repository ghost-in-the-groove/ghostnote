// SPDX-License-Identifier: AGPL-3.0-or-later
// Real-time-safe audio block budget timing (LAB-12).
#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace ghostnote::audio {

/// Off-audio-thread summary of audio callback block timings against their
/// deadline (`blockSize / sampleRate`).
struct BlockTiming {
    std::uint64_t count = 0;    ///< total active blocks recorded since reset
    std::uint64_t sampled = 0;  ///< blocks retained in the ring for percentiles
    double sampleRate = 0.0;    ///< device sample rate in Hz
    std::size_t blockSize = 0;  ///< device block size in frames
    double budgetUs = 0.0;      ///< frame budget (blockSize / sampleRate) in microseconds
    double medianUs = 0.0;      ///< median block duration in microseconds
    double p99Us = 0.0;         ///< 99th percentile block duration in microseconds
    double worstUs = 0.0;       ///< maximum block duration since reset in microseconds
    std::uint64_t overruns = 0; ///< blocks exceeding their budget since reset
    double medianPercent = 0.0; ///< medianUs as a percentage of budgetUs
    double p99Percent = 0.0;    ///< p99Us as a percentage of budgetUs
    double worstPercent = 0.0;  ///< worstUs as a percentage of budgetUs

    friend bool operator==(const BlockTiming&, const BlockTiming&) = default;
};

/// Computes percentile, budget, and percentage summary statistics from raw
/// nanosecond samples collected off the audio thread.
[[nodiscard]] BlockTiming summarizeBlockTimings(std::span<const std::uint64_t> durationsNs,
                                                std::uint64_t totalCount, std::uint64_t worstNs,
                                                std::uint64_t overruns, double sampleRate,
                                                std::size_t blockSize);

/// Formats `timing` as the single-line `audio-blocks:` summary shared by
/// `ghostnote-cli play`, the desktop app, and `scripts/usage.py`.
[[nodiscard]] std::string formatBlockTiming(const BlockTiming& timing);

/// Fixed-capacity, lock-free, zero-allocation audio block duration collector.
///
/// Threads:
/// - Audio thread (single producer): calls record() using only lock-free atomic
///   writes into preallocated slots (no allocation, locks, logging, or I/O).
/// - Control thread: calls setFormat() before playback starts and reset() to
///   clear collected timings.
/// - Any off-audio thread: calls snapshot() to read and summarize timings.
template <std::size_t Capacity = 8192>
class BasicBlockTimer {
    static_assert(Capacity >= 1, "BlockTimer capacity must be at least 1");

public:
    static constexpr std::size_t kCapacity = Capacity;

    BasicBlockTimer() = default;
    BasicBlockTimer(const BasicBlockTimer&) = delete;
    BasicBlockTimer& operator=(const BasicBlockTimer&) = delete;
    BasicBlockTimer(BasicBlockTimer&&) = delete;
    BasicBlockTimer& operator=(BasicBlockTimer&&) = delete;

    /// Records the device sample rate and block size known before callbacks run.
    void setFormat(double sampleRate, std::size_t blockSize) noexcept {
        const std::uint64_t epoch = resetEpoch_.load(std::memory_order_acquire) & kEpochMask;
        publishFormat(epoch, sampleRate, blockSize);
    }

    /// Audio thread: records one block's execution duration against its
    /// frame budget (`blockFrames / sampleRate`).
    void record(std::chrono::nanoseconds duration, double sampleRate,
                std::size_t blockFrames) noexcept {
        const std::uint64_t ns =
            duration.count() > 0 ? static_cast<std::uint64_t>(duration.count()) : std::uint64_t{0};
        const std::uint64_t clampedNs = std::min(ns, kValueMask);
        const std::uint64_t epoch = resetEpoch_.load(std::memory_order_acquire) & kEpochMask;

        publishFormat(epoch, sampleRate, blockFrames);

        const bool overrun = sampleRate > 0.0 && blockFrames > 0 &&
                             static_cast<double>(ns) >
                                 (static_cast<double>(blockFrames) / sampleRate) * 1'000'000'000.0;

        std::uint64_t countState = countState_.load(std::memory_order_acquire);
        const std::uint64_t seq =
            (countState >> kValueBits) == epoch ? (countState & kValueMask) : std::uint64_t{0};
        slots_[static_cast<std::size_t>(seq % Capacity)].store((epoch << kValueBits) | clampedNs,
                                                               std::memory_order_relaxed);

        while ((resetEpoch_.load(std::memory_order_acquire) & kEpochMask) == epoch) {
            const std::uint64_t current =
                (countState >> kValueBits) == epoch ? (countState & kValueMask) : std::uint64_t{0};
            const std::uint64_t nextVal = std::min(current + std::uint64_t{1}, kValueMask);
            if (countState_.compare_exchange_weak(countState, (epoch << kValueBits) | nextVal,
                                                  std::memory_order_release,
                                                  std::memory_order_acquire)) {
                break;
            }
        }
        if ((resetEpoch_.load(std::memory_order_acquire) & kEpochMask) != epoch) {
            return;
        }

        std::uint64_t overrunState = overrunsState_.load(std::memory_order_acquire);
        while ((resetEpoch_.load(std::memory_order_acquire) & kEpochMask) == epoch) {
            const bool stale = (overrunState >> kValueBits) != epoch;
            if (!stale && !overrun) {
                break;
            }
            const std::uint64_t current = stale ? std::uint64_t{0} : (overrunState & kValueMask);
            const std::uint64_t nextVal =
                overrun ? std::min(current + std::uint64_t{1}, kValueMask) : current;
            if (overrunsState_.compare_exchange_weak(overrunState, (epoch << kValueBits) | nextVal,
                                                     std::memory_order_release,
                                                     std::memory_order_acquire)) {
                break;
            }
        }

        std::uint64_t worstState = worstState_.load(std::memory_order_acquire);
        while ((resetEpoch_.load(std::memory_order_acquire) & kEpochMask) == epoch) {
            const bool stale = (worstState >> kValueBits) != epoch;
            const std::uint64_t current = stale ? std::uint64_t{0} : (worstState & kValueMask);
            if (!stale && current >= clampedNs) {
                break;
            }
            if (worstState_.compare_exchange_weak(worstState, (epoch << kValueBits) | clampedNs,
                                                  std::memory_order_release,
                                                  std::memory_order_acquire)) {
                break;
            }
        }
    }

    /// Control thread: discards recorded samples and resets counters.
    void reset() noexcept {
        const std::uint64_t nextEpoch =
            (resetEpoch_.fetch_add(std::uint64_t{1}, std::memory_order_acq_rel) +
             std::uint64_t{1}) &
            kEpochMask;
        resetEpochState(countState_, nextEpoch, kValueBits);
        resetEpochState(overrunsState_, nextEpoch, kValueBits);
        resetEpochState(worstState_, nextEpoch, kValueBits);
        resetEpochState(blockSizeState_, nextEpoch, kValueBits);
        resetEpochState(formatEpoch_, nextEpoch, 1U);
    }

    /// Off-audio-thread: reads the preallocated slots and summarizes median,
    /// 99th percentile, worst duration, budget, and overrun count.
    [[nodiscard]] BlockTiming snapshot() const {
        for (int attempt = 0; attempt < 8; ++attempt) {
            const std::uint64_t epoch = resetEpoch_.load(std::memory_order_acquire) & kEpochMask;
            const std::uint64_t countState = countState_.load(std::memory_order_acquire);
            const std::uint64_t overrunState = overrunsState_.load(std::memory_order_acquire);
            const std::uint64_t worstState = worstState_.load(std::memory_order_acquire);
            const std::uint64_t blockSizeState = blockSizeState_.load(std::memory_order_acquire);
            const std::uint64_t formatState = formatEpoch_.load(std::memory_order_acquire);
            if ((countState >> kValueBits) != epoch || (overrunState >> kValueBits) != epoch ||
                (worstState >> kValueBits) != epoch || (blockSizeState >> kValueBits) != epoch ||
                (formatState >> 1U) != epoch) {
                continue;
            }
            const double rate = (formatState & std::uint64_t{1}) != std::uint64_t{0}
                                    ? sampleRate_.load(std::memory_order_acquire)
                                    : 0.0;
            const auto frames = static_cast<std::size_t>(blockSizeState & kValueMask);
            const std::uint64_t totalCount = countState & kValueMask;
            if (totalCount == 0) {
                return summarizeBlockTimings({}, 0, 0, 0, rate, frames);
            }
            const std::size_t n = static_cast<std::size_t>(
                std::min<std::uint64_t>(totalCount, static_cast<std::uint64_t>(Capacity)));
            std::vector<std::uint64_t> samples;
            samples.reserve(n);
            for (std::size_t i = 0; i < n; ++i) {
                const std::uint64_t raw = slots_[i].load(std::memory_order_relaxed);
                if ((raw >> kValueBits) == epoch) {
                    samples.push_back(raw & kValueMask);
                }
            }
            if ((resetEpoch_.load(std::memory_order_acquire) & kEpochMask) != epoch) {
                continue;
            }
            return summarizeBlockTimings(samples, totalCount, worstState & kValueMask,
                                         overrunState & kValueMask, rate, frames);
        }
        return {};
    }

private:
    static constexpr unsigned kValueBits = 40;
    static constexpr unsigned kEpochBits = 24;
    static constexpr std::uint64_t kValueMask = (std::uint64_t{1} << kValueBits) - std::uint64_t{1};
    static constexpr std::uint64_t kEpochMask = (std::uint64_t{1} << kEpochBits) - std::uint64_t{1};

    static_assert(std::atomic<std::uint64_t>::is_always_lock_free);
    static_assert(std::atomic<double>::is_always_lock_free);

    void resetEpochState(std::atomic<std::uint64_t>& target, std::uint64_t nextEpoch,
                         unsigned valueBits) noexcept {
        std::uint64_t cur = target.load(std::memory_order_acquire);
        while ((resetEpoch_.load(std::memory_order_acquire) & kEpochMask) == nextEpoch &&
               (cur >> valueBits) != nextEpoch) {
            if (target.compare_exchange_weak(cur, nextEpoch << valueBits, std::memory_order_release,
                                             std::memory_order_acquire)) {
                break;
            }
        }
    }

    void publishFormat(std::uint64_t epoch, double sampleRate, std::size_t blockSize) noexcept {
        if (sampleRate > 0.0) {
            const std::uint64_t wantFormat = (epoch << 1U) | std::uint64_t{1};
            std::uint64_t formatState = formatEpoch_.load(std::memory_order_acquire);
            if (formatState != wantFormat ||
                sampleRate_.load(std::memory_order_relaxed) != sampleRate) {
                sampleRate_.store(sampleRate, std::memory_order_release);
                while ((resetEpoch_.load(std::memory_order_acquire) & kEpochMask) == epoch) {
                    if (formatEpoch_.compare_exchange_weak(formatState, wantFormat,
                                                           std::memory_order_release,
                                                           std::memory_order_acquire)) {
                        break;
                    }
                }
            }
        } else {
            std::uint64_t formatState = formatEpoch_.load(std::memory_order_acquire);
            while ((resetEpoch_.load(std::memory_order_acquire) & kEpochMask) == epoch &&
                   (formatState >> 1U) != epoch) {
                if (formatEpoch_.compare_exchange_weak(formatState, epoch << 1U,
                                                       std::memory_order_release,
                                                       std::memory_order_acquire)) {
                    break;
                }
            }
        }

        const std::uint64_t clampedFrames =
            std::min(static_cast<std::uint64_t>(blockSize), kValueMask);
        const std::uint64_t wantSize = (epoch << kValueBits) | clampedFrames;
        std::uint64_t sizeState = blockSizeState_.load(std::memory_order_acquire);
        while ((resetEpoch_.load(std::memory_order_acquire) & kEpochMask) == epoch) {
            const bool stale = (sizeState >> kValueBits) != epoch;
            if (sizeState == wantSize || (blockSize == 0 && !stale)) {
                break;
            }
            if (blockSizeState_.compare_exchange_weak(
                    sizeState, wantSize, std::memory_order_release, std::memory_order_acquire)) {
                break;
            }
        }
    }

    std::array<std::atomic<std::uint64_t>, Capacity> slots_{};
    std::atomic<std::uint64_t> resetEpoch_{0};
    std::atomic<std::uint64_t> countState_{0};
    std::atomic<std::uint64_t> overrunsState_{0};
    std::atomic<std::uint64_t> worstState_{0};
    std::atomic<std::uint64_t> blockSizeState_{0};
    std::atomic<std::uint64_t> formatEpoch_{0};
    std::atomic<double> sampleRate_{0.0};
};

/// Off-audio-thread summary of latency from the first playback request to the
/// first non-zero output sample emitted by the audio callback.
struct FirstSampleTiming {
    bool recorded = false;        ///< true once a non-zero sample followed a play request
    double latencyUs = 0.0;       ///< microseconds from play request to first non-zero block
    std::uint64_t framesWait = 0; ///< output frames processed before the first non-zero sample
    double sampleRate = 0.0;      ///< device sample rate when recorded, in Hz
    std::size_t outputLatencyFrames = 0; ///< device-reported output latency in frames, if known
    double outputLatencyMs = 0.0;        ///< outputLatencyFrames as milliseconds at sampleRate

    friend bool operator==(const FirstSampleTiming&, const FirstSampleTiming&) = default;
};

/// Formats `timing` as a single-line `first-sample:` summary shared by
/// `ghostnote-cli play` and real-device playback measurements.
[[nodiscard]] std::string formatFirstSampleTiming(const FirstSampleTiming& timing);

/// Lock-free, zero-allocation tracker for the time from the first Play request
/// to the first non-zero output sample written by the audio callback.
///
/// Threads:
/// - Any off-audio thread: calls markPlayRequested() (only the first call per
///   reset epoch records the start time) and snapshot().
/// - Control thread: calls reset() to clear the current epoch.
/// - Audio thread (single producer): calls isWaiting(), recordSilentBlock(),
///   and recordFirstSample() using only lock-free atomic operations.
class FirstSampleTracker {
public:
    FirstSampleTracker() = default;
    FirstSampleTracker(const FirstSampleTracker&) = delete;
    FirstSampleTracker& operator=(const FirstSampleTracker&) = delete;
    FirstSampleTracker(FirstSampleTracker&&) = delete;
    FirstSampleTracker& operator=(FirstSampleTracker&&) = delete;

    /// Records the timestamp of the first playback request since reset.
    /// Subsequent calls while waiting or after a sample is recorded do nothing.
    void markPlayRequested(
        std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now()) noexcept {
        const std::int64_t nowNs =
            std::chrono::duration_cast<std::chrono::nanoseconds>(now.time_since_epoch()).count();
        std::uint64_t cur = state_.load(std::memory_order_acquire);
        while ((cur & kPhaseMask) == kIdle) {
            const std::uint64_t epoch = cur & ~kPhaseMask;
            if (state_.compare_exchange_weak(cur, epoch | kArming, std::memory_order_acq_rel,
                                             std::memory_order_acquire)) {
                requestedAtNs_.store(nowNs, std::memory_order_relaxed);
                std::uint64_t arming = epoch | kArming;
                static_cast<void>(state_.compare_exchange_strong(arming, epoch | kWaiting,
                                                                 std::memory_order_release,
                                                                 std::memory_order_relaxed));
                return;
            }
        }
    }

    /// Discards the current request/measurement and starts a fresh epoch.
    void reset() noexcept {
        std::uint64_t cur = state_.load(std::memory_order_acquire);
        for (;;) {
            const std::uint64_t nextEpoch = (cur >> 2U) + std::uint64_t{1};
            if (state_.compare_exchange_weak(cur, (nextEpoch << 2U) | kIdle,
                                             std::memory_order_acq_rel,
                                             std::memory_order_acquire)) {
                return;
            }
        }
    }

    /// Audio thread: returns true when armed and awaiting the first non-zero sample.
    [[nodiscard]] bool isWaiting() const noexcept {
        return (state_.load(std::memory_order_acquire) & kPhaseMask) == kWaiting;
    }

    /// Audio thread: counts an all-zero block processed while waiting.
    void recordSilentBlock(std::size_t blockFrames) noexcept {
        const std::uint64_t cur = state_.load(std::memory_order_acquire);
        if ((cur & kPhaseMask) != kWaiting) {
            return;
        }
        const std::uint64_t epoch = cur >> 2U;
        if (localEpoch_ != epoch) {
            localEpoch_ = epoch;
            localFrames_ = 0;
        }
        localFrames_ += static_cast<std::uint64_t>(blockFrames);
    }

    /// Audio thread: records the first non-zero output sample of the epoch.
    void recordFirstSample(
        std::size_t firstNonZeroFrame, double sampleRate, std::size_t outputLatencyFrames,
        std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now()) noexcept {
        const std::uint64_t cur = state_.load(std::memory_order_acquire);
        if ((cur & kPhaseMask) != kWaiting) {
            return;
        }
        const std::uint64_t epoch = cur >> 2U;
        if (localEpoch_ != epoch) {
            localEpoch_ = epoch;
            localFrames_ = 0;
        }
        const std::int64_t nowNs =
            std::chrono::duration_cast<std::chrono::nanoseconds>(now.time_since_epoch()).count();
        firstSampleAtNs_.store(nowNs, std::memory_order_relaxed);
        framesWait_.store(localFrames_ + static_cast<std::uint64_t>(firstNonZeroFrame),
                          std::memory_order_relaxed);
        sampleRate_.store(sampleRate > 0.0 ? sampleRate : 0.0, std::memory_order_relaxed);
        outputLatencyFrames_.store(static_cast<std::uint64_t>(outputLatencyFrames),
                                   std::memory_order_relaxed);
        std::uint64_t expected = cur;
        static_cast<void>(state_.compare_exchange_strong(expected, (epoch << 2U) | kRecorded,
                                                         std::memory_order_release,
                                                         std::memory_order_relaxed));
    }

    /// Off-audio-thread: reads a consistent snapshot of the recorded latency.
    [[nodiscard]] FirstSampleTiming snapshot() const noexcept {
        for (int attempt = 0; attempt < 8; ++attempt) {
            const std::uint64_t state = state_.load(std::memory_order_acquire);
            if ((state & kPhaseMask) != kRecorded) {
                return {};
            }
            const std::int64_t reqNs = requestedAtNs_.load(std::memory_order_relaxed);
            const std::int64_t firstNs = firstSampleAtNs_.load(std::memory_order_relaxed);
            const std::uint64_t frames = framesWait_.load(std::memory_order_relaxed);
            const double rate = sampleRate_.load(std::memory_order_relaxed);
            const auto outLatency =
                static_cast<std::size_t>(outputLatencyFrames_.load(std::memory_order_relaxed));
            if (state_.load(std::memory_order_acquire) != state) {
                continue;
            }
            const std::int64_t deltaNs = firstNs >= reqNs ? (firstNs - reqNs) : std::int64_t{0};
            FirstSampleTiming result;
            result.recorded = true;
            result.latencyUs = static_cast<double>(deltaNs) / 1000.0;
            result.framesWait = frames;
            result.sampleRate = rate;
            result.outputLatencyFrames = outLatency;
            if (rate > 0.0 && outLatency > 0) {
                result.outputLatencyMs = (static_cast<double>(outLatency) / rate) * 1000.0;
            }
            return result;
        }
        return {};
    }

private:
    static constexpr std::uint64_t kPhaseMask = 3;
    static constexpr std::uint64_t kIdle = 0;
    static constexpr std::uint64_t kWaiting = 1;
    static constexpr std::uint64_t kRecorded = 2;
    static constexpr std::uint64_t kArming = 3;

    static_assert(std::atomic<std::uint64_t>::is_always_lock_free);
    static_assert(std::atomic<std::int64_t>::is_always_lock_free);
    static_assert(std::atomic<double>::is_always_lock_free);

    std::atomic<std::uint64_t> state_{kIdle};
    std::atomic<std::int64_t> requestedAtNs_{0};
    std::atomic<std::int64_t> firstSampleAtNs_{0};
    std::atomic<std::uint64_t> framesWait_{0};
    std::atomic<double> sampleRate_{0.0};
    std::atomic<std::uint64_t> outputLatencyFrames_{0};

    // Audio-thread-only frame accumulator for the active epoch.
    std::uint64_t localEpoch_ = 0;
    std::uint64_t localFrames_ = 0;
};

using BlockTimer = BasicBlockTimer<8192>;

} // namespace ghostnote::audio
