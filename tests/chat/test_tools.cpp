// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/chat/tools.hpp>
#include <ghostnote/core/measure_batch.hpp>

#include "json.hpp"
#include <catch2/catch_test_macros.hpp>

#include <format>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace {
using namespace ghostnote;

struct MemoryHost final : chat::Host {
    core::Document doc;
    int edits = 0;
    mutable int files = 0;
    bool approved = true;
    const core::Song& song() const override { return doc.song(); }
    bool allow(const chat::ToolRequest& request) const override {
        if (request.kind == chat::Kind::Files) {
            ++files;
            return false;
        }
        return approved;
    }
    void apply(std::unique_ptr<core::Command> change,
               std::span<const steps::MeasureSpan>) override {
        ++edits;
        doc.execute(std::move(change));
    }
};

TEST_CASE("chat: the eight tools have fixed bounded definitions and instructions") {
    const auto defs = chat::toolDefinitions();
    const auto doc = chat::json::parse(defs);
    REQUIRE(doc);
    CHECK(yyjson_arr_size(yyjson_doc_get_root(doc.get())) == 8);
    CHECK(defs.size() < 4096);
    CHECK(chat::instructions().size() < 1024);
    std::ifstream golden(GHOSTNOTE_CHAT_DIR "/definitions.json");
    REQUIRE(golden);
    std::string line;
    std::getline(golden, line);
    CHECK(line == defs);
    std::ifstream instructions(GHOSTNOTE_CHAT_DIR "/instructions.txt");
    REQUIRE(instructions);
    std::getline(instructions, line);
    CHECK(line == chat::instructions());
}

TEST_CASE("chat: one intention reaches the song once or not at all") {
    MemoryHost host;
    auto reply =
        chat::callTool(host, "edit", R"({"steps":["add-track electric-guitar","bad-step"]})");
    CHECK(reply.error);
    CHECK(reply.text.find("step 2") != std::string::npos);
    CHECK(host.doc.undoCount() == 0);
    CHECK(host.song().trackCount() == 0);
    reply = chat::callTool(
        host, "edit",
        R"({"steps":["add-track electric-guitar","append-measures 4","section 1 Chorus"]})");
    REQUIRE_FALSE(reply.error);
    CHECK(host.edits == 1);
    CHECK(host.doc.undoCount() == 1);
    CHECK(host.doc.undoName() == "Chat: edit");
    CHECK_FALSE(chat::callTool(host, "read", R"({"first":0,"last":2,"tracks":[0]})").error);
    CHECK(chat::callTool(host, "find", R"({"sections":true})").text.find("Chorus") !=
          std::string::npos);
    // A standalone undo sees an empty scratch history, never the player's.
    CHECK(chat::callTool(host, "edit", R"({"steps":["undo"]})").error);
    CHECK_FALSE(chat::callTool(host, "edit", R"({"steps":["append-measures 1","undo"]})").error);
    CHECK(chat::callTool(host, "edit", R"({"steps":["append-measures +513"]})").error);
    CHECK(chat::callTool(host, "edit", R"({"steps":["insert-measures 1 +513"]})").error);
    CHECK(chat::callTool(host, "edit", R"({"steps":["append-measures 5x"]})").error);
    CHECK(host.song().measureCount() == 4);
    CHECK(host.doc.undoCount() == 1);
    host.doc.undo();
    CHECK(host.song().trackCount() == 0);
}

TEST_CASE("chat: the answer to an edit fits what was asked for and still says what changed") {
    MemoryHost host;
    REQUIRE_FALSE(chat::callTool(host, "edit", R"({"steps":["add-track electric-guitar"]})").error);
    // Forty measures left short, each an issue: more than the reply holds.
    std::string steps = R"("append-measures 40")";
    for (int measure = 0; measure < 40; ++measure) {
        steps += std::format(R"(,"caret 0 {} 0","write E4 1/4")", measure);
    }
    for (const bool json : {true, false}) {
        CAPTURE(json);
        const auto reply = chat::callTool(
            host, "edit", std::format(R"({{"steps":[{}],"maxBytes":512,"json":{}}})", steps, json));
        INFO(reply.text);
        REQUIRE_FALSE(reply.error);
        CHECK(reply.text.size() <= 512);
        CHECK_FALSE(reply.text.contains("truncated"));
        CHECK(reply.text.contains("Chat: edit")); // the name it is undone by
    }
    CHECK(host.edits == 3);
}

TEST_CASE("chat: file steps ask before running and help never edits") {
    MemoryHost host;
    CHECK(chat::callTool(host, "edit",
                         R"({"steps":["add-track electric-guitar","rig-load 0 a file"]})")
              .error);
    CHECK(host.files == 1);
    CHECK(host.edits == 0);
    host.approved = false;
    CHECK(chat::callTool(host, "edit", R"({"steps":["save"]})").error);
    CHECK(chat::callTool(host, "edit", R"({"steps":["add-track drum-kit"]})").error);
    CHECK(host.edits == 0);
    host.approved = true;
    CHECK(chat::callTool(host, "edit", R"({"help":"notes"})").text.find("note") !=
          std::string::npos);
    CHECK(chat::callTool(host, "edit", R"({"steps":[],"help":"notes"})").error);
    CHECK(chat::callTool(host, "view", "{}").error);
    CHECK(chat::callTool(host, "file", R"({"action":"save","path":"other"})").error);
}

