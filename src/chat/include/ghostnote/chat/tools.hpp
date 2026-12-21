// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <ghostnote/steps/edit_steps.hpp>
#include <ghostnote/steps/song_changes.hpp>

#include <cstddef>
#include <expected>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace ghostnote::chat {
enum class Kind { Read, Window, Change, Files };

struct ToolRequest {
    Kind kind;
    std::string_view name;
    std::string_view arguments;
    std::vector<std::string> paths{};
    std::string action{};
    std::span<const std::string> steps{};
};

struct Reply {
    std::string text;
    bool error = false;
    std::string pngBase64{};
};

/// One synchronous call on the owner's thread. Views in a ToolRequest live
/// only until allow returns. A deferred caller must retain the PreparedCall.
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

/// A validated, classified tool call ready to authorize and execute without
/// retaining a JSON tree or parsing its arguments again.
class PreparedCall {
public:
    PreparedCall(const PreparedCall&) = delete;
    PreparedCall& operator=(const PreparedCall&) = delete;
    PreparedCall(PreparedCall&& other) noexcept;
    PreparedCall& operator=(PreparedCall&& other) noexcept;
    ~PreparedCall() = default;

    [[nodiscard]] Kind kind() const noexcept { return request_.kind; }
    [[nodiscard]] std::string_view name() const noexcept { return request_.name; }
    [[nodiscard]] std::string_view arguments() const noexcept { return arguments_; }
    [[nodiscard]] std::span<const std::string> editSteps() const noexcept { return steps_; }
    [[nodiscard]] const ToolRequest& request() const noexcept { return request_; }
    [[nodiscard]] std::size_t retainedBytes() const noexcept;
    /// Run the prepared call on host without calling host.allow() again.
    [[nodiscard]] Reply execute(Host& host) const;

private:
    struct RangeArgs {
        std::optional<std::size_t> first;
        std::optional<std::size_t> last;
        std::vector<std::size_t> tracks;
        std::size_t from = 0;
        std::string notes;
        std::string technique;
        std::string section;
        bool sections = false;
        bool issues = false;
    };
    struct EditArgs {
        // 1-based step index and requested measure count for growth checks against the live song.
        std::vector<std::pair<std::size_t, std::size_t>> growthCounts;
        bool usesSources = false;
    };
    struct HelpArgs {
        std::string section;
    };
    using Payload = std::variant<std::monostate, RangeArgs, EditArgs, HelpArgs>;

    PreparedCall(ToolRequest request, std::string arguments, std::vector<std::string> steps,
                 Payload payload, std::size_t limit, bool asJson) noexcept;
    void syncViews() noexcept;

    std::string arguments_;
    std::vector<std::string> steps_;
    ToolRequest request_;
    Payload payload_;
    std::size_t limit_ = 0;
    bool asJson_ = false;

    friend std::expected<PreparedCall, Reply> prepareTool(std::string_view name,
                                                          std::string arguments);
};

[[nodiscard]] std::string_view toolDefinitions();
[[nodiscard]] std::string_view instructions();
[[nodiscard]] std::string contextHeader(const Host& host);
[[nodiscard]] std::string songSummary(const core::Song& song);
[[nodiscard]] Reply stepHelp(std::string_view section);
[[nodiscard]] std::expected<PreparedCall, Reply> prepareTool(std::string_view name,
                                                             std::string arguments);
[[nodiscard]] Reply callTool(Host& host, std::string_view name, std::string_view arguments);
} // namespace ghostnote::chat
