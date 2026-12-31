// SPDX-License-Identifier: AGPL-3.0-or-later
// The memory the samples of the instruments take, each and together, and the
// samples several of them play.
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>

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

/// What one sample takes of a budget, which has it back when the sample goes.
class SampleShare {
public:
    explicit SampleShare(std::shared_ptr<SampleBudget> budget) noexcept; ///< null for no limit
    ~SampleShare();
    SampleShare(const SampleShare&) = delete;
    SampleShare& operator=(const SampleShare&) = delete;
    SampleShare(SampleShare&&) = delete;
    SampleShare& operator=(SampleShare&&) = delete;

    /// Takes `bytes`, once, or nothing when they do not fit.
    [[nodiscard]] bool take(std::size_t bytes) noexcept;

private:
    std::shared_ptr<SampleBudget> budget_;
    std::size_t bytes_ = 0;
};

struct SfzSample;

/// How far the reading of sample files has got: those read of those asked for
/// since there was last nothing to read.
struct ReadingProgress {
    std::size_t read = 0;
    std::size_t asked = 0;
};

/// The samples instruments have in memory, each by the file it was read from,
/// so that those which play one file hold it once. From any thread.
class SharedSamples {
public:
    /// The sample of `key` while any instrument holds it; null for none.
    [[nodiscard]] std::shared_ptr<const SfzSample> find(const std::string& key);
    /// The sample of `key` for all to hold: `read`, which takes its memory now,
    /// or the one another thread put here first. Null when it does not fit.
    [[nodiscard]] std::shared_ptr<const SfzSample> share(const std::string& key,
                                                         const std::shared_ptr<SfzSample>& read);
    /// Lets go the names of the samples no one holds any more.
    void tidy();

    /// Counts `files` about to be read, and then as read or given up.
    void expect(std::size_t files);
    void settle(std::size_t files);
    [[nodiscard]] ReadingProgress reading() const;

private:
    mutable std::mutex mutex_;
    ReadingProgress reading_;
    std::map<std::string, std::weak_ptr<const SfzSample>> samples_;
};

/// What an instrument is read under.
struct LoadLimits {
    /// The memory it shares with others; null for none.
    std::shared_ptr<SampleBudget> memory{};
    /// The samples it shares with others; null for none.
    std::shared_ptr<SharedSamples> samples{};
    /// Whether to stop reading, asked before each file from any of the threads
    /// that read them; empty for never.
    std::function<bool()> stopped{};
    /// Whether a stereo sample may keep both its sides; else they are averaged.
    bool sides = true;
    /// Whether each sample is read once a song plays it, and only one for each
    /// key with the instrument (ADR-0512).
    bool asPlayed = false;

    [[nodiscard]] bool stop() const { return stopped && stopped(); }
};

} // namespace ghostnote::audio
