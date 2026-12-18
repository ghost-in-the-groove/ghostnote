// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/chat/mcp.hpp>
#include <ghostnote/core/version.hpp>

#include "json.hpp"

#include <algorithm>
#include <exception>
#include <format>
#include <utility>

namespace ghostnote::chat {
namespace {
using json::member;
using json::quote;
using json::text;
using json::write;
using namespace std::string_view_literals;

constexpr auto kModern = "2026-07-28"sv;
constexpr auto kLegacy = "2025-11-25"sv;
constexpr auto kSteps = "ghostnote://steps"sv;
constexpr auto kSection = "ghostnote://steps/"sv;

std::string versions() {
    return std::format(R"(["{}","{}"])", kModern, kLegacy);
}

bool validId(yyjson_val* id) {
    return yyjson_is_str(id) || yyjson_is_int(id);
}

struct Request {
    std::string id;
    bool modern = false;

    std::string error(int code, std::string_view message, std::string_view data = {}) const {
        return std::format(R"({{"jsonrpc":"2.0","id":{},"error":{{"code":{},"message":{}{}}}}})",
                           id, code, quote(message), data);
    }

    std::string result(std::string_view fields = {}, bool cacheable = false) const {
        std::string response = std::format(R"({{"jsonrpc":"2.0","id":{},"result":{{)", id);
        if (modern) {
            response += R"("resultType":"complete")";
            if (!fields.empty()) {
                response += ',';
            }
        }
        response += fields;
        if (modern && cacheable) {
            response += R"(,"ttlMs":300000,"cacheScope":"public")";
        }
        return response + "}}";
    }

    std::string unsupported(std::string_view version) const {
        return error(-32022, "Unsupported protocol version",
                     std::format(R"(,"data":{{"supported":{},"requested":{}}})", versions(),
                                 quote(version)));
    }

    std::string info() const {
        const auto server =
            std::format(R"({{"name":"ghostnote","version":{}}})", quote(core::version()));
        const auto prefix =
            modern
                ? std::format(
                      R"("supportedVersions":{},"_meta":{{"io.modelcontextprotocol/serverInfo":{}}})",
                      versions(), server)
                : std::format(R"("protocolVersion":"{}","serverInfo":{})", kLegacy, server);
        return result(prefix + R"(,"capabilities":{"tools":{},"resources":{}},"instructions":)" +
                          quote(instructions()),
                      true);
    }

    std::string tool(const Reply& reply) const {
        auto body = std::format(R"("content":[{{"type":"text","text":{}}})", quote(reply.text));
        if (!reply.pngBase64.empty()) {
            body += std::format(R"(,{{"type":"image","mimeType":"image/png","data":{}}})",
                                quote(reply.pngBase64));
        }
        return result(body + std::format(R"(],"isError":{})", reply.error));
    }