TEST_CASE("chat: prepareTool validates and classifies before execution", "[chat]") {
    struct CountingHost final : chat::Host {
        core::Document doc;
        mutable int allows = 0;
        int applies = 0;
        const core::Song& song() const override { return doc.song(); }
        bool allow(const chat::ToolRequest&) const override {
            ++allows;
            return false;
        }
        void apply(std::unique_ptr<core::Command> change,
                   std::span<const steps::MeasureSpan>) override {
            ++applies;
            doc.execute(std::move(change));
        }
    } host;

    CHECK_FALSE(chat::prepareTool("unknown", "{}"));
    CHECK_FALSE(chat::prepareTool("read", "[").has_value());
    CHECK_FALSE(chat::prepareTool("read", R"({"tracks":[0,0]})").has_value());
    CHECK_FALSE(chat::prepareTool("file", "{}").has_value());
    CHECK_FALSE(chat::prepareTool("edit", R"({"steps":[],"help":"notes"})").has_value());
    CHECK_FALSE(chat::prepareTool("edit", R"({"steps":["save"]})").has_value());
    auto badGrowth = chat::prepareTool("edit", R"({"steps":["append-measures 5x"]})");
    REQUIRE_FALSE(badGrowth);
    CHECK(badGrowth.error().text.find("step 1:") != std::string::npos);
    CHECK_FALSE(chat::prepareTool("edit", R"({"steps":["append-measures +513"]})").has_value());

    auto fileEdit = chat::prepareTool(
        "edit", R"({"steps":["add-track electric-guitar","rig-load 0 some/file.gnrig"]})");
    REQUIRE(fileEdit);
    CHECK(fileEdit->kind() == chat::Kind::Files);
    REQUIRE(fileEdit->request().paths.size() == 1);
    CHECK(fileEdit->request().paths.front() == "some/file.gnrig");
    CHECK(fileEdit->editSteps().size() == 2);

    // A preset of the player's is a file too, and asks as one.
    for (const std::string step :
         {"effect-preset master 1 C:/x.ghostpreset", "chain-preset master C:/x.ghostpreset"}) {
        CAPTURE(step);
        const auto preset = chat::prepareTool("edit", R"({"steps":[")" + step + R"("]})");
        REQUIRE(preset);
        CHECK(preset->kind() == chat::Kind::Files);
        CHECK(preset->request().paths == std::vector<std::string>{"C:/x.ghostpreset"});
    }
    const auto builtin =
        chat::prepareTool("edit", R"({"steps":["chain-preset master mastering"]})");
    REQUIRE(builtin);
    CHECK(builtin->kind() == chat::Kind::Change);

    auto help = chat::prepareTool("edit", R"({"help":"notes"})");
    REQUIRE(help);
    CHECK(help->kind() == chat::Kind::Read);
    CHECK(help->editSteps().empty());

    // Moving a PreparedCall keeps its request views valid (including SSO arguments).
    auto small = chat::prepareTool("read", R"({})");
    REQUIRE(small);
    auto movedSmall = std::move(*small);
    CHECK(movedSmall.request().arguments == "{}");
    CHECK(movedSmall.request().name == "read");

    auto edit = chat::prepareTool(
        "edit", R"({"steps":["\u0061dd-track electric-guitar","append-measures 2"]})");
    REQUIRE(edit);
    CHECK(edit->kind() == chat::Kind::Change);
    REQUIRE(edit->editSteps().size() == 2);
    CHECK(edit->editSteps()[0] == "add-track electric-guitar");
    CHECK(edit->request().steps.size() == 2);
    std::vector<chat::PreparedCall> queue;
    queue.push_back(std::move(*edit));
    CHECK(queue.front().request().steps.data() == queue.front().editSteps().data());
    CHECK(queue.front().request().arguments.data() == queue.front().arguments().data());
    const auto reply = queue.front().execute(host);
    CHECK_FALSE(reply.error);
    CHECK(host.allows == 0);
    CHECK(host.applies == 1);
    CHECK(host.doc.song().trackCount() == 1);
    CHECK(host.doc.song().measureCount() == 2);
}

TEST_CASE("chat: growth limit is still enforced against the live song on execute", "[chat]") {
    MemoryHost host;
    auto grow = chat::prepareTool("edit", R"({"steps":["append-measures 10"]})");
    REQUIRE(grow);
    for (std::size_t i = 0; i < core::kMaxSongMeasures / core::kMaxMeasureBatchCount; ++i) {
        auto batch =
            chat::prepareTool("edit", R"({"steps":["append-measures )" +
                                          std::to_string(core::kMaxMeasureBatchCount) + R"("]})");
        REQUIRE(batch);
        REQUIRE_FALSE(batch->execute(host).error);
    }
    const auto remaining = core::kMaxSongMeasures - host.song().measureCount();
    if (remaining > 0) {
        auto fill = chat::prepareTool("edit", R"({"steps":["append-measures )" +
                                                  std::to_string(remaining) + R"("]})");
        REQUIRE(fill);
        REQUIRE_FALSE(fill->execute(host).error);
    }
    CHECK(grow->execute(host).error);
    CHECK(host.song().measureCount() == core::kMaxSongMeasures);
}
} // namespace
