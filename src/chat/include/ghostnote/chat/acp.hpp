// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace ghostnote::chat {

struct AcpConfig {
    std::string cwd;   ///< An empty directory chosen by the host.
    std::string relay; ///< Absolute path to ghostnote-cli.
    std::string socket;
    std::string token;
    std::string resume; ///< Empty for a new conversation.
    std::string loginHint;
    /// Exact, adapter-specific names of the local MCP tools. No title matching.
    std::vector<std::string> ownTools;
};

/// The optional details field is JSON (a tool call, plan, options or usage).
/// A permission id is opaque, returned unchanged to answer().
struct AcpEvent {
    std::string kind;
    std::string text;
    std::string id;
    std::string details;
};

struct AcpBatch {
    /// Write each line to the child with a newline. Never log these: the
    /// session setup carries the relay token.
    std::vector<std::string> lines;
    std::vector<AcpEvent> events;
};

/// ACP v1, one session per process (ADR-0452). No I/O. Wait for "ready"
/// before prompting and for "done" before the next turn. "error", "login"
/// and "readOnly" end this client. No musical state is held between calls.
class AcpClient {
public:
    explicit AcpClient(AcpConfig config);
    [[nodiscard]] AcpBatch start();
    [[nodiscard]] AcpBatch receive(std::string_view line);
    [[nodiscard]] AcpBatch prompt(std::string_view context, std::string_view words);
    [[nodiscard]] AcpBatch setOption(std::string_view configId, std::string_view value);
    [[nodiscard]] AcpBatch answer(std::string_view id, bool allowOnce);
    [[nodiscard]] AcpBatch cancel();

private:
    enum class Phase {
        Initial,
        Initialize,
        Authenticate,
        Open,
        Ready,
        Option,
        Prompt,
        Cancelling,
        End
    };
    struct Permission {
        std::string id;
        std::string allow;
        std::string deny;
    };

    struct Message;
    AcpBatch permission(const Message& message);
    AcpBatch response(const Message& message);
    AcpBatch request(Phase phase, std::string_view method, std::string params);
    AcpBatch open();
    AcpBatch finish(std::string_view kind, std::string_view message);
    AcpBatch drain();

    AcpConfig config_;
    Phase phase_ = Phase::Initial;
    std::uint64_t id_ = 0;
    std::string session_;
    std::string openMethod_;
    std::string auth_;
    std::vector<Permission> pending_;
};
} // namespace ghostnote::chat
