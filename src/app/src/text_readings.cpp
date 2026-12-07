// SPDX-License-Identifier: AGPL-3.0-or-later
#include "text_readings.hpp"

#include <algorithm>
#include <utility>

namespace ghostnote::app {

void TextReadings::start(std::shared_ptr<const std::string> text, const core::Song& song,
                         std::uint64_t revision, const QStringList& warnings) {
    text_ = std::move(text);
    read_ = {};
    asked_ = {};
    strings_.clear();
    readings_.clear();
    if (!text_) {
        return;
    }
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        const auto& tuning = song.track(t).staff(0).tuning();
        if (tuning && std::ranges::find(strings_, tuning->stringCount()) == strings_.end()) {
            strings_.push_back(tuning->stringCount());
        }
    }
    readings_.emplace(revision, Reading{read_, warnings});
}

TextReadings::Ask TextReadings::ask(const io::TextTabOptions& options) {
    if (options == asked_) {
        return Ask::Nothing;
    }
    asked_ = options;
    return options == read_ ? Ask::Drop : Ask::Read;
}

void TextReadings::discardHistory(std::uint64_t oldest, std::uint64_t parent) noexcept {
    if (!readings_.empty() && readings_.begin()->first < oldest) {
        readings_.erase(readings_.begin(), readings_.lower_bound(oldest));
    }
    if (!readings_.empty() && readings_.rbegin()->first > parent) {
        readings_.erase(readings_.upper_bound(parent), readings_.end());
    }
}

void TextReadings::replaced(const io::TextTabOptions& options, const QStringList& warnings,
                            std::uint64_t before, const QStringList& warningsBefore,
                            std::uint64_t after) {
    // The state before keeps what it was read with, for undo to give back.
    readings_.try_emplace(before, Reading{read_, warningsBefore});
    read_ = options;
    asked_ = options;
    readings_.insert_or_assign(after, Reading{options, warnings});
}

std::optional<QStringList> TextReadings::returnTo(std::uint64_t revision) {
    const auto found = readings_.find(revision);
    if (!text_ || found == readings_.end()) {
        return std::nullopt;
    }
    read_ = found->second.options;
    asked_ = read_;
    return found->second.warnings;
}

} // namespace ghostnote::app
