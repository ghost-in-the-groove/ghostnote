// SPDX-License-Identifier: AGPL-3.0-or-later
// Opening sampled instruments (ADR-0481).
#pragma once

#include <ghostnote/audio/sample_budget.hpp>
#include <ghostnote/audio/sfz_bank.hpp>

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace ghostnote::audio {

/// Raised by whoever asked for an instrument and no longer wants it; null for
/// one that waits to the end.
using StopFlag = std::shared_ptr<const std::atomic<bool>>;

/// An instrument, or why it did not open.
using OpenedBank = std::expected<std::shared_ptr<const SfzBank>, std::string>;

/// The memory the instruments of a loader may take together: 2 GiB.
inline constexpr std::size_t kSampleMemory = std::size_t{2} << 30U;

/// Opens the sampled instruments of a program, from any thread and reading on
/// the caller's (and the worker pool). An instrument is read once while anyone
/// plays it, however many ask for it and even at the same time, and so is a
/// sample file that several play. All of them share one budget of memory, which
/// one that no one plays any more gives back, unless it is kept for whoever may
/// play it again (keep()).
class BankLoader {
public:
    using Read = std::function<OpenedBank(const LoadLimits&)>;

    explicit BankLoader(std::size_t memory = kSampleMemory);
    BankLoader(const BankLoader&) = delete;
    BankLoader& operator=(const BankLoader&) = delete;
    BankLoader(BankLoader&&) = delete;
    BankLoader& operator=(BankLoader&&) = delete;
    ~BankLoader();

    /// The instrument of `key`, which names its files and how they are read
    /// (fileKey()): the one already open, the one another thread is opening, or
    /// what `read` gives. Fails as soon as `stop` is raised, while the reading
    /// goes on until all who wait for it have raised theirs.
    [[nodiscard]] OpenedBank open(const std::string& key, const Read& read,
                                  const StopFlag& stop = {});

    /// The instrument of an .sfz file (SfzBank::open()), with its samples or
    /// `asPlayed` (LoadLimits::asPlayed).
    [[nodiscard]] OpenedBank openSfz(const std::filesystem::path& path, const StopFlag& stop = {},
                                     bool asPlayed = false);

    /// Reads `bank` again the next time its files are asked for: they may have
    /// changed, and the samples whose size or time did are read anew. Whoever
    /// plays it plays on. Does nothing when its files have
    /// been read again since, so that all who ask anew share that reading.
    void forget(const std::weak_ptr<const SfzBank>& bank);

    /// Keeps `banks` open for `owner`, in place of those kept for it before,
    /// though no one plays them; none lets them go. They only fill memory no
    /// one else wants: when an instrument asked for does not fit beside them,
    /// all that is kept goes and the instrument is read again.
    void keep(const void* owner, std::vector<std::shared_ptr<const SfzBank>> banks);
    /// Lets go what is kept for every owner; whether there was any.
    bool letKeptGo();

    [[nodiscard]] const SampleBudget& memory() const noexcept { return *memory_; }
    /// How far the instruments being opened, and those that read what a song
    /// plays, have got.
    [[nodiscard]] ReadingProgress reading() const { return samples_->reading(); }
    /// The samples (SfzBank::samples()) of every instrument that takes some of
    /// that memory now: one refused for want of it may fit once any expires.
    [[nodiscard]] std::vector<std::weak_ptr<const void>> held();

private:
    struct Opening;
    [[nodiscard]] bool abandoned(Opening& opening);

    std::shared_ptr<SampleBudget> memory_;
    std::shared_ptr<SharedSamples> samples_;
    std::mutex mutex_;
    std::condition_variable done_;
    std::map<std::string, std::weak_ptr<const SfzBank>> open_;
    std::vector<std::weak_ptr<const void>> held_; ///< by each instrument read
    std::map<std::string, std::shared_ptr<Opening>> opening_;
    std::map<const void*, std::vector<std::shared_ptr<const SfzBank>>> kept_; ///< by owner
};

/// What an instrument read from `file` is known by: its path, size and time, so
/// that a file written again is another instrument.
[[nodiscard]] std::string fileKey(const std::filesystem::path& file);

} // namespace ghostnote::audio
