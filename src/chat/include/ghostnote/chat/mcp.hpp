// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <ghostnote/chat/tools.hpp>

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace ghostnote::chat {

/// One connection. The host outlives the server. If the host denies a call,
/// Ask may return true to defer it. Retain the opaque id and call answer()
/// later. The request's views expire when Ask returns.
class McpServer {
public:
    using Ask = std::function<bool(std::string_view id, const ToolRequest& request)>;
    explicit McpServer(Host& host, Ask ask = {});

    /// One JSON-RPC line without a newline. Empty for a notification or a
    /// request waiting for permission.
    [[nodiscard]] std::string receive(std::string_view line);
    [[nodiscard]] bool pending(std::string_view id) const;
    [[nodiscard]] std::string answer(std::string_view id, bool allowOnce);

private:
    struct Call {
        std::string token;
        std::string id;
        std::string name;
        std::string arguments;
        bool modern;
    };
    Host& host_;
    Ask ask_;
    bool initialized_ = false;
    std::uint64_t next_ = 0;
    std::vector<Call> pending_;
};
} // namespace ghostnote::chat
