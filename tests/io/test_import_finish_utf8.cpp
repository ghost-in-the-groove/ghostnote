// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/well_formed.hpp>
#include <ghostnote/io/midi.hpp>
#include <ghostnote/io/musicxml.hpp>
#include <ghostnote/io/native_format.hpp>
#include <ghostnote/io/text_tab.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr std::string_view kUtf8Warning = "replaced invalid UTF-8 bytes in text";

bool hasUtf8Warning(const std::vector<std::string>& warnings) {
    return std::ranges::find(warnings, kUtf8Warning) != warnings.end();
}

void pushU32Be(std::vector<std::uint8_t>& out, std::uint32_t value) {
    out.push_back(static_cast<std::uint8_t>((value >> 24U) & 0xFFU));
    out.push_back(static_cast<std::uint8_t>((value >> 16U) & 0xFFU));
    out.push_back(static_cast<std::uint8_t>((value >> 8U) & 0xFFU));
    out.push_back(static_cast<std::uint8_t>(value & 0xFFU));
}

std::vector<std::uint8_t> buildSingleTrackSmf(std::string_view trackName) {
    std::vector<std::uint8_t> track;
    track.push_back(0x00);
    track.push_back(0xFF);
    track.push_back(0x03);
    track.push_back(static_cast<std::uint8_t>(trackName.size()));
    for (const char ch : trackName) {
        track.push_back(static_cast<std::uint8_t>(ch));
    }
    // Note on C4 velocity 80, delta 0; Note off C4 velocity 0, delta 127.
    track.insert(track.end(), {0x00, 0x90, 60, 80, 0x7F, 0x80, 60, 0});
    track.insert(track.end(), {0x00, 0xFF, 0x2F, 0x00});

    std::vector<std::uint8_t> smf{'M', 'T', 'h', 'd', 0, 0, 0, 6, 0, 1, 0, 1, 0x01, 0xE0};
    smf.insert(smf.end(), {'M', 'T', 'r', 'k'});
    pushU32Be(smf, static_cast<std::uint32_t>(track.size()));
    smf.insert(smf.end(), track.begin(), track.end());
    return smf;
}

} // namespace

TEST_CASE("Import finish: foreign readers repair invalid UTF-8 bytes with one warning",
          "[io][utf8]") {
    SECTION("MusicXML repairs non-UTF-8 text instead of refusing the import") {
        std::string xml = R"(<?xml version="1.0" encoding="UTF-8"?>
<score-partwise version="4.0">
  <part-list><score-part id="P1"><part-name>Lead )";
        xml.push_back(static_cast<char>(0xFF));
        xml += R"( Guitar</part-name></score-part></part-list>
  <part id="P1">
    <measure number="1">
      <attributes><divisions>4</divisions><time><beats>4</beats><beat-type>4</beat-type></time></attributes>
      <note><pitch><step>C</step><octave>4</octave></pitch><duration>4</duration><type>quarter</type></note>
    </measure>
  </part>
</score-partwise>)";

        const auto imported = ghostnote::io::importMusicXml(xml);
        REQUIRE(imported.has_value());
        CHECK(imported->song.track(0).name() == "Lead \xEF\xBF\xBD Guitar");
        CHECK(hasUtf8Warning(imported->warnings));
        CHECK(ghostnote::core::malformation(imported->song) == std::nullopt);

        const auto roundTrip =
            ghostnote::io::decodeNative(ghostnote::io::encodeNative(imported->song));
        REQUIRE(roundTrip.has_value());
        CHECK(roundTrip->track(0).name() == "Lead \xEF\xBF\xBD Guitar");
    }

    SECTION("MIDI repairs non-UTF-8 meta text through finishImport") {
        std::string trackName = "Bass ";
        trackName.push_back(static_cast<char>(0xFF));
        trackName += " Track";
        const auto imported = ghostnote::io::importMidi(buildSingleTrackSmf(trackName));
        REQUIRE(imported.has_value());
        CHECK(imported->song.track(0).name() == "Bass \xEF\xBF\xBD Track");
        CHECK(hasUtf8Warning(imported->warnings));
        CHECK(ghostnote::core::malformation(imported->song) == std::nullopt);
    }

    SECTION("Text tablature repairs non-UTF-8 text through finishImport") {
        std::string tab = "Title: Song ";
        tab.push_back(static_cast<char>(0xFF));
        tab += "\n\nAm";
        tab.push_back(static_cast<char>(0xFF));
        tab += "\n";
        tab += "e|---0---|\n"
               "B|---1---|\n"
               "G|---2---|\n"
               "D|---2---|\n"
               "A|---0---|\n"
               "E|-------|\n";

        const auto imported = ghostnote::io::importTextTab(tab);
        REQUIRE(imported.has_value());
        CHECK(imported->song.info().title == "Song \xEF\xBF\xBD");
        CHECK(hasUtf8Warning(imported->warnings));
        CHECK(ghostnote::core::malformation(imported->song) == std::nullopt);
    }
}

TEST_CASE("Import finish: valid UTF-8 omits warning and native format still refuses invalid bytes",
          "[io][utf8]") {
    const std::string cleanXml = R"(<?xml version="1.0" encoding="UTF-8"?>
<score-partwise version="4.0">
  <part-list><score-part id="P1"><part-name>Caf)"
                                 "\xC3\xA9"
                                 R"( Guitar</part-name></score-part></part-list>
  <part id="P1">
    <measure number="1">
      <attributes><divisions>4</divisions><time><beats>4</beats><beat-type>4</beat-type></time></attributes>
      <note><pitch><step>C</step><octave>4</octave></pitch><duration>4</duration><type>quarter</type></note>
    </measure>
  </part>
</score-partwise>)";

    const auto imported = ghostnote::io::importMusicXml(cleanXml);
    REQUIRE(imported.has_value());
    CHECK_FALSE(hasUtf8Warning(imported->warnings));

    std::string badJson = R"({"format":"ghostnote","formatVersion":1,"info":{"title":")";
    badJson.push_back(static_cast<char>(0xFF));
    badJson += R"("},"measures":[{}]})";
    CHECK_FALSE(ghostnote::io::songFromJson(badJson).has_value());
}
