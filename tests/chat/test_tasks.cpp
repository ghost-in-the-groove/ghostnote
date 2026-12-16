// SPDX-License-Identifier: AGPL-3.0-or-later
#include "json.hpp"
#include "task_song.hpp"
#include <catch2/catch_test_macros.hpp>

#include <fstream>
#include <iterator>
#include <string>

namespace {
using namespace ghostnote::chat;

TEST_CASE("Six tasks stay within their call and byte budgets", "[chat]") {
    std::ifstream input(GHOSTNOTE_CHAT_DIR "/tasks/reply_bytes.json");
    REQUIRE(input);
    const auto doc = json::parse(std::string(std::istreambuf_iterator<char>(input), {}));
    REQUIRE(doc);
    auto* tasks = yyjson_doc_get_root(doc.get());
    REQUIRE(yyjson_arr_size(tasks) == 6);
    auto it = yyjson_arr_iter_with(tasks);
    while (auto* task = yyjson_arr_iter_next(&it)) {
        const auto name = json::text(json::member(task, "task"));
        DYNAMIC_SECTION(name) {
            TaskSong host;
            auto setup = callTool(host, "edit", json::write(json::member(task, "setup")));
            INFO(setup.text);
            REQUIRE_FALSE(setup.error);
            const auto context = callTool(host, "context", "{}");
            REQUIRE_FALSE(context.error);
            CHECK(contextHeader(host).size() < 300);
            CHECK(songSummary(host.song()).size() < 1024);
            std::size_t bytes = context.text.size();
            std::size_t count = 0;
            auto calls = yyjson_arr_iter_with(json::member(task, "calls"));
            while (auto* call = yyjson_arr_iter_next(&calls)) {
                const auto tool = json::text(json::member(call, "tool"));
                const auto prior = host.document.undoCount();
                auto result = callTool(host, tool, json::write(json::member(call, "arguments")));
                INFO(result.text);
                REQUIRE_FALSE(result.error);
                CHECK(result.text.contains(json::text(json::member(call, "expect"))));
                CHECK(result.text.size() < 4096);
                CHECK(host.document.undoCount() == prior + (tool == "edit" ? 1U : 0U));
                bytes += result.text.size();
                ++count;
            }
            CHECK(count == yyjson_get_uint(json::member(task, "count")));
            CHECK(bytes <= yyjson_get_uint(json::member(task, "bytes")));
        }
    }
}
} // namespace
