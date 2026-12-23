// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/percussion.hpp>
#include <ghostnote/core/well_formed.hpp>
#include <ghostnote/io/guitar_pro.hpp>
#include <ghostnote/io/midi.hpp>
#include <ghostnote/io/musicxml.hpp>
#include <ghostnote/io/native_format.hpp>
#include <ghostnote/io/text_tab.hpp>

#include "import_finish.hpp"
#include <catch2/catch_test_macros.hpp>
#include <miniz.h>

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
        CHECK(hasUtf8Warning(ghostnote::core::toStrings(imported->warnings)));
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
        CHECK(hasUtf8Warning(ghostnote::core::toStrings(imported->warnings)));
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
        CHECK(hasUtf8Warning(ghostnote::core::toStrings(imported->warnings)));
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
    CHECK_FALSE(hasUtf8Warning(ghostnote::core::toStrings(imported->warnings)));

    std::string badJson = R"({"format":"ghostnote","formatVersion":1,"info":{"title":")";
    badJson.push_back(static_cast<char>(0xFF));
    badJson += R"("},"measures":[{}]})";
    CHECK_FALSE(ghostnote::io::songFromJson(badJson).has_value());
}

TEST_CASE("Import finish: warnings that name a track are repaired with it", "[io][utf8]") {
    ghostnote::io::ImportResult result;
    result.warnings.push_back({.who = "Guitar \xED",
                               .what = "instrument changes dropped",
                               .first = ghostnote::core::LossPlace::atMeasure(0)});
    ghostnote::io::detail::repairInvalidUtf8(result.song, result.warnings);
    CHECK(toString(result.warnings.front()) ==
          "Guitar \xEF\xBF\xBD: instrument changes dropped (measure 1)");
}

TEST_CASE("Import finish: repairing an instrument's name keeps the rest of its track",
          "[io][utf8]") {
    namespace core = ghostnote::core;
    const auto* preset = core::findInstrumentPreset("electric-guitar");
    REQUIRE(preset != nullptr);
    ghostnote::io::ImportResult result;
    core::Track track = core::Track::fromPreset(*preset);
    track.setShortName("Gtr");
    result.song.addTrack(std::move(track));
    result.song.appendMeasures(1);
    core::Instrument broken = result.song.track(0).instrument();
    broken.name = "Guitar \xC3";
    result.song.removeTrack(0);
    core::Track other("Lead", broken, {core::Track::fromPreset(*preset).staff(0)});
    other.setShortName("Gtr");
    result.song.addTrack(std::move(other));

    const auto finished =
        ghostnote::io::detail::finishImport("test", [&] { return std::move(result); });
    REQUIRE(finished.has_value());
    CHECK(finished->song.track(0).instrument().name == "Guitar \xEF\xBF\xBD");
    CHECK(finished->song.track(0).shortName() == "Gtr");
}

TEST_CASE("Import finish: a drum name cut inside a character can still be saved", "[io][utf8]") {
    // The Guitar Pro reader keeps 256 bytes of a drum's name: here the last
    // of them is the first half of an "é".
    const std::string name = std::string(255, 'a') + "\xC3\xA9";
    const std::string score =
        R"(<GPIF><Score /><MasterTrack><Tracks>0</Tracks></MasterTrack><Tracks>)"
        R"(<Track id="0"><Name>Drums</Name><InstrumentSet><Type>drumKit</Type><Elements><Element>)"
        "<Name>" +
        name +
        R"(</Name><Articulations><Articulation><Name>Hit</Name>)"
        R"(<OutputMidiNumber>38</OutputMidiNumber></Articulation></Articulations></Element>)"
        R"(</Elements></InstrumentSet><Staves><Staff><Properties /></Staff></Staves></Track>)"
        R"(</Tracks><MasterBars><MasterBar><Time>4/4</Time><Bars>0</Bars></MasterBar>)"
        R"(</MasterBars><Bars><Bar id="0"><Clef>Neutral</Clef><Voices>0 -1 -1 -1</Voices></Bar>)"
        R"(</Bars><Voices><Voice id="0"><Beats>0</Beats></Voice></Voices><Beats><Beat id="0">)"
        R"(<Rhythm ref="0"/></Beat></Beats><Notes /><Rhythms><Rhythm id="0">)"
        R"(<NoteValue>Whole</NoteValue></Rhythm></Rhythms></GPIF>)";
    mz_zip_archive zip{};
    REQUIRE(mz_zip_writer_init_heap(&zip, 0, 4096) != 0);
    REQUIRE(mz_zip_writer_add_mem(&zip, "Content/score.gpif", score.data(), score.size(),
                                  static_cast<mz_uint>(MZ_DEFAULT_LEVEL)) != 0);
    void* buffer = nullptr;
    std::size_t size = 0;
    REQUIRE(mz_zip_writer_finalize_heap_archive(&zip, &buffer, &size) != 0);
    const auto* begin = static_cast<const std::uint8_t*>(buffer);
    const std::vector<std::uint8_t> bytes(begin, begin + size);
    mz_free(buffer);
    mz_zip_writer_end(&zip);

    const auto imported = ghostnote::io::importGuitarPro(bytes);
    REQUIRE(imported.has_value());
    const auto& kit = imported->song.track(0).instrument().kit;
    REQUIRE(kit);
    REQUIRE_FALSE(kit->sources.empty());
    CHECK(kit->sources[0].piece == std::string(255, 'a') + "\xEF\xBF\xBD");
    CHECK(hasUtf8Warning(ghostnote::core::toStrings(imported->warnings)));
    CHECK(ghostnote::io::decodeNative(ghostnote::io::encodeNative(imported->song)).has_value());
}
