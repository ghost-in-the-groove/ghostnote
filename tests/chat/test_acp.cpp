// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/chat/acp.hpp>

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <string_view>

namespace {
using namespace ghostnote::chat;
using namespace std::string_view_literals;

constexpr auto kInit = R"({"jsonrpc":"2.0","id":1,"result":{"protocolVersion":1}})"sv;
constexpr auto kNew = R"({"jsonrpc":"2.0","id":2,"result":{"sessionId":"s"}})"sv;
constexpr auto kAsk =
    R"({"jsonrpc":"2.0","id":42,"method":"session/request_permission","params":{"sessionId":"s","toolCall":{"name":"run","title":"ghostnote.read"},"options":[{"optionId":"y","kind":"allow_once"},{"optionId":"n","kind":"reject_once"}]}})"sv;

AcpClient running() {
    AcpClient client({"/empty", "relay", "socket", "token", "", "", {"ghostnote.read"}});
    REQUIRE(client.start().lines.size() == 1);
    REQUIRE(client.receive(kInit).lines.size() == 1);
    REQUIRE(client.receive(kNew).events.at(0).kind == "ready");
    REQUIRE(client.prompt("", "Help").lines.size() == 1);
    return client;
}

TEST_CASE("ACP permissions check the tool name, never its title", "[chat][acp]") {
    auto client = running();
    auto request = client.receive(kAsk);
    REQUIRE(request.lines.empty());
    REQUIRE(request.events.at(0).kind == "permission");
    auto reply = client.answer(request.events.at(0).id, false);
    CHECK(reply.lines.at(0).contains(R"("optionId":"n")"));
    CHECK(client.answer(request.events.at(0).id, true).lines.empty());
    std::string trusted(kAsk);
    trusted.replace(trusted.find("run"), 3, "ghostnote.read");
    CHECK(client.receive(trusted).lines.at(0).contains(R"("optionId":"y")"));
    trusted.replace(trusted.find("allow_once"), 10, "allow_always");
    CHECK(client.receive(trusted).lines.at(0).contains(R"("optionId":"n")"));
}

TEST_CASE("ACP never selects an ambiguous or permanent permission", "[chat][acp]") {
    auto client = running();
    std::string duplicate(kAsk);
    duplicate.replace(duplicate.find(R"("n")"), 3, R"("y")");
    CHECK(client.receive(duplicate).lines.at(0).contains("cancelled"));
    std::string sticky(kAsk);
    sticky.replace(sticky.find("reject_once"), 11, "reject_always");
    auto ask = client.receive(sticky);
    CHECK(client.answer(ask.events.at(0).id, false).lines.at(0).contains("cancelled"));
}

TEST_CASE("ACP cancel drains outstanding requests and ignores late chunks", "[chat][acp]") {
    auto client = running();
    auto first = client.receive(kAsk);
    auto second = client.receive(std::string(kAsk).replace(kAsk.find("42"), 2, R"("42")"));
    REQUIRE(second.events.size() == 1);
    auto cancel = client.cancel();
    REQUIRE(cancel.lines.size() == 3);
    CHECK(cancel.lines[0].contains("cancelled"));
    CHECK(cancel.lines[1].contains("cancelled"));
    CHECK(cancel.lines[2].contains("session/cancel"));
    CHECK(client.answer(first.events.at(0).id, true).lines.empty());
    CHECK(client.receive(kAsk).lines.at(0).contains("cancelled"));
    CHECK(
        client
            .receive(
                R"({"jsonrpc":"2.0","method":"session/update","params":{"sessionId":"s","update":{"sessionUpdate":"agent_message_chunk","content":{"type":"text","text":"late"}}}})")
            .events.empty());
    CHECK(client.receive(R"({"jsonrpc":"2.0","id":3,"result":{"stopReason":"cancelled"}})")
              .events.at(0)
              .kind == "done");
    CHECK(client.prompt("", "Again").lines.at(0).contains(R"("id":4)"));
}

TEST_CASE("ACP binds requests to the active session and refuses unoffered capabilities",
          "[chat][acp]") {
    auto client = running();
    std::string other(kAsk);
    other.replace(other.find(R"("s")"), 3, R"("other")");
    CHECK(client.receive(other).lines.at(0).contains("cancelled"));
    CHECK(client.receive(R"({"jsonrpc":"2.0","id":"a","method":"terminal/create","params":{}})")
              .lines.at(0)
              .contains("-32601"));
    CHECK(client.receive(R"({"jsonrpc":"2.0","id":9,"result":{"stopReason":"end_turn"}})")
              .events.empty());
    CHECK(client.receive("not JSON").events.at(0).kind == "error");
}

TEST_CASE("ACP authenticates only by an offered protocol method", "[chat][acp]") {
    AcpClient client({});
    REQUIRE(client.start().lines.size() == 1);
    REQUIRE(
        client
            .receive(
                R"({"jsonrpc":"2.0","id":1,"result":{"protocolVersion":1,"authMethods":[{"id":"shell","type":"terminal"},{"id":"oauth"}]}})")
            .lines.size() == 1);
    auto auth =
        client.receive(R"({"jsonrpc":"2.0","id":2,"error":{"code":-32000,"message":"login"}})");
    CHECK(auth.lines.at(0).contains(R"("methodId":"oauth")"));
    CHECK(client.receive(R"({"jsonrpc":"2.0","id":3,"result":{}})")
              .lines.at(0)
              .contains("session/new"));
    CHECK(client.receive(R"({"jsonrpc":"2.0","id":4,"error":{"code":-32000,"message":"login"}})")
              .events.at(0)
              .kind == "login");
}

TEST_CASE("ACP loads if possible and leaves unsupported history read-only", "[chat][acp]") {
    AcpConfig config;
    config.resume = "old";
    AcpClient client(config);
    REQUIRE(client.start().lines.size() == 1);
    auto unsupported = client.receive(kInit);
    CHECK(unsupported.events.at(0).kind == "readOnly");
    CHECK(unsupported.lines.empty());
    AcpClient capable(config);
    REQUIRE(capable.start().lines.size() == 1);
    CHECK(
        capable
            .receive(
                R"({"jsonrpc":"2.0","id":1,"result":{"protocolVersion":1,"agentCapabilities":{"loadSession":true}}})")
            .lines.at(0)
            .contains("session/load"));
    CHECK(capable.receive(R"({"jsonrpc":"2.0","id":2,"result":{}})").events.at(0).id == "old");
    CHECK(capable.setOption("model", "a").lines.at(0).contains("session/set_config_option"));
    CHECK(capable.receive(R"({"jsonrpc":"2.0","id":3,"result":{"configOptions":[]}})")
              .events.at(0)
              .kind == "options");
}
} // namespace
