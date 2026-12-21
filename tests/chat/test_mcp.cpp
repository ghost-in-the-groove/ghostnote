// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/chat/mcp.hpp>

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <string_view>

namespace {
using namespace ghostnote;
using namespace std::string_view_literals;

struct Score final : chat::Host {
    core::Document doc;
    const core::Song& song() const override { return doc.song(); }
    void apply(std::unique_ptr<core::Command> change,
               std::span<const steps::MeasureSpan>) override {
        doc.execute(std::move(change));
    }
};

constexpr auto kInit =
    R"({"jsonrpc":"2.0","id":0,"method":"initialize","params":{"protocolVersion":"2025-11-25"}})"sv;
constexpr auto kEdit =
    R"({"jsonrpc":"2.0","id":"one","method":"tools/call","params":{"name":"edit","arguments":{"steps":["add-track electric-guitar"]}}})"sv;
constexpr auto kCancel =
    R"({"jsonrpc":"2.0","method":"notifications/cancelled","params":{"requestId":"one"}})"sv;

TEST_CASE("MCP revisions interleave without sharing their handshake", "[chat][mcp]") {
    Score host;
    chat::McpServer server(host);
    CHECK(server.receive(kEdit).contains("-32602"));
    CHECK(server.receive(kInit).contains("2025-11-25"));
    CHECK(
        server
            .receive(
                R"({"jsonrpc":"2.0","id":2,"method":"ping","params":{"_meta":{"io.modelcontextprotocol/protocolVersion":"2026-07-28","io.modelcontextprotocol/clientCapabilities":{}}}})")
            .contains(R"("resultType":"complete")"));
    CHECK(server.receive(R"({"jsonrpc":"2.0","id":3,"method":"ping"})").contains(R"("result":{})"));
    CHECK(
        server
            .receive(
                R"({"jsonrpc":"2.0","id":4,"method":"ping","params":{"_meta":{"io.modelcontextprotocol/protocolVersion":"2026-07-28"}}})")
            .contains("-32602"));
    CHECK(
        server
            .receive(
                R"({"jsonrpc":"2.0","id":5,"method":"ping","params":{"_meta":{"io.modelcontextprotocol/protocolVersion":"2099"}}})")
            .contains(R"("supported":["2026-07-28","2025-11-25"])"));
    CHECK(
        server
            .receive(
                R"({"jsonrpc":"2.0","id":6,"method":"resources/read","params":{"uri":"file:///x"}})")
            .contains("-32002"));
    CHECK(server.receive(R"({"jsonrpc":"2.0","id":7,"method":"other"})").contains("-32601"));
}

TEST_CASE("MCP keeps a pending request immutable and applies it once", "[chat][mcp]") {
    Score host;
    std::string id;
    chat::McpServer server(host, [&](std::string_view token, const chat::ToolRequest& request) {
        id = token;
        return request.kind == chat::Kind::Change;
    });
    REQUIRE(server.receive(kInit).contains("serverInfo"));
    REQUIRE(server.receive(kEdit).empty());
    REQUIRE(server.pending(id));
    CHECK(host.doc.undoCount() == 0);
    CHECK(server.receive(kEdit).contains("-32600"));
    CHECK(server.receive(kCancel).empty());
    CHECK_FALSE(server.pending(id));
    CHECK(server.answer(id, true).empty());
    CHECK(host.doc.undoCount() == 0);
    REQUIRE(server.receive(kEdit).empty());
    CHECK(server.answer(id, false).contains(R"("isError":true)"));
    CHECK(host.doc.undoCount() == 0);
    REQUIRE(server.receive(kEdit).empty());
    CHECK(server.answer(id, true).contains(R"("isError":false)"));
    CHECK(server.answer(id, true).empty());
    CHECK(host.doc.undoCount() == 1);
}

TEST_CASE("MCP refuses malformed calls and never runs a notification", "[chat][mcp]") {
    Score host;
    chat::McpServer server(host);
    REQUIRE(server.receive(kInit).contains("serverInfo"));
    CHECK(server.receive(std::string((1U << 20) + 1, 'x')).contains("-32700"));
    CHECK(server.receive("{}").contains("-32600"));
    CHECK(server.receive("[").contains("-32700"));
    CHECK(
        server
            .receive(
                R"({"jsonrpc":"2.0","id":2,"method":"tools/call","params":{"name":"edit","arguments":[]}})")
            .contains("-32602"));
    CHECK(
        server
            .receive(
                R"({"jsonrpc":"2.0","method":"tools/call","params":{"name":"edit","arguments":{"steps":["add-track electric-guitar"]}}})")
            .empty());
    CHECK(server.receive(kEdit).contains(R"("isError":true)"));
    CHECK(host.doc.undoCount() == 0);
}

TEST_CASE("MCP prepares, authorizes and executes deferred calls once", "[chat][mcp]") {
    struct CountingHost final : chat::Host {
        core::Document doc;
        mutable int allowCalls = 0;
        mutable int stepStateCalls = 0;
        int applyCalls = 0;
        bool permit = false;
        const core::Song& song() const override { return doc.song(); }
        steps::StepState stepState() const override {
            ++stepStateCalls;
            return {};
        }
        bool allow(const chat::ToolRequest&) const override {
            ++allowCalls;
            return permit;
        }
        void apply(std::unique_ptr<core::Command> change,
                   std::span<const steps::MeasureSpan>) override {
            ++applyCalls;
            doc.execute(std::move(change));
        }
    } host;

    int askCalls = 0;
    std::vector<std::string> seenSteps;
    std::string token;
    chat::McpServer server(host, [&](std::string_view id, const chat::ToolRequest& request) {
        ++askCalls;
        token = id;
        seenSteps.assign(request.steps.begin(), request.steps.end());
        return request.kind == chat::Kind::Change;
    });
    REQUIRE(server.receive(kInit).contains("serverInfo"));

    // Invalid calls fail in prepareTool() before allow() or ask() is ever consulted.
    CHECK(
        server
            .receive(
                R"({"jsonrpc":"2.0","id":"bad","method":"tools/call","params":{"name":"edit","arguments":{"steps":["append-measures 5x"]}}})")
            .contains(R"("isError":true)"));
    CHECK(host.allowCalls == 0);
    CHECK(askCalls == 0);

    // Denied deferred edit: allow() and ask() run once; stepState() and apply() never run.
    REQUIRE(server.receive(kEdit).empty());
    CHECK(host.allowCalls == 1);
    CHECK(askCalls == 1);
    CHECK(host.stepStateCalls == 0);
    CHECK(host.applyCalls == 0);
    REQUIRE(seenSteps.size() == 1);
    CHECK(seenSteps.front() == "add-track electric-guitar");
    const auto denied = server.answer(token, false);
    CHECK(denied.contains(R"("isError":true)"));
    CHECK(denied.contains("Permission denied"));
    CHECK(host.allowCalls == 1);
    CHECK(host.stepStateCalls == 0);
    CHECK(host.applyCalls == 0);

    // Approved deferred edit: allow() is not re-entered and execution runs exactly once.
    REQUIRE(server.receive(kEdit).empty());
    CHECK(host.allowCalls == 2);
    CHECK(askCalls == 2);
    CHECK(host.stepStateCalls == 0);
    CHECK(host.applyCalls == 0);
    const auto approved = server.answer(token, true);
    CHECK(approved.contains(R"("isError":false)"));
    CHECK(host.allowCalls == 2);
    CHECK(host.stepStateCalls == 1);
    CHECK(host.applyCalls == 1);
    CHECK(host.doc.undoCount() == 1);

    // Without an ask callback, McpServer still honors host.allow() == false.
    chat::McpServer headless(host);
    REQUIRE(headless.receive(kInit).contains("serverInfo"));
    const auto refused = headless.receive(kEdit);
    CHECK(refused.contains("Permission denied"));
    CHECK(host.allowCalls == 3);
    CHECK(host.applyCalls == 1);
}
} // namespace
