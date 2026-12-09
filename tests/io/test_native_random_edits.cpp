// SPDX-License-Identifier: AGPL-3.0-or-later
// Every song the editor's kinds of edit make, from the corpus songs, survives a
// round trip through the native format: what the writer saves, the reader gives
// back as an equal song. The edits come from the portable generator the layout
// tests use, so a seed that fails fails the same on every system.
#include <ghostnote/core/song.hpp>
#include <ghostnote/io/native_format.hpp>
#include <ghostnote/io/open.hpp>

#include "../common/song_edits.hpp"
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <random>
#include <string>
#include <utility>
#include <vector>

namespace {

constexpr std::size_t kEditsPerSong = 30;

ghostnote::core::Song openCorpus(const char* name) {
    auto opened = ghostnote::io::openFile(std::filesystem::path(GHOSTNOTE_CORPUS_DIR) / name);
    REQUIRE(opened.has_value());
    return std::move(opened->song);
}

} // namespace

TEST_CASE("Every song the edits make survives a native round trip", "[io][native][random]") {
    for (const char* name :
         {"gp/band.gp", "gp/guitar-techniques.gp", "gp/techniques.gp5", "gp/dal-segno.gp5",
          "gp/sound-change.gp", "gp/start-mix.gp5", "musicxml/piano-voices.musicxml",
          "musicxml/guitar-tab.musicxml", "musicxml/drums.musicxml"}) {
        CAPTURE(name);
        ghostnote::core::Song song = openCorpus(name);
        std::mt19937 random(2026);
        for (std::size_t step = 0; step <= kEditsPerSong; ++step) {
            CAPTURE(step);
            // The song as opened first, then after each edit.
            const std::string what = step == 0 ? "no edit" : ghostnote::test::edit(song, random);
            CAPTURE(what);
            const std::string json = ghostnote::io::songToJson(song);
            const auto loaded = ghostnote::io::songFromJson(json);
            REQUIRE(loaded.has_value());
            CHECK(*loaded == song);
            // Written again, the same text: nothing the reader gives back is
            // left out of what the writer saves.
            CHECK(ghostnote::io::songToJson(*loaded) == json);
            const std::vector<std::uint8_t> bytes = ghostnote::io::encodeNative(song);
            const auto decoded = ghostnote::io::decodeNative(bytes);
            REQUIRE(decoded.has_value());
            CHECK(*decoded == song);
            if (*loaded != song) {
                break; // the steps after a loss say no more
            }
        }
    }
}
