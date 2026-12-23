// SPDX-License-Identifier: AGPL-3.0-or-later
// The memory the samples of the instruments take, each and together.
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>

namespace ghostnote::audio {

/// Bytes that several takers share, from any thread.
class SampleBudget {
public:
    explicit SampleBudget(std::size_t limit) noexcept : limit_(limit) {}

    /// Takes `bytes` of what is left, or nothing when they do not fit.
    [[nodiscard]] bool take(std::size_t bytes) noexcept;
    void give(std::size_t bytes) noexcept;

    [[nodiscard]] std::size_t limit() const noexcept { return limit_; }
    [[nodiscard]] std::size_t used() const noexcept { return used_.load(); }
    /// How many times take() gave nothing so far.
    [[nodiscard]] std::size_t refused() const noexcept { return refused_.load(); }

private:
    std::size_t limit_;
    std::atomic<std::size_t> used_{0};
    std::atomic<std::size_t> refused_{0};
};

/// What one instrument takes: within a limit of its own and, when it is opened
/// with others, within the one they share, which has it back when the
/// instrument goes.
class SampleShare {
public:
    enum class Taken : std::uint8_t { Yes, OverOwn, OverTogether };

    SampleShare(std::size_t limit, std::shared_ptr<SampleBudget> together) noexcept;
    ~SampleShare();
    SampleShare(const SampleShare&) = delete;
    SampleShare& operator=(const SampleShare&) = delete;
    SampleShare(SampleShare&&) = delete;
    SampleShare& operator=(SampleShare&&) = delete;

    [[nodiscard]] Taken take(std::size_t bytes) noexcept;
    void give(std::size_t bytes) noexcept;
    [[nodiscard]] std::size_t bytes() const noexcept { return own_.used(); }

private:
    SampleBudget own_;
    std::shared_ptr<SampleBudget> together_; // null for an instrument on its own
};

/// What an instrument is read under.
struct LoadLimits {
    /// The memory it shares with others; null for none.
    std::shared_ptr<SampleBudget> memory{};
    /// Whether to stop reading, asked before each file from any of the threads
    /// that read them; empty for never.
    std::function<bool()> stopped{};

    [[nodiscard]] bool stop() const { return stopped && stopped(); }
};

} // namespace ghostnote::audio
