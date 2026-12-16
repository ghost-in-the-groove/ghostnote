// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/chat/tools.hpp>

#include "json.hpp"
#include <catch2/catch_test_macros.hpp>

#include <fstream>
#include <iterator>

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
} // namespace
