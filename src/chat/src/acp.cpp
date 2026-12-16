// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/chat/acp.hpp>

#include "json.hpp"

#include <algorithm>
#include <format>
#include <set>
#include <utility>

namespace ghostnote::chat {
namespace {
using json::member;
using json::quote;
using json::text;
using json::write;
using namespace std::string_literals;

AcpBatch send(std::string line) {
    AcpBatch batch;
    batch.lines.push_back(std::move(line));
    return batch;
}

AcpBatch show(std::string_view kind, std::string_view message = {}, std::string_view id = {},
              yyjson_val* details = nullptr) {
    AcpBatch batch;
    batch.events.push_back({std::string(kind), std::string(message), std::string(id),
                            details ? write(details) : std::string{}});
    return batch;
}

std::string decision(std::string_view id, std::string_view option = {}) {
    const auto outcome =
        option.empty() ? R"({"outcome":"cancelled"})"s
                       : std::format(R"({{"outcome":"selected","optionId":{}}})", quote(option));
    return std::format(R"({{"jsonrpc":"2.0","id":{},"result":{{"outcome":{}}}}})", id, outcome);
}

AcpBatch update(yyjson_val* data) {
    auto kind = text(member(data, "sessionUpdate"));
    if (kind == "agent_message_chunk" || kind == "agent_thought_chunk") {
        auto* content = member(data, "content");
        if (text(member(content, "type")) == "text") {
            return show(kind == "agent_message_chunk" ? "message" : "thought",
                        text(member(content, "text")));
        }
    } else if (kind == "tool_call" || kind == "tool_call_update") {
        return show("tool", text(member(data, "title")), text(member(data, "toolCallId")), data);
    } else if (kind == "plan") {
        return show("plan", {}, {}, data);
    } else if (kind == "usage_update") {
        return show("usage", {}, {}, data);
    } else if (kind == "config_option_update") {
        return show("options", {}, {}, member(data, "configOptions"));
    }
    return {};
}
} // namespace

struct AcpClient::Message {
    yyjson_val* id;
    yyjson_val* params;
    yyjson_val* result;
    yyjson_val* error;
};

AcpClient::AcpClient(AcpConfig config) : config_(std::move(config)) {}

AcpBatch AcpClient::request(Phase phase, std::string_view method, std::string params) {
    phase_ = phase;
    return send(std::format(R"({{"jsonrpc":"2.0","id":{},"method":"{}","params":{}}})", ++id_,
                            method, params));
}

AcpBatch AcpClient::start() {
    if (phase_ != Phase::Initial) {
        return {};
    }
    return request(Phase::Initialize, "initialize",
                   R"({"protocolVersion":1,"clientCapabilities":{}})");
}

AcpBatch AcpClient::open() {
    const auto resume =
        config_.resume.empty() ? std::string{} : R"("sessionId":)" + quote(config_.resume) + ",";
    return request(
        Phase::Open, openMethod_,
        std::format(
            R"({{{}"cwd":{},"mcpServers":[{{"name":"ghostnote","command":{},"args":["mcp"],)"
            R"("env":[{{"name":"GHOSTNOTE_MCP_SOCKET","value":{}}},{{"name":"GHOSTNOTE_MCP_TOKEN","value":{}}}]}}]}})",
            resume, quote(config_.cwd), quote(config_.relay), quote(config_.socket),
            quote(config_.token)));
}

AcpBatch AcpClient::prompt(std::string_view context, std::string_view words) {
    if (phase_ != Phase::Ready) {
        return {};
    }
    return request(
        Phase::Prompt, "session/prompt",
        std::format(
            R"({{"sessionId":{},"prompt":[{{"type":"text","text":{}}},{{"type":"text","text":{}}}]}})",
            quote(session_), quote(context), quote(words)));
}

AcpBatch AcpClient::setOption(std::string_view configId, std::string_view value) {
    if (phase_ != Phase::Ready) {
        return {};
    }
    return request(Phase::Option, "session/set_config_option",
                   std::format(R"({{"sessionId":{},"configId":{},"value":{}}})", quote(session_),
                               quote(configId), quote(value)));
}

AcpBatch AcpClient::answer(std::string_view id, bool allowOnce) {
    auto it = std::ranges::find(pending_, id, &Permission::id);
    if (it == pending_.end()) {
        return {};
    }
    auto batch = send(decision(it->id, allowOnce ? it->allow : it->deny));
    pending_.erase(it);
    return batch;
}

AcpBatch AcpClient::drain() {
    AcpBatch batch;
    for (const auto& pending : pending_) {
        batch.lines.push_back(decision(pending.id));
    }
    pending_.clear();
    return batch;
}

AcpBatch AcpClient::cancel() {
    if (phase_ != Phase::Prompt) {
        return {};
    }
    phase_ = Phase::Cancelling;
    auto batch = drain();
    batch.lines.push_back(
        std::format(R"({{"jsonrpc":"2.0","method":"session/cancel","params":{{"sessionId":{}}}}})",
                    quote(session_)));
    return batch;
}

AcpBatch AcpClient::finish(std::string_view kind, std::string_view message) {
    phase_ = Phase::End;
    auto batch = drain();
    batch.events.push_back({std::string(kind), std::string(message), {}, {}});
    return batch;
}

AcpBatch AcpClient::permission(const Message& message) {
    Permission ask{write(message.id), {}, {}};
    if (phase_ != Phase::Prompt || text(member(message.params, "sessionId")) != session_ ||
        ask.id.size() > 1024 || pending_.size() >= 64) {
        return send(decision(ask.id));
    }
    if (std::ranges::find(pending_, ask.id, &Permission::id) != pending_.end()) {
        return finish("error", "Duplicate permission request");
    }
    auto* options = member(message.params, "options");
    if (yyjson_arr_size(options) > 32) {
        return send(decision(ask.id));
    }
    std::set<std::string_view> ids;
    auto it = yyjson_arr_iter_with(options);
    while (auto* option = yyjson_arr_iter_next(&it)) {
        const auto id = text(member(option, "optionId"));
        const auto kind = text(member(option, "kind"));
        if (id.empty() || id.size() > 1024 || !ids.insert(id).second) {
            return send(decision(ask.id));
        }
        if (kind == "allow_once") {
            ask.allow = id;
        } else if (kind == "reject_once") {
            ask.deny = id;
        }
    }
    auto* tool = member(message.params, "toolCall");
    if (ask.allow.empty() || !yyjson_is_obj(tool)) {
        return send(decision(ask.id, ask.deny));
    }
    auto name = text(member(tool, "name"));
    if (!name.empty() && std::ranges::find(config_.ownTools, name) != config_.ownTools.end()) {
        return send(decision(ask.id, ask.allow));
    }
    pending_.push_back(std::move(ask));
    return show("permission", text(member(tool, "title")), pending_.back().id, tool);
}

AcpBatch AcpClient::response(const Message& message) {
    if (!yyjson_is_uint(message.id) || yyjson_get_uint(message.id) != id_ ||
        phase_ == Phase::Ready) {
        return {};
    }
    auto* result = message.result;
    if (message.error) {
        if (yyjson_get_int(member(message.error, "code")) == -32000) {
            if (phase_ == Phase::Open && !auth_.empty()) {
                auto method = std::exchange(auth_, {});
                return request(Phase::Authenticate, "authenticate",
                               std::format(R"({{"methodId":{}}})", quote(method)));
            }
            return finish("login", config_.loginHint);
        }
        return finish("error", text(member(message.error, "message")));
    }
    if (!yyjson_is_obj(result)) {
        return finish("error", "Expected an ACP result");
    }
    if (phase_ == Phase::Initialize) {
        if (yyjson_get_uint(member(result, "protocolVersion")) != 1) {
            return finish("error", "Expected ACP version 1");
        }
        auto methods = yyjson_arr_iter_with(member(result, "authMethods"));
        while (auto* method = yyjson_arr_iter_next(&methods)) {
            auto* type = member(method, "type");
            if (!type || text(type) == "agent") {
                auth_ = text(member(method, "id"));
                if (!auth_.empty()) {
                    break;
                }
            }
        }
        auto* caps = member(result, "agentCapabilities");
        if (config_.resume.empty()) {
            openMethod_ = "session/new";
        } else if (yyjson_is_obj(member(member(caps, "sessionCapabilities"), "resume"))) {
            openMethod_ = "session/resume";
        } else if (yyjson_get_bool(member(caps, "loadSession"))) {
            openMethod_ = "session/load";
        } else {
            return finish("readOnly", "This session cannot be resumed");
        }
        return open();
    }
    if (phase_ == Phase::Authenticate) {
        return open();
    }
    if (phase_ == Phase::Open) {
        session_ = config_.resume.empty() ? text(member(result, "sessionId"))
                                          : std::string_view(config_.resume);
        if (session_.empty()) {
            return finish("error", "Missing session id");
        }
        phase_ = Phase::Ready;
        return show("ready", {}, session_, member(result, "configOptions"));
    }
    if (phase_ == Phase::Option) {
        phase_ = Phase::Ready;
        return show("options", {}, {}, member(result, "configOptions"));
    }
    const auto reason = text(member(result, "stopReason"));
    if (reason.empty()) {
        return finish("error", "Missing stop reason");
    }
    auto batch = show("done", reason, {}, member(result, "usage"));
    batch.lines = drain().lines;
    phase_ = Phase::Ready;
    return batch;
}

AcpBatch AcpClient::receive(std::string_view line) {
    if (phase_ == Phase::Initial || phase_ == Phase::End) {
        return {};
    }
    auto doc = json::parse(line);
    auto* root = yyjson_doc_get_root(doc.get());
    if (text(member(root, "jsonrpc")) != "2.0") {
        return finish("error", "Invalid or oversized ACP message");
    }
    Message message{member(root, "id"), member(root, "params"), member(root, "result"),
                    member(root, "error")};
    auto* method = member(root, "method");
    if (!method) {
        return response(message);
    }
    if (message.id) {
        if (!yyjson_is_int(message.id) && !yyjson_is_str(message.id)) {
            return finish("error", "Invalid request id");
        }
        if (text(method) == "session/request_permission") {
            return permission(message);
        }
        return send(std::format(
            R"({{"jsonrpc":"2.0","id":{},"error":{{"code":-32601,"message":"Method not found"}}}})",
            write(message.id)));
    }
    // A load replays messages already held in the local log. Only surface
    // fresh updates from the session currently open.
    if (text(method) == "session/update" && !session_.empty() && phase_ != Phase::Cancelling &&
        text(member(message.params, "sessionId")) == session_) {
        return update(member(message.params, "update"));
    }
    return {};
}
} // namespace ghostnote::chat
