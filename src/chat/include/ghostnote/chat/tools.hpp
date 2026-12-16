// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <ghostnote/steps/edit_steps.hpp>
#include <ghostnote/steps/song_changes.hpp>

#include <memory>
#include <span>
#include <string>
#include <string_view>

namespace ghostnote::chat {
enum class Kind { Read, Window, Change, Files };

struct ToolRequest {
    Kind kind;
    std::string_view name;
    std::string_view arguments;
    std::vector<std::string> paths{};
    std::string action{};
};

struct Reply {
    std::string text;
    bool error = false;
    std::string pngBase64{};
};

/// One synchronous call on the owner's thread. Views in a ToolRequest live
/// only until allow returns. A deferred caller must retain the original bytes.
class Host {
public:
    virtual ~Host() = default;
    [[nodiscard]] virtual const core::Song& song() const = 0;
    [[nodiscard]] virtual steps::StepState stepState() const { return {}; }
    [[nodiscard]] virtual std::vector<core::Song> sources() const { return {}; }
    [[nodiscard]] virtual std::string undoName() const { return "Chat: edit"; }
    [[nodiscard]] virtual std::string selection() const { return {}; }
    [[nodiscard]] virtual std::string viewName() const { return "score"; }
    [[nodiscard]] virtual bool allow(const ToolRequest& request) const {
        return request.kind == Kind::Read || request.kind == Kind::Window;
    }
    virtual void apply(std::unique_ptr<core::Command> change,
                       std::span<const steps::MeasureSpan> measures) = 0;
    virtual Reply window(std::string_view, std::string_view) {
        return {"This tool needs the window", true};
    }
};

[[nodiscard]] std::string_view toolDefinitions();
[[nodiscard]] std::string_view instructions();
[[nodiscard]] std::string contextHeader(const Host& host);
[[nodiscard]] std::string songSummary(const core::Song& song);
[[nodiscard]] Reply stepHelp(std::string_view section);
[[nodiscard]] Reply callTool(Host& host, std::string_view name, std::string_view arguments);
} // namespace ghostnote::chat
