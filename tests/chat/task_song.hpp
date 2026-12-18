// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <ghostnote/chat/tools.hpp>

#include <utility>

namespace ghostnote::chat {

/// A song in memory. Counts one history entry per accepted edit.
struct TaskSong final : Host {
    explicit TaskSong(core::Song initial = {}) : document(std::move(initial)) {}
    core::Document document;

    const core::Song& song() const override { return document.song(); }
    bool allow(const ToolRequest& request) const override { return request.kind != Kind::Files; }
    void apply(std::unique_ptr<core::Command> change,
               std::span<const steps::MeasureSpan>) override {
        document.execute(std::move(change));
    }
};
} // namespace ghostnote::chat
