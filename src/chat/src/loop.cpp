// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/chat/loop.hpp>
#include <ghostnote/chat/tools.hpp>

#include "json.hpp"

#include <algorithm>
#include <charconv>
#include <format>
#include <utility>

namespace ghostnote::chat {
namespace {
using json::member;
using json::quote;
using json::text;
constexpr std::size_t kMaxCalls = 16;

std::string message(std::string_view role, std::string_view content) {
    return R"({"role":)" + quote(role) + R"(,"content":)" + quote(content) + "}";
}

// Translate the single tool table once, keeping the order and schemas intact.
const std::string& functions() {
    static const std::string tools = [] {
        const auto definitions = json::parse(toolDefinitions());
        auto it = yyjson_arr_iter_with(yyjson_doc_get_root(definitions.get()));
        std::string result = "[";
        while (auto* tool = yyjson_arr_iter_next(&it)) {
            if (result.size() > 1) {
                result += ',';
            }
            result += R"({"type":"function","function":{"name":)" +
                      quote(text(member(tool, "name"))) + R"(,"description":)" +
                      quote(text(member(tool, "description"))) + R"(,"parameters":)" +
                      json::write(member(tool, "inputSchema")) + "}}";
        }
        return result + "]";
    }();
    return tools;
}

std::string assistant(std::string_view answer, const std::vector<LoopCall>& calls) {
    auto result = message("assistant", answer);
    if (!calls.empty()) {
        result.pop_back();
        result += R"(,"tool_calls":[)";
        for (const auto& call : calls) {
            if (&call != &calls.front()) {
                result += ',';
            }
            result += R"({"type":"function","id":)" + quote(call.id) + R"(,"function":{"name":)" +
                      quote(call.name) + R"(,"arguments":)" + quote(call.arguments) + "}}";
        }
        result += "]}";
    }
    return result;
}

bool validCalls(const std::vector<LoopCall>& calls) {
    const auto definitions = json::parse(toolDefinitions());
    for (const auto& call : calls) {
        const auto args = json::parse(call.arguments);
        if (call.id.empty() || !args || !yyjson_is_obj(yyjson_doc_get_root(args.get())) ||
            std::ranges::count(calls, call.id, &LoopCall::id) != 1) {
            return false;
        }
        bool known = false;
        auto it = yyjson_arr_iter_with(yyjson_doc_get_root(definitions.get()));
        while (auto* tool = yyjson_arr_iter_next(&it)) {
            if (call.name == text(member(tool, "name"))) {
                known = true;
                break;
            }
        }
        if (!known) {
            return false;
        }
    }
    return true;
}
} // namespace

bool allowedChatAddress(std::string_view address) {
    const bool secure = address.starts_with("https://");
    if ((!secure && !address.starts_with("http://")) ||
        address.find_first_of("\\#") != std::string_view::npos ||
        std::ranges::any_of(address, [](char c) { return c <= ' ' || c == '\x7f'; })) {
        return false;
    }
    address.remove_prefix(secure ? 8 : 7);
    auto host = address.substr(0, address.find_first_of("/?"));
    if (host.empty() || host.find_first_of("@%") != std::string_view::npos) {
        return false;
    }
    const auto colon = host.starts_with('[') ? host.find(':', host.find(']')) : host.find(':');
    if (colon != std::string_view::npos) {
        unsigned port = 0;
        const auto* end = host.data() + host.size();
        const auto [last, ec] = std::from_chars(host.data() + colon + 1, end, port);
        if (ec != std::errc{} || last != end || port == 0 || port > 65535) {
            return false;
        }
        host = host.substr(0, colon);
    }
    if (host.empty() || (host.starts_with('[') && !host.ends_with(']'))) {
        return false;
    }
    return secure || host == "localhost" || host == "127.0.0.1" || host == "[::1]";
}

Loop::Loop(LoopOptions options) : options_(std::move(options)) {
    prefix_ = R"({"model":)" + quote(options_.model) + R"(,"stream":true,"tools":)" + functions() +
              R"(,"messages":[)" + message("system", instructions());
    if (!options_.playerInstructions.empty()) {
        prefix_ += ',' + message("system", options_.playerInstructions);
    }
}

void Loop::cancel() {
    if (state_ != State::idle) {
        turns_.pop_back();
    }
    state_ = State::idle;
    calls_.clear();
    replies_ = {};
    images_.clear();
    line_.clear();
    answer_.clear();
}

LoopUpdate Loop::fail(std::string_view reason) {
    LoopUpdate update;
    update.error = reason;
    cancel();
    return update;
}

LoopUpdate Loop::start(std::string_view context, std::string_view prompt) {
    cancel();
    if (!allowedChatAddress(options_.address)) {
        return fail("Use HTTPS or a server on this machine");
    }
    if (options_.model.empty() || options_.contextTokens == 0) {
        return fail("Choose a model and its context size");
    }
    count_ = 0;
    turns_.emplace_back();
    state_ = State::streaming;
    // Keep file contents quoted and in the user block, outside instructions.
    const auto content = context.empty()
                             ? std::string(prompt)
                             : "Song data: " + quote(context) + "\n" + std::string(prompt);
    turns_.back().push_back({message("user", content), {}});
    return request();
}

LoopUpdate Loop::request() {
    // Providers use different tokenizers. Estimate three UTF-8 bytes per token
    // including the JSON envelope, reserving one eighth for the answer.
    const auto tokens = std::min<std::size_t>(options_.contextTokens, 1024 * 1024);
    const auto budget = (tokens - tokens / 8) * 3;
    std::size_t size = prefix_.size() + 2;
    for (const auto& turn : turns_) {
        for (const auto& item : turn) {
            size += 1 + item.json.size();
        }
    }
    // Never lose a result that has not been sent yet. Compact old replies
    // before evicting whole turns, preserving every call/result pair.
    for (auto& turn : turns_) {
        if (size <= budget) {
            break;
        }
        for (auto& item : turn) {
            if (&item != &turns_.back().back() && size > budget && !item.shortened.empty()) {
                size -= item.json.size() - item.shortened.size();
                item.json = std::exchange(item.shortened, std::string{});
            }
        }
    }
    while (size > budget && turns_.size() > 1) {
        for (const auto& item : turns_.front()) {
            size -= 1 + item.json.size();
        }
        turns_.pop_front();
    }
    if (size > budget) {
        return fail("The request exceeds the context window");
    }

    LoopUpdate update;
    update.request.reserve(size);
    update.request += prefix_;
    for (const auto& turn : turns_) {
        for (const auto& item : turn) {
            update.request += ',';
            update.request += item.json;
        }
    }
    update.request += "]}";
    state_ = State::streaming;
    calls_.clear();
    next_ = 0;
    streamBytes_ = 0;
    reason_.clear();
    line_.clear();
    answer_.clear();
    promptTokens_ = completionTokens_ = 0;
    return update;
}

std::string_view Loop::delta(std::string_view data, LoopUpdate& update) {
    const auto doc = json::parse(data);
    auto* root = yyjson_doc_get_root(doc.get());
    auto* choices = member(root, "choices");
    if (member(root, "error") || !yyjson_is_arr(choices)) {
        return "Invalid completion or server error";
    }
    auto* usage = member(root, "usage");
    if (yyjson_is_obj(usage)) {
        promptTokens_ = yyjson_get_uint(member(usage, "prompt_tokens"));
        completionTokens_ = yyjson_get_uint(member(usage, "completion_tokens"));
    }
    if (yyjson_arr_size(choices) == 0) {
        return {}; // Final usage chunk or provider metadata.
    }
    auto* choice = yyjson_arr_get_first(choices);
    auto* change = member(choice, "delta");
    if (!reason_.empty() || yyjson_arr_size(choices) != 1 || !yyjson_is_obj(change) ||
        yyjson_get_uint(member(choice, "index")) != 0) {
        return "Unexpected completion choice";
    }
    const auto content = text(member(change, "content"));
    const auto refusal = text(member(change, "refusal"));
    update.text += content;
    update.text += refusal;
    answer_ += content;
    answer_ += refusal;
    auto* fragments = member(change, "tool_calls");
    if (fragments && !yyjson_is_null(fragments) && !yyjson_is_arr(fragments)) {
        return "Invalid tool calls";
    }
    auto it = yyjson_arr_iter_with(fragments);
    while (auto* fragment = yyjson_arr_iter_next(&it)) {
        auto* index = member(fragment, "index");
        if (!yyjson_is_uint(index)) {
            return "Missing tool call index";
        }
        const auto i = yyjson_get_uint(index);
        if (i >= kMaxCalls - count_) {
            return "A turn can make at most 16 tool calls";
        }
        if (i >= calls_.size()) {
            calls_.resize(static_cast<std::size_t>(i + 1));
        }
        auto& call = calls_[static_cast<std::size_t>(i)];
        auto* function = member(fragment, "function");
        const auto type = text(member(fragment, "type"));
        const auto id = text(member(fragment, "id"));
        const auto name = text(member(function, "name"));
        auto* arguments = member(function, "arguments");
        if ((!type.empty() && type != "function") ||
            (!id.empty() && !call.id.empty() && call.id != id) ||
            (!name.empty() && !call.name.empty() && call.name != name) ||
            (arguments && !yyjson_is_str(arguments))) {
            return "Invalid tool call fragment";
        }
        if (!id.empty()) {
            call.id = id;
        }
        if (!name.empty()) {
            call.name = name;
        }
        call.arguments += text(arguments);
    }
    reason_ = text(member(choice, "finish_reason"));
    if (!reason_.empty() && reason_ != "stop" && reason_ != "tool_calls") {
        return "The server cut the answer short";
    }
    return {};
}

LoopUpdate Loop::feed(std::string_view bytes) {
    LoopUpdate update;
    while (state_ == State::streaming && !bytes.empty()) {
        const auto newline = bytes.find('\n');
        const auto piece = bytes.substr(0, newline);
        if (piece.size() > json::kMaxBytes - line_.size() ||
            piece.size() > 8 * json::kMaxBytes - streamBytes_) {
            return fail("Completion stream too large");
        }
        streamBytes_ += piece.size();
        line_ += piece;
        if (newline == std::string_view::npos) {
            break;
        }
        bytes.remove_prefix(newline + 1);
        std::string_view line(line_);
        if (line.ends_with('\r')) {
            line.remove_suffix(1);
        }
        if (line.starts_with("data:")) {
            line.remove_prefix(5);
            if (line.starts_with(' ')) {
                line.remove_prefix(1);
            }
            if (line == "[DONE]") {
                auto result = complete();
                result.text = std::move(update.text);
                return result;
            }
            if (auto error = delta(line, update); !error.empty()) {
                return fail(error);
            }
        }
        line_.clear();
    }
    return update;
}

LoopUpdate Loop::finish() {
    if (state_ != State::streaming) {
        return {};
    }
    auto update = feed("\n");
    if (state_ != State::streaming) {
        return update;
    }
    auto result = complete();
    result.text = std::move(update.text);
    return result;
}

LoopUpdate Loop::complete() {
    if ((calls_.empty() && reason_ != "stop") ||
        (!calls_.empty() && (reason_ != "tool_calls" || !validCalls(calls_)))) {
        return fail("Incomplete answer or invalid tool call");
    }
    turns_.back().push_back({assistant(answer_, calls_), {}});
    LoopUpdate update;
    update.promptTokens = promptTokens_;
    update.completionTokens = completionTokens_;
    if (calls_.empty()) {
        state_ = State::idle;
        update.done = true;
    } else {
        count_ += calls_.size();
        state_ = State::waiting;
        update.call = calls_.front();
    }
    return update;
}

LoopUpdate Loop::reply(std::string_view value, bool isError, std::string_view pngBase64) {
    if (state_ != State::waiting) {
        return {};
    }
    const auto& call = calls_[next_];
    const auto header = R"({"role":"tool","tool_call_id":)" + quote(call.id) + R"(,"content":)";
    if (next_ != 0) {
        replies_.json += ',';
        replies_.shortened += ',';
    }
    replies_.json +=
        header + (isError ? quote("Error: " + std::string(value)) : quote(value)) + "}";
    if (!isError && !pngBase64.empty()) {
        // Tool messages take text. Put all images after all the results.
        images_ += R"(,{"role":"user","content":[{"type":"image_url","image_url":{"url":)" +
                   quote("data:image/png;base64," + std::string(pngBase64)) + "}}]}";
    }
    replies_.shortened += header +
                          quote(std::format("{}{} ({} bytes)", isError ? "Error: " : "", call.name,
                                            value.size() + pngBase64.size())) +
                          "}";
    if (++next_ < calls_.size()) {
        LoopUpdate update;
        update.call = calls_[next_];
        return update;
    }
    replies_.json += images_;
    images_.clear();
    if (replies_.shortened.size() >= replies_.json.size()) {
        replies_.shortened.clear();
    }
    turns_.back().push_back(std::exchange(replies_, Message{}));
    return request();
}

} // namespace ghostnote::chat
