// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ghostnote::chat {

/// Check the destination before sending anything. The transport must disable
/// redirects and never send a local request through a proxy.
[[nodiscard]] bool allowedChatAddress(std::string_view address);

struct LoopOptions {
    std::string address;
    std::string model;
    std::size_t contextTokens;
    std::string playerInstructions;
};

struct LoopCall {
    std::string id;
    std::string name;
    std::string arguments;
};

struct LoopUpdate {
    std::string text;               ///< Append this fragment to the answer.
    std::string request;            ///< POST this body to the configured endpoint.
    std::optional<LoopCall> call;   ///< Ask the host, then pass its result to reply().
    std::string error;              ///< The turn failed.
    bool done = false;              ///< The turn succeeded.
    std::uint64_t promptTokens = 0; ///< Usage of this response, where reported.
    std::uint64_t completionTokens = 0;
};

/// One conversation on one endpoint (ADR-0452). No key, transport or song.
/// Deliver bytes from the current request only, through the end of the stream.
/// A returned call waits for the host's ordinary permission and tool handling.
/// On transport failure or Stop, abort the request and cancel the turn.
class Loop {
public:
    explicit Loop(LoopOptions options);
    [[nodiscard]] LoopUpdate start(std::string_view context, std::string_view message);
    [[nodiscard]] LoopUpdate feed(std::string_view bytes);
    [[nodiscard]] LoopUpdate finish();
    [[nodiscard]] LoopUpdate reply(std::string_view text, bool isError = false,
                                   std::string_view pngBase64 = {});
    void cancel();

private:
    enum class State { idle, streaming, waiting };
    struct Message {
        std::string json;
        std::string shortened;
    };
    using Turn = std::vector<Message>;

    LoopUpdate fail(std::string_view reason);
    LoopUpdate request();
    LoopUpdate complete();
    std::string_view delta(std::string_view data, LoopUpdate& update);

    LoopOptions options_;
    std::string prefix_;
    std::deque<Turn> turns_;
    State state_ = State::idle;
    std::size_t count_ = 0;
    std::size_t streamBytes_ = 0;
    std::string line_;
    std::string answer_;
    std::string reason_;
    std::vector<LoopCall> calls_;
    std::size_t next_ = 0;
    Message replies_;
    std::string images_;
    std::uint64_t promptTokens_ = 0;
    std::uint64_t completionTokens_ = 0;
};

} // namespace ghostnote::chat
