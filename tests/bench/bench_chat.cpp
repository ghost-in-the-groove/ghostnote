// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/notation/smufl.hpp>
#include <ghostnote/notation/staff_layout.hpp>

#include "../chat/task_song.hpp"
#include "bench_songs.hpp"
#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

#include <filesystem>

TEST_CASE("Score tools on the large song", "[benchmark][chat]") {
    using namespace ghostnote;
    const auto font = notation::EngravingFont::fromMetadataFile(
        std::filesystem::path(GHOSTNOTE_FONT_DIR) / "Bravura.json");
    REQUIRE(font);
    chat::TaskSong host(bench::largeSong());
    constexpr auto kRead = R"({"first":100,"last":103})";
    constexpr auto kEdit = R"({"steps":["write 0 100 4 6:0 6:3 5:2 4:2"]})";
    REQUIRE_FALSE(chat::callTool(host, "read", kRead).error);
    const auto edit = chat::callTool(host, "edit", kEdit);
    INFO(edit.text);
    REQUIRE_FALSE(edit.error);
    REQUIRE(host.document.undoCount() == 1);
    host.document.undo();

    BENCHMARK("read four measures across 20 tracks, first page") {
        return chat::callTool(host, "read", kRead);
    };
    // Undo restores the original score before each sample. Measure the same
    // change directly to isolate staging, handover and the compact reply.
    BENCHMARK("write one measure directly and undo") {
        steps::StepState state;
        steps::runStep(host.document, "write 0 100 4 6:0 6:3 5:2 4:2", state);
        host.document.undo();
        return host.document.redoCount();
    };
    BENCHMARK("write one measure through the tool and undo") {
        auto result = chat::callTool(host, "edit", kEdit);
        host.document.undo();
        return result;
    };
    REQUIRE_FALSE(chat::callTool(host, "edit", kEdit).error);
    BENCHMARK("lay out the eight visible measures after the edit") {
        return notation::layoutStaff(host.song(), 0, 0, *font,
                                     {.firstMeasure = 100, .measureCount = 8});
    };
}
