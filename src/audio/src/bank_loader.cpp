// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/audio/bank_loader.hpp>
#include <ghostnote/files/file_name.hpp>

#include <algorithm>
#include <chrono>
#include <exception>
#include <format>
#include <optional>
#include <system_error>
#include <utility>
#include <vector>

namespace ghostnote::audio {

bool SampleBudget::take(std::size_t bytes) noexcept {
    std::size_t used = used_.load();
    do {
        if (bytes > limit_ || used > limit_ - bytes) {
            ++refused_;
            return false;
        }
    } while (!used_.compare_exchange_weak(used, used + bytes));
    return true;
}

void SampleBudget::give(std::size_t bytes) noexcept {
    used_.fetch_sub(bytes);
}

SampleShare::SampleShare(std::shared_ptr<SampleBudget> budget) noexcept
    : budget_(std::move(budget)) {}

SampleShare::~SampleShare() {
    if (budget_) {
        budget_->give(bytes_);
    }
}

bool SampleShare::take(std::size_t bytes) noexcept {
    if (budget_ && !budget_->take(bytes)) {
        return false;
    }
    bytes_ = bytes;
    return true;
}

namespace {

constexpr const char* kStopped = "no longer wanted";

bool raised(const StopFlag& stop) noexcept {
    return stop && stop->load();
}

std::string nameOf(const std::filesystem::path& file) {
    std::error_code error;
    const std::filesystem::path whole = std::filesystem::weakly_canonical(file, error);
    return files::genericUtf8(error ? file : whole);
}

} // namespace

// An instrument being read, by the thread that asked for it first.
struct BankLoader::Opening {
    std::vector<StopFlag> askers;
    bool abandoned = false; // no one waits for it: no one else joins it
    std::optional<OpenedBank> result{};
};

BankLoader::BankLoader(std::size_t memory)
    : memory_(std::make_shared<SampleBudget>(memory)), samples_(std::make_shared<SharedSamples>()) {
}

BankLoader::~BankLoader() = default;

bool BankLoader::abandoned(Opening& opening) {
    const std::scoped_lock lock(mutex_);
    opening.abandoned = opening.abandoned || std::ranges::all_of(opening.askers, raised);
    return opening.abandoned;
}

OpenedBank BankLoader::open(const std::string& key, const Read& read, const StopFlag& stop) {
    if (raised(stop)) {
        return std::unexpected(kStopped);
    }
    std::unique_lock lock(mutex_);
    std::erase_if(open_, [](const auto& entry) { return entry.second.expired(); });
    if (const auto found = open_.find(key); found != open_.end()) {
        if (auto bank = found->second.lock()) {
            return bank;
        }
    }
    if (const auto found = opening_.find(key);
        found != opening_.end() && !found->second->abandoned) {
        const std::shared_ptr<Opening> opening = found->second;
        opening->askers.push_back(stop);
        while (!opening->result) {
            if (raised(stop)) {
                return std::unexpected(kStopped);
            }
            // A flag raised tells no one: looked at now and then.
            done_.wait_for(lock, std::chrono::milliseconds(20));
        }
        return *opening->result;
    }
    const auto opening = std::make_shared<Opening>();
    opening->askers.push_back(stop);
    opening_.insert_or_assign(key, opening); // in place of an abandoned one
    lock.unlock();
    samples_->tidy();

    const auto attempt = [&](bool sides) -> OpenedBank {
        try {
            return read({.memory = memory_,
                         .samples = samples_,
                         .stopped = [this, &opening] { return abandoned(*opening); },
                         .sides = sides});
        } catch (const std::exception& error) {
            return std::unexpected(std::string(error.what()));
        }
    };
    std::size_t refused = memory_->refused();
    OpenedBank result = attempt(true);
    const auto noRoom = [&] {
        return !result && memory_->refused() != refused;
    };
    // What is only kept makes room for what is wanted now, and then the second
    // side of its stereo samples does.
    if (noRoom() && letKeptGo()) {
        refused = memory_->refused();
        result = attempt(true);
    }
    if (noRoom()) {
        result = attempt(false);
    }

    lock.lock();
    opening->result = result;
    if (const auto found = opening_.find(key);
        found != opening_.end() && found->second == opening) {
        opening_.erase(found);
    }
    if (result) {
        open_.insert_or_assign(key, *result);
        std::erase_if(held_, [](const auto& samples) { return samples.expired(); });
        held_.push_back((*result)->samples());
    }
    lock.unlock();
    done_.notify_all();
    return result;
}

OpenedBank BankLoader::openSfz(const std::filesystem::path& path, const StopFlag& stop,
                               bool asPlayed) {
    return open(
        fileKey(path) + (asPlayed ? "as played" : ""),
        [&path, asPlayed](LoadLimits limits) {
            limits.asPlayed = asPlayed;
            return SfzBank::open(path, limits);
        },
        stop);
}

void BankLoader::forget(const std::weak_ptr<const SfzBank>& bank) {
    const std::shared_ptr<const SfzBank> held = bank.lock(); // outlives the lock
    if (!held) {
        return;
    }
    const std::scoped_lock lock(mutex_);
    std::erase_if(open_, [&held](const auto& entry) { return entry.second.lock() == held; });
}

void BankLoader::keep(const void* owner, std::vector<std::shared_ptr<const SfzBank>> banks) {
    // Those kept before go as `banks` does, once the lock is let go.
    const std::scoped_lock lock(mutex_);
    if (banks.empty()) {
        if (const auto found = kept_.find(owner); found != kept_.end()) {
            banks.swap(found->second);
            kept_.erase(found);
        }
    } else {
        kept_[owner].swap(banks);
    }
}

bool BankLoader::letKeptGo() {
    decltype(kept_) gone; // outlives the lock
    const std::scoped_lock lock(mutex_);
    gone.swap(kept_);
    return !gone.empty();
}

std::vector<std::weak_ptr<const void>> BankLoader::held() {
    const std::scoped_lock lock(mutex_);
    std::erase_if(held_, [](const auto& samples) { return samples.expired(); });
    return held_;
}

std::string fileKey(const std::filesystem::path& file) {
    std::error_code error;
    const auto size = std::filesystem::file_size(file, error);
    const auto time = std::filesystem::last_write_time(file, error);
    return std::format("{}|{}|{}|", nameOf(file), size,
                       static_cast<long long>(time.time_since_epoch().count()));
}

} // namespace ghostnote::audio
