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
/// plays it, however many ask for it and even at the same time; all of them
/// share one budget of memory, which one that no one plays any more gives back,
/// unless it is kept for whoever may play it again (keep()).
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

    /// The instrument of an .sfz file (SfzBank::open()).
    [[nodiscard]] OpenedBank openSfz(const std::filesystem::path& path, const StopFlag& stop = {});

    /// Reads the instruments of `file` again the next time they are asked for:
    /// its samples may have changed. Those already open play on.
    void forget(const std::filesystem::path& file);

    /// Keeps `banks` open for `owner`, in place of those kept for it before,
    /// though no one plays them; none lets them go. They only fill memory no
    /// one else wants: when an instrument asked for does not fit beside them,
    /// all that is kept goes and the instrument is read again.
    void keep(const void* owner, std::vector<std::shared_ptr<const SfzBank>> banks);
    /// Lets go what is kept for every owner; whether there was any.
    bool letKeptGo();

    [[nodiscard]] const SampleBudget& memory() const noexcept { return *memory_; }

private:
    struct Opening;
    [[nodiscard]] bool abandoned(Opening& opening);

    std::shared_ptr<SampleBudget> memory_;
    std::mutex mutex_;
    std::condition_variable done_;
    std::map<std::string, std::weak_ptr<const SfzBank>> open_;
    std::map<std::string, std::shared_ptr<Opening>> opening_;
    std::map<const void*, std::vector<std::shared_ptr<const SfzBank>>> kept_; ///< by owner
};

/// What an instrument read from `file` is known by: its path, size and time, so
/// that a file written again is another instrument.
[[nodiscard]] std::string fileKey(const std::filesystem::path& file);

} // namespace ghostnote::audio