    std::string read(std::string_view uri) const {
        std::string body;
        if (uri == kSteps) {
            for (const auto& section : steps::stepSections()) {
                body += std::format("{} {}\n", section.name, section.about);
            }
        } else if (uri.starts_with(kSection) && uri.size() > kSection.size()) {
            auto help = stepHelp(uri.substr(kSection.size()));
            if (!help.error) {
                body = std::move(help.text);
            }
        }
        if (body.empty()) {
            return error(-32002, "Resource not found");
        }
        return result(std::format(R"("contents":[{{"uri":{},"mimeType":"text/plain","text":{}}}])",
                                  quote(uri), quote(body)),
                      true);
    }
};

// Forward one call only. The first run stops at allow if the player needs
// to decide. A retry executes exactly the recorded tool and arguments.
class Gate final : public Host {
public:
    Gate(Host& host, const McpServer::Ask* ask, std::string_view token)
        : host_(host), ask_(ask), token_(token) {}
    const core::Song& song() const override { return host_.song(); }
    steps::StepState stepState() const override { return host_.stepState(); }
    std::vector<core::Song> sources() const override { return host_.sources(); }
    std::string undoName() const override { return host_.undoName(); }
    std::string selection() const override { return host_.selection(); }
    std::string viewName() const override { return host_.viewName(); }
    bool allow(const ToolRequest& request) const override {
        if (!ask_ || host_.allow(request)) {
            return true;
        }
        waiting_ = !token_.empty() && (*ask_)(token_, request);
        return false;
    }
    void apply(std::unique_ptr<core::Command> change,
               std::span<const steps::MeasureSpan> measures) override {
        host_.apply(std::move(change), measures);
    }
    Reply window(std::string_view name, std::string_view args) override {
        return host_.window(name, args);
    }
    bool waiting() const { return waiting_; }

private:
    Host& host_;
    const McpServer::Ask* ask_;
    std::string_view token_;
    mutable bool waiting_ = false;
};

Reply invoke(Host& host, std::string_view name, std::string_view args) {
    try {
        return callTool(host, name, args);
    } catch (const std::exception& error) {
        return {error.what(), true};
    }
}
} // namespace

McpServer::McpServer(Host& host, Ask ask) : host_(host), ask_(std::move(ask)) {}

bool McpServer::pending(std::string_view id) const {
    return std::ranges::find(pending_, id, &Call::token) != pending_.end();
}

std::string McpServer::answer(std::string_view id, bool allowOnce) {
    auto it = std::ranges::find(pending_, id, &Call::token);
    if (it == pending_.end()) {
        return {};
    }
    auto call = std::move(*it);
    pending_.erase(it);
    Request request{std::move(call.id), call.modern};
    if (!allowOnce) {
        return request.tool({"Permission denied", true});
    }
    Gate approved(host_, nullptr, {});
    return request.tool(invoke(approved, call.name, call.arguments));
}

std::string McpServer::receive(std::string_view line) {
    auto doc = json::parse(line);
    if (!doc) {
        return Request{"null"}.error(-32700, "Invalid or oversized JSON");
    }
    auto* root = yyjson_doc_get_root(doc.get());
    auto* id = member(root, "id");
    auto* params = member(root, "params");
    const auto method = text(member(root, "method"));
    if (text(member(root, "jsonrpc")) != "2.0" || method.empty() || (id && !validId(id))) {
        return Request{"null"}.error(-32600, "Invalid request");
    }
    if (!id) {
        if (method == "notifications/cancelled") {
            if (auto* target = member(params, "requestId"); validId(target)) {
                const auto key = write(target);
                std::erase_if(pending_, [&](const Call& call) { return call.id == key; });
            }
        }
        return {};
    }
    Request request{write(id)};
    if (std::ranges::find(pending_, request.id, &Call::id) != pending_.end()) {
        return request.error(-32600, "Request already pending");
    }
    if (params && !yyjson_is_obj(params)) {
        return request.error(-32602, "Expected object parameters");
    }
    auto* meta = member(params, "_meta");
    auto* version = member(meta, "io.modelcontextprotocol/protocolVersion");
    auto* capabilities = member(meta, "io.modelcontextprotocol/clientCapabilities");
    if (version || capabilities || method == "server/discover") {
        if (version && text(version) != kModern) {
            return request.unsupported(text(version));
        }
        if (!version || !yyjson_is_obj(capabilities)) {
            return request.error(-32602,
                                 "Expected protocol version and client capabilities in _meta");
        }
        request.modern = true;
        if (method == "server/discover") {
            return request.info();
        }
    } else if (method == "initialize") {
        auto selected = text(member(params, "protocolVersion"));
        if (selected != kLegacy) {
            return request.unsupported(selected);
        }
        initialized_ = true;
        return request.info();
    } else if (!initialized_) {
        return request.error(-32602, "Initialize or send protocol metadata");
    }

    if (method == "ping") {
        return request.result();
    }
    if (method == "tools/list") {
        return request.result(std::format(R"("tools":{})", toolDefinitions()), true);
    }
    if (method == "resources/list") {
        return request.result(
            R"("resources":[{"uri":"ghostnote://steps","name":"Edit sections","mimeType":"text/plain"}])",
            true);
    }
    if (method == "resources/templates/list") {
        return request.result(
            R"("resourceTemplates":[{"uriTemplate":"ghostnote://steps/{section}","name":"Edit section","mimeType":"text/plain"}])",
            true);
    }
    if (method == "resources/read") {
        return request.read(text(member(params, "uri")));
    }
    if (method != "tools/call") {
        return request.error(-32601, "Method not found");
    }
    const auto name = text(member(params, "name"));
    auto* arguments = member(params, "arguments");
    if (name.empty() || (arguments && !yyjson_is_obj(arguments))) {
        return request.error(-32602, "Expected tool name and object arguments");
    }
    auto args = arguments ? write(arguments) : std::string("{}");
    if (!ask_) {
        return request.tool(invoke(host_, name, args));
    }
    std::size_t retained = request.id.size() + name.size() + args.size();
    for (const auto& call : pending_) {
        retained += call.id.size() + call.name.size() + call.arguments.size();
    }
    // Never use a peer-selected id as a local permission token. A delayed
    // click on a cancelled request must not approve a later reuse of its id.
    auto token = retained <= json::kMaxBytes && pending_.size() < 64 ? std::to_string(++next_)
                                                                     : std::string{};
    Gate gate(host_, &ask_, token);
    auto reply = invoke(gate, name, args);
    if (gate.waiting()) {
        pending_.push_back({std::move(token), std::move(request.id), std::string(name),
                            std::move(args), request.modern});
        return {};
    }
    return request.tool(reply);
}
} // namespace ghostnote::chat
