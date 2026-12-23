// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/validation.hpp>
#include <ghostnote/core/well_formed.hpp>
#include <ghostnote/io/musicxml.hpp>
#include <ghostnote/io/native_format.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <miniz.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace core = ghostnote::core;
namespace audio = ghostnote::audio;
using Catch::Matchers::WithinAbs;
using core::NoteTiming;
using ghostnote::io::importMusicXml;
using ghostnote::io::importMusicXmlBytes;
using ghostnote::io::ImportResult;

namespace {

ImportResult parse(std::string_view xml) {
    auto result = importMusicXml(xml);
    if (!result) {
        FAIL(result.error().message);
    }
    return std::move(*result);
}

std::string onePart(std::string_view measures, int divisions = 480) {
    return std::format(R"(<score-partwise version="4.0"><part-list>)"
                       R"(<score-part id="P1"><part-name>Test</part-name></score-part>)"
                       R"(</part-list><part id="P1"><measure number="1"><attributes>)"
                       R"(<divisions>{}</divisions><time><beats>4</beats><beat-type>4</beat-type>)"
                       R"(</time></attributes>{}</measure></part></score-partwise>)",
                       divisions, measures);
}

const core::Voice& voiceOf(const core::Song& song, std::size_t track, std::size_t staff,
                           std::size_t measure, std::size_t voice = 0) {
    return song.track(track).staff(staff).measure(measure).voices.at(voice);
}

const core::Note& noteOf(const core::Song& song, std::size_t measure, std::size_t beat,
                         std::size_t note = 0, std::size_t staff = 0, std::size_t voice = 0) {
    return voiceOf(song, 0, staff, measure, voice).beats.at(beat).notes.at(note);
}

void checkCleanRoundTrip(const core::Song& song) {
    CHECK(core::validate(song).empty());
    CHECK(core::malformation(song).value_or("") == "");
    const std::vector<std::uint8_t> encoded = ghostnote::io::encodeNative(song);
    const auto decoded = ghostnote::io::decodeNative(encoded);
    REQUIRE(decoded.has_value());
    CHECK(*decoded == song);
}

std::vector<std::uint8_t> zipOf(const std::vector<std::pair<std::string, std::string>>& entries) {
    mz_zip_archive zip{};
    REQUIRE(mz_zip_writer_init_heap(&zip, 0, 4096) != 0);
    for (const auto& [name, content] : entries) {
        REQUIRE(mz_zip_writer_add_mem(&zip, name.c_str(), content.data(), content.size(),
                                      static_cast<mz_uint>(MZ_DEFAULT_LEVEL)) != 0);
    }
    void* buffer = nullptr;
    std::size_t size = 0;
    REQUIRE(mz_zip_writer_finalize_heap_archive(&zip, &buffer, &size) != 0);
    const auto* begin = static_cast<const std::uint8_t*>(buffer);
    std::vector<std::uint8_t> bytes(begin, begin + size);
    mz_free(buffer);
    mz_zip_writer_end(&zip);
    return bytes;
}

} // namespace

TEST_CASE("MusicXML: attack and release attributes map to NoteTiming on single notes",
          "[io][musicxml][timing]") {
    const ImportResult result = parse(onePart(
        // Measure 1 (divisions = 480):
        // b0: positive attack only (60 -> played = 480 - 60 = 420)
        // b1: negative attack only (-45 -> played = 480 + 45 = 525)
        // b2: positive release only (120 -> played = 480 + 120 = 600)
        // b3: negative release only (-100 -> played = 480 - 100 = 380)
        R"(<note attack="60"><pitch><step>C</step><octave>4</octave></pitch>)"
        R"(<duration>480</duration><voice>1</voice><type>quarter</type></note>)"
        R"(<note attack="-45"><pitch><step>D</step><octave>4</octave></pitch>)"
        R"(<duration>480</duration><voice>1</voice><type>quarter</type></note>)"
        R"(<note release="120"><pitch><step>E</step><octave>4</octave></pitch>)"
        R"(<duration>480</duration><voice>1</voice><type>quarter</type></note>)"
        R"(<note release="-100"><pitch><step>F</step><octave>4</octave></pitch>)"
        R"(<duration>480</duration><voice>1</voice><type>quarter</type></note>)"
        R"(</measure><measure number="2">)"
        // Measure 2: equal attack and release shifts whole note with playedLength == 0
        R"(<note attack="90" release="90"><pitch><step>G</step><octave>4</octave></pitch>)"
        R"(<duration>1920</duration><voice>1</voice><type>whole</type></note>)"
        R"(</measure><measure number="3">)"
        // Measure 3: equal negative attack and release shifts whole note with playedLength == 0,
        // and measure 4 tests unequal attack + release on a half note + plain half note
        R"(<note attack="-90" release="-90"><pitch><step>A</step><octave>4</octave></pitch>)"
        R"(<duration>1920</duration><voice>1</voice><type>whole</type></note>)"
        R"(</measure><measure number="4">)"
        R"(<note attack="30" release="-60"><pitch><step>B</step><octave>4</octave></pitch>)"
        R"(<duration>960</duration><voice>1</voice><type>half</type></note>)"
        R"(<note><pitch><step>C</step><octave>5</octave></pitch>)"
        R"(<duration>960</duration><voice>1</voice><type>half</type></note>)",
        480));

    CHECK(result.warnings.empty());
    checkCleanRoundTrip(result.song);

    CHECK(noteOf(result.song, 0, 0).effects.timing ==
          NoteTiming{.startOffset = 60, .playedLength = 420});
    CHECK(noteOf(result.song, 0, 1).effects.timing ==
          NoteTiming{.startOffset = -45, .playedLength = 525});
    CHECK(noteOf(result.song, 0, 2).effects.timing ==
          NoteTiming{.startOffset = 0, .playedLength = 600});
    CHECK(noteOf(result.song, 0, 3).effects.timing ==
          NoteTiming{.startOffset = 0, .playedLength = 380});

    CHECK(noteOf(result.song, 1, 0).effects.timing ==
          NoteTiming{.startOffset = 90, .playedLength = 0});
    CHECK(noteOf(result.song, 2, 0).effects.timing ==
          NoteTiming{.startOffset = -90, .playedLength = 0});

    CHECK(noteOf(result.song, 3, 0).effects.timing ==
          NoteTiming{.startOffset = 30, .playedLength = 870});
    CHECK(noteOf(result.song, 3, 1).effects.timing == NoteTiming{});
}

TEST_CASE("MusicXML: attack and release scale across varying divisions and fractional values",
          "[io][musicxml][timing]") {
    const ImportResult result = parse(onePart(
        // Measure 1 (divisions = 24 -> 1 division = 20 ticks):
        // attack = 3 -> +60; release = -1.5 -> -30; quarter (480) -> playedLength = 390
        // Measure 2 (divisions = 960 -> 1 division = 0.5 ticks):
        // attack = -25 -> llround(-12.5) = -13; release = 11 -> llround(5.5) = 6; playedLength =
        // 499 attack = 0 release = 0 -> NoteTiming{}
        R"(<note attack="3" release="-1.5"><pitch><step>C</step><octave>4</octave></pitch>)"
        R"(<duration>24</duration><voice>1</voice><type>quarter</type></note>)"
        R"(<note attack=" +1.25 "><pitch><step>D</step><octave>4</octave></pitch>)"
        R"(<duration>24</duration><voice>1</voice><type>quarter</type></note>)"
        R"(<note><rest/><duration>48</duration><voice>1</voice><type>half</type></note>)"
        R"(</measure><measure number="2"><attributes><divisions>960</divisions></attributes>)"
        R"(<note attack="-25" release="11"><pitch><step>E</step><octave>4</octave></pitch>)"
        R"(<duration>960</duration><voice>1</voice><type>quarter</type></note>)"
        R"(<note attack="0" release="0"><pitch><step>F</step><octave>4</octave></pitch>)"
        R"(<duration>960</duration><voice>1</voice><type>quarter</type></note>)"
        R"(<note><rest/><duration>1920</duration><voice>1</voice><type>half</type></note>)",
        24));

    CHECK(result.warnings.empty());
    checkCleanRoundTrip(result.song);

    CHECK(noteOf(result.song, 0, 0).effects.timing ==
          NoteTiming{.startOffset = 60, .playedLength = 390});
    CHECK(noteOf(result.song, 0, 1).effects.timing ==
          NoteTiming{.startOffset = 25, .playedLength = 455});
    CHECK(noteOf(result.song, 1, 0).effects.timing ==
          NoteTiming{.startOffset = -13, .playedLength = 499});
    CHECK(noteOf(result.song, 1, 1).effects.timing == NoteTiming{});
}

TEST_CASE("MusicXML: clamps extreme timing values and ignores malformed, grace, and rest timing",
          "[io][musicxml][timing]") {
    const ImportResult result = parse(onePart(
        // Extreme positive / negative clamping (including 1e308 without UB):
        R"(<note attack="10000"><pitch><step>C</step><octave>4</octave></pitch>)"
        R"(<duration>480</duration><voice>1</voice><type>quarter</type></note>)"
        R"(<note attack="-10000"><pitch><step>D</step><octave>4</octave></pitch>)"
        R"(<duration>480</duration><voice>1</voice><type>quarter</type></note>)"
        R"(<note release="100000"><pitch><step>E</step><octave>4</octave></pitch>)"
        R"(<duration>480</duration><voice>1</voice><type>quarter</type></note>)"
        R"(<note release="-10000"><pitch><step>F</step><octave>4</octave></pitch>)"
        R"(<duration>480</duration><voice>1</voice><type>quarter</type></note>)"
        R"(</measure><measure number="2">)"
        R"(<note attack="1e308" release="-1e308"><pitch><step>G</step><octave>4</octave></pitch>)"
        R"(<duration>480</duration><voice>1</voice><type>quarter</type></note>)"
        R"(<note attack="-1e308" release="1e308"><pitch><step>A</step><octave>4</octave></pitch>)"
        R"(<duration>480</duration><voice>1</voice><type>quarter</type></note>)"
        // Grace notes, rests, and pitchless notes ignore attack/release:
        R"(<note attack="40" release="80"><grace slash="yes"/>)"
        R"(<pitch><step>B</step><octave>4</octave></pitch><voice>1</voice><type>eighth</type></note>)"
        R"(<note attack="NaN" release="Inf"><pitch><step>C</step><octave>5</octave></pitch>)"
        R"(<duration>480</duration><voice>1</voice><type>quarter</type></note>)"
        R"(<note attack="12px" release=""><rest/>)"
        R"(<duration>480</duration><voice>1</voice><type>quarter</type></note>)"
        R"(</measure><measure number="3">)"
        // Malformed attributes ignored cleanly:
        R"(<note attack="" release="   "><pitch><step>D</step><octave>5</octave></pitch>)"
        R"(<duration>480</duration><voice>1</voice><type>quarter</type></note>)"
        R"(<note attack="bad" release="12ms"><pitch><step>E</step><octave>5</octave></pitch>)"
        R"(<duration>480</duration><voice>1</voice><type>quarter</type></note>)"
        R"(<note attack="1e309" release="-Inf"><pitch><step>F</step><octave>5</octave></pitch>)"
        R"(<duration>480</duration><voice>1</voice><type>quarter</type></note>)"
        // Pitchless note treated as rest ignores timing:
        R"(<note attack="20" release="30"><duration>480</duration><voice>1</voice><type>quarter</type></note>)",
        480));

    CHECK(result.warnings.empty());
    checkCleanRoundTrip(result.song);

    CHECK(noteOf(result.song, 0, 0).effects.timing ==
          NoteTiming{.startOffset = NoteTiming::kMaxStartOffset, .playedLength = 1});
    CHECK(noteOf(result.song, 0, 1).effects.timing ==
          NoteTiming{.startOffset = -NoteTiming::kMaxStartOffset, .playedLength = 480 + 7680});
    CHECK(noteOf(result.song, 0, 2).effects.timing ==
          NoteTiming{.startOffset = 0, .playedLength = NoteTiming::kMaxLength});
    CHECK(noteOf(result.song, 0, 3).effects.timing ==
          NoteTiming{.startOffset = 0, .playedLength = 1});

    CHECK(noteOf(result.song, 1, 0).effects.timing ==
          NoteTiming{.startOffset = NoteTiming::kMaxStartOffset, .playedLength = 1});
    CHECK(noteOf(result.song, 1, 1).effects.timing ==
          NoteTiming{.startOffset = -NoteTiming::kMaxStartOffset,
                     .playedLength = NoteTiming::kMaxLength});
    const auto& m1b2 = voiceOf(result.song, 0, 0, 1).beats.at(2);
    REQUIRE(m1b2.graces.size() == 1);
    CHECK(m1b2.graces[0].notes[0].effects.timing == NoteTiming{});
    CHECK(m1b2.notes[0].effects.timing == NoteTiming{});
    CHECK(voiceOf(result.song, 0, 0, 1).beats.at(3).isRest());

    CHECK(noteOf(result.song, 2, 0).effects.timing == NoteTiming{});
    CHECK(noteOf(result.song, 2, 1).effects.timing == NoteTiming{});
    CHECK(noteOf(result.song, 2, 2).effects.timing == NoteTiming{});
    CHECK(voiceOf(result.song, 0, 0, 2).beats.at(3).isRest());
}

TEST_CASE("MusicXML: tied chains preserve timing on attack note and keep continuations default",
          "[io][musicxml][timing]") {
    const ImportResult result = parse(onePart(
        // Measure 1:
        // Chain 1 (within measure): C4 quarter (attack=60) tied to C4 quarter (release=-30)
        // -> total 960, startOffset=60, playedLength=870
        // Chain 2 (starts in m1, ends in m2): D4 half (attack=-40) tied to D4 half in m2 (no
        // release) -> total 1920, startOffset=-40, playedLength=1960
        R"(<note attack="60"><pitch><step>C</step><octave>4</octave></pitch>)"
        R"(<duration>480</duration><tie type="start"/><voice>1</voice><type>quarter</type>)"
        R"(<notations><tied type="start"/></notations></note>)"
        R"(<note attack="999" release="-30"><pitch><step>C</step><octave>4</octave></pitch>)"
        R"(<duration>480</duration><tie type="stop"/><voice>1</voice><type>quarter</type>)"
        R"(<notations><tied type="stop"/></notations></note>)"
        R"(<note attack="-40"><pitch><step>D</step><octave>4</octave></pitch>)"
        R"(<duration>960</duration><tie type="start"/><voice>1</voice><type>half</type>)"
        R"(<notations><tied type="start"/></notations></note>)"
        R"(</measure><measure number="2">)"
        R"(<note><pitch><step>D</step><octave>4</octave></pitch>)"
        R"(<duration>960</duration><tie type="stop"/><voice>1</voice><type>half</type>)"
        R"(<notations><tied type="stop"/></notations></note>)"
        // Chain 3 (3-note chain across m2->m3, release-only on final note, spurious attack on mid):
        R"(<note><pitch><step>E</step><octave>4</octave></pitch>)"
        R"(<duration>480</duration><tie type="start"/><voice>1</voice><type>quarter</type></note>)"
        R"(<note attack="88" release="88"><pitch><step>E</step><octave>4</octave></pitch>)"
        R"(<duration>480</duration><tie type="stop"/><tie type="start"/><voice>1</voice>)"
        R"(<type>quarter</type><notations><tied type="stop"/><tied type="start"/></notations></note>)"
        R"(</measure><measure number="3">)"
        R"(<note release="120"><pitch><step>E</step><octave>4</octave></pitch>)"
        R"(<duration>480</duration><voice>1</voice><type>quarter</type>)"
        R"(<notations><tied type="stop"/></notations></note>)"
        // Chain 4 (m3->m4, equal attack on start and release on end -> playedLength == 0):
        R"(<note attack="75"><pitch><step>F</step><octave>4</octave></pitch>)"
        R"(<duration>1440</duration><tie type="start"/><voice>1</voice><type>half</type><dot/></note>)"
        R"(</measure><measure number="4">)"
        R"(<note release="75"><pitch><step>F</step><octave>4</octave></pitch>)"
        R"(<duration>480</duration><tie type="stop"/><voice>1</voice><type>quarter</type></note>)"
        R"(<note><rest/><duration>1440</duration><voice>1</voice><type>half</type><dot/></note>)",
        480));

    CHECK(result.warnings.empty());
    checkCleanRoundTrip(result.song);

    // Chain 1
    CHECK(noteOf(result.song, 0, 0).effects.timing ==
          NoteTiming{.startOffset = 60, .playedLength = 870});
    CHECK(noteOf(result.song, 0, 1).effects.tiedFromPrevious);
    CHECK(noteOf(result.song, 0, 1).effects.timing == NoteTiming{});

    // Chain 2 (attack-only across measure boundary)
    CHECK(noteOf(result.song, 0, 2).effects.timing ==
          NoteTiming{.startOffset = -40, .playedLength = 1960});
    CHECK(noteOf(result.song, 1, 0).effects.tiedFromPrevious);
    CHECK(noteOf(result.song, 1, 0).effects.timing == NoteTiming{});

    // Chain 3 (3-note chain, release-only on final note, mid attack/release ignored)
    CHECK(noteOf(result.song, 1, 1).effects.timing ==
          NoteTiming{.startOffset = 0, .playedLength = 1560});
    CHECK(noteOf(result.song, 1, 2).effects.tiedFromPrevious);
    CHECK(noteOf(result.song, 1, 2).effects.timing == NoteTiming{});
    CHECK(noteOf(result.song, 2, 0).effects.tiedFromPrevious);
    CHECK(noteOf(result.song, 2, 0).effects.timing == NoteTiming{});

    // Chain 4 (equal attack on start and release on end across barline -> playedLength == 0)
    CHECK(noteOf(result.song, 2, 1).effects.timing ==
          NoteTiming{.startOffset = 75, .playedLength = 0});
    CHECK(noteOf(result.song, 3, 0).effects.tiedFromPrevious);
    CHECK(noteOf(result.song, 3, 0).effects.timing == NoteTiming{});
}

TEST_CASE("MusicXML: tied chords, split notes, and orphan ties keep NoteTiming invariants",
          "[io][musicxml][timing]") {
    const ImportResult splitsAndChords = parse(onePart(
        // Measure 1 (divisions = 4 -> 1 division = 120 ticks):
        // Split note without <type> (duration=5 -> Quarter + Sixteenth = 600 ticks):
        // attack = 0.25 (+30 ticks), release = -0.125 (-15 ticks) -> playedLength = 555
        R"(<note attack="0.25" release="-0.125"><pitch><step>C</step><octave>4</octave></pitch>)"
        R"(<duration>5</duration><voice>1</voice></note>)"
        // Chord (beat 2..3) tied across beat 3..4 with distinct timing per chord tone:
        R"(<note attack="0.5"><pitch><step>E</step><octave>4</octave></pitch>)"
        R"(<duration>3</duration><tie type="start"/><voice>1</voice><type>eighth</type><dot/></note>)"
        R"(<note attack="-0.25"><chord/><pitch><step>G</step><octave>4</octave></pitch>)"
        R"(<duration>3</duration><tie type="start"/><voice>1</voice><type>eighth</type><dot/></note>)"
        R"(<note release="0.5"><pitch><step>E</step><octave>4</octave></pitch>)"
        R"(<duration>4</duration><tie type="stop"/><voice>1</voice><type>quarter</type></note>)"
        R"(<note release="-0.5"><chord/><pitch><step>G</step><octave>4</octave></pitch>)"
        R"(<duration>4</duration><tie type="stop"/><voice>1</voice><type>quarter</type></note>)"
        // Whole note split mid-beat by <harmony> offset=8 in measure 2:
        R"(</measure><measure number="2">)"
        R"(<harmony><root><root-step>C</root-step></root><kind>major</kind><offset>8</offset></harmony>)"
        R"(<note attack="0.5" release="-0.25"><pitch><step>C</step><octave>5</octave></pitch>)"
        R"(<duration>16</duration><voice>1</voice><type>whole</type></note>)",
        4));

    CHECK(splitsAndChords.warnings.empty());
    checkCleanRoundTrip(splitsAndChords.song);

    // Split duration=5 (Quarter 480 + Sixteenth 120 = 600 ticks)
    CHECK(noteOf(splitsAndChords.song, 0, 0).effects.timing ==
          NoteTiming{.startOffset = 30, .playedLength = 555});
    CHECK(noteOf(splitsAndChords.song, 0, 1).effects.tiedFromPrevious);
    CHECK(noteOf(splitsAndChords.song, 0, 1).effects.timing == NoteTiming{});

    // Tied chord (dotted eighth 360 + quarter 480 = 840 ticks)
    CHECK(noteOf(splitsAndChords.song, 0, 2, 0).effects.timing ==
          NoteTiming{.startOffset = 60, .playedLength = 0});
    CHECK(noteOf(splitsAndChords.song, 0, 2, 1).effects.timing ==
          NoteTiming{.startOffset = -30, .playedLength = 840 - 60 + 30});
    CHECK(noteOf(splitsAndChords.song, 0, 3, 0).effects.tiedFromPrevious);
    CHECK(noteOf(splitsAndChords.song, 0, 3, 0).effects.timing == NoteTiming{});
    CHECK(noteOf(splitsAndChords.song, 0, 3, 1).effects.tiedFromPrevious);
    CHECK(noteOf(splitsAndChords.song, 0, 3, 1).effects.timing == NoteTiming{});

    // Whole note split by mid-beat chord symbol keeps attack=60, release=-30 -> playedLength=1830
    CHECK(noteOf(splitsAndChords.song, 1, 0).effects.timing ==
          NoteTiming{.startOffset = 60, .playedLength = 1830});
    CHECK(noteOf(splitsAndChords.song, 1, 1).effects.tiedFromPrevious);
    CHECK(noteOf(splitsAndChords.song, 1, 1).effects.timing == NoteTiming{});

    // Orphan tiedFromPrevious note ignores both attack and release and keeps NoteTiming{}.
    const ImportResult orphan = parse(onePart(
        R"(<note attack="60" release="-30"><pitch><step>C</step><octave>4</octave></pitch>)"
        R"(<duration>1920</duration><tie type="stop"/><voice>1</voice><type>whole</type></note>)",
        480));
    CHECK(orphan.warnings.empty());
    CHECK(noteOf(orphan.song, 0, 0).effects.tiedFromPrevious);
    CHECK(noteOf(orphan.song, 0, 0).effects.timing == NoteTiming{});
    CHECK(core::malformation(orphan.song).value_or("") == "");
}

TEST_CASE("MusicXML: percussion, multi-staff, merged standard+TAB, and MXL preserve timing",
          "[io][musicxml][timing]") {
    // 1. Percussion part
    const ImportResult drums = parse(
        R"(<score-partwise version="4.0"><part-list>)"
        R"(<score-part id="P1"><part-name>Drums</part-name>)"
        R"(<score-instrument id="P1-I1"><instrument-name>Kick</instrument-name></score-instrument>)"
        R"(<midi-instrument id="P1-I1"><midi-unpitched>36</midi-unpitched></midi-instrument>)"
        R"(</score-part></part-list><part id="P1"><measure number="1"><attributes>)"
        R"(<divisions>480</divisions><time><beats>4</beats><beat-type>4</beat-type></time>)"
        R"(<clef><sign>percussion</sign><line>2</line></clef></attributes>)"
        R"(<note attack="18" release="-120"><unpitched><display-step>F</display-step>)"
        R"(<display-octave>4</display-octave></unpitched><duration>480</duration>)"
        R"(<instrument id="P1-I1"/><voice>1</voice><type>quarter</type></note>)"
        R"(<note><rest/><duration>1440</duration><voice>1</voice><type>half</type><dot/></note>)"
        R"(</measure></part></score-partwise>)");
    CHECK(drums.warnings.empty());
    checkCleanRoundTrip(drums.song);
    CHECK(noteOf(drums.song, 0, 0).effects.timing ==
          NoteTiming{.startOffset = 18, .playedLength = 342});

    // 2. Multi-staff piano with independent staff timing and cross-measure ties
    const ImportResult piano = parse(
        R"(<score-partwise version="4.0"><part-list>)"
        R"(<score-part id="P1"><part-name>Piano</part-name></score-part>)"
        R"(</part-list><part id="P1"><measure number="1"><attributes>)"
        R"(<divisions>480</divisions><time><beats>4</beats><beat-type>4</beat-type></time>)"
        R"(<staves>2</staves><clef number="1"><sign>G</sign><line>2</line></clef>)"
        R"(<clef number="2"><sign>F</sign><line>4</line></clef></attributes>)"
        R"(<note attack="20"><pitch><step>C</step><octave>5</octave></pitch>)"
        R"(<duration>1920</duration><tie type="start"/><voice>1</voice><type>whole</type><staff>1</staff></note>)"
        R"(<backup><duration>1920</duration></backup>)"
        R"(<note attack="-30" release="-60"><pitch><step>C</step><octave>3</octave></pitch>)"
        R"(<duration>1920</duration><voice>2</voice><type>whole</type><staff>2</staff></note>)"
        R"(</measure><measure number="2">)"
        R"(<note release="40"><pitch><step>C</step><octave>5</octave></pitch>)"
        R"(<duration>1920</duration><tie type="stop"/><voice>1</voice><type>whole</type><staff>1</staff></note>)"
        R"(<backup><duration>1920</duration></backup>)"
        R"(<note><rest/><duration>1920</duration><voice>2</voice><type>whole</type><staff>2</staff></note>)"
        R"(</measure></part></score-partwise>)");
    CHECK(piano.warnings.empty());
    checkCleanRoundTrip(piano.song);
    CHECK(noteOf(piano.song, 0, 0, 0, 0, 0).effects.timing ==
          NoteTiming{.startOffset = 20, .playedLength = 3840 + 40 - 20});
    CHECK(noteOf(piano.song, 1, 0, 0, 0, 0).effects.tiedFromPrevious);
    CHECK(noteOf(piano.song, 1, 0, 0, 0, 0).effects.timing == NoteTiming{});
    CHECK(noteOf(piano.song, 0, 0, 0, 1, 0).effects.timing ==
          NoteTiming{.startOffset = -30, .playedLength = 1920 - 60 + 30});

    // 3. Standard + TAB merged staff: TAB single-note timing + TAB continuation release
    const std::string guitarXml =
        R"(<score-partwise version="4.0"><part-list>)"
        R"(<score-part id="P1"><part-name>Guitar</part-name></score-part>)"
        R"(</part-list><part id="P1"><measure number="1"><attributes>)"
        R"(<divisions>480</divisions><time><beats>4</beats><beat-type>4</beat-type></time>)"
        R"(<staves>2</staves><clef number="1"><sign>G</sign><line>2</line></clef>)"
        R"(<clef number="2"><sign>TAB</sign><line>5</line></clef>)"
        R"(<staff-details number="2"><staff-lines>6</staff-lines>)"
        R"(<staff-tuning line="1"><tuning-step>E</tuning-step><tuning-octave>2</tuning-octave></staff-tuning>)"
        R"(<staff-tuning line="2"><tuning-step>A</tuning-step><tuning-octave>2</tuning-octave></staff-tuning>)"
        R"(<staff-tuning line="3"><tuning-step>D</tuning-step><tuning-octave>3</tuning-octave></staff-tuning>)"
        R"(<staff-tuning line="4"><tuning-step>G</tuning-step><tuning-octave>3</tuning-octave></staff-tuning>)"
        R"(<staff-tuning line="5"><tuning-step>B</tuning-step><tuning-octave>3</tuning-octave></staff-tuning>)"
        R"(<staff-tuning line="6"><tuning-step>E</tuning-step><tuning-octave>4</tuning-octave></staff-tuning>)"
        R"(</staff-details></attributes>)"
        // Beat 0: standard plain, TAB has attack=25 release=-15
        R"(<note><pitch><step>E</step><octave>4</octave></pitch><duration>480</duration>)"
        R"(<voice>1</voice><type>quarter</type><staff>1</staff></note>)"
        // Beat 1..2: tied chain where standard beat 1 has attack=30 and TAB beat 2 has release=-10
        R"(<note attack="30"><pitch><step>B</step><octave>3</octave></pitch><duration>480</duration>)"
        R"(<tie type="start"/><voice>1</voice><type>quarter</type><staff>1</staff></note>)"
        R"(<note><pitch><step>B</step><octave>3</octave></pitch><duration>480</duration>)"
        R"(<tie type="stop"/><voice>1</voice><type>quarter</type><staff>1</staff></note>)"
        R"(<note><rest/><duration>480</duration><voice>1</voice><type>quarter</type><staff>1</staff></note>)"
        R"(<backup><duration>1920</duration></backup>)"
        R"(<note attack="25" release="-15"><pitch><step>E</step><octave>4</octave></pitch><duration>480</duration>)"
        R"(<voice>2</voice><type>quarter</type><staff>2</staff><notations><technical>)"
        R"(<string>1</string><fret>0</fret></technical></notations></note>)"
        R"(<note><pitch><step>B</step><octave>3</octave></pitch><duration>480</duration>)"
        R"(<tie type="start"/><voice>2</voice><type>quarter</type><staff>2</staff><notations><technical>)"
        R"(<string>2</string><fret>0</fret></technical></notations></note>)"
        R"(<note release="-10"><pitch><step>B</step><octave>3</octave></pitch><duration>480</duration>)"
        R"(<tie type="stop"/><voice>2</voice><type>quarter</type><staff>2</staff><notations><technical>)"
        R"(<string>2</string><fret>0</fret></technical></notations></note>)"
        R"(<note><rest/><duration>480</duration><voice>2</voice><type>quarter</type><staff>2</staff></note>)"
        R"(</measure></part></score-partwise>)";

    const ImportResult guitar = parse(guitarXml);
    CHECK(guitar.warnings.empty());
    checkCleanRoundTrip(guitar.song);
    CHECK(noteOf(guitar.song, 0, 0).effects.timing ==
          NoteTiming{.startOffset = 25, .playedLength = 440});
    CHECK(noteOf(guitar.song, 0, 1).effects.timing ==
          NoteTiming{.startOffset = 30, .playedLength = 920});
    CHECK(noteOf(guitar.song, 0, 2).effects.tiedFromPrevious);
    CHECK(noteOf(guitar.song, 0, 2).effects.timing == NoteTiming{});

    // 4. Compressed .mxl archive produces identical Song
    const std::vector<std::uint8_t> mxlBytes = zipOf({
        {"META-INF/container.xml",
         R"(<?xml version="1.0" encoding="UTF-8"?>)"
         R"(<container><rootfiles><rootfile full-path="score.musicxml" )"
         R"(media-type="application/vnd.recordare.musicxml+xml"/></rootfiles></container>)"},
        {"score.musicxml", guitarXml},
    });
    const auto mxl = importMusicXmlBytes(mxlBytes);
    REQUIRE(mxl.has_value());
    CHECK(mxl->song == guitar.song);
}

TEST_CASE("MusicXML: imported attack and release drive audio::Sequence onset and duration",
          "[io][musicxml][timing]") {
    // At 120 BPM: 1 quarter = 0.5 s = 480 ticks (1 tick = 1/960 s).
    // Beat 0 (written 0.0 s, quarter): attack=240 -> start=0.25 s, end=0.50 s.
    // Beat 1 (written 0.5 s, quarter): attack=-120 release=2400 -> start=0.375 s, end=3.50 s (past
    // written 2.0 s measure end).
    const ImportResult result = parse(onePart(
        R"(<direction placement="above"><direction-type><metronome>)"
        R"(<beat-unit>quarter</beat-unit><per-minute>120</per-minute>)"
        R"(</metronome></direction-type><sound tempo="120"/></direction>)"
        R"(<note attack="240"><pitch><step>C</step><octave>4</octave></pitch>)"
        R"(<duration>480</duration><voice>1</voice><type>quarter</type></note>)"
        R"(<note attack="-120" release="2400"><pitch><step>D</step><octave>4</octave></pitch>)"
        R"(<duration>480</duration><voice>1</voice><type>quarter</type></note>)"
        R"(<note><rest/><duration>960</duration><voice>1</voice><type>half</type></note>)",
        480));

    CHECK(result.warnings.empty());
    const audio::Sequence seq(result.song);
    REQUIRE(seq.notes().size() == 2);
    CHECK_THAT(seq.duration(), WithinAbs(3.5, 1e-9));

    // Notes in Sequence are ordered by played start: 0.25 s (C4=60) then 0.375 s (D4=62).
    CHECK(seq.notes()[0].key == 60);
    CHECK(seq.notes()[0].timingOverride == NoteTiming{.startOffset = 240, .playedLength = 240});
    CHECK_THAT(seq.notes()[0].start, WithinAbs(0.25, 1e-9));
    CHECK_THAT(seq.notes()[0].end, WithinAbs(0.50, 1e-9));

    CHECK(seq.notes()[1].key == 62);
    CHECK(seq.notes()[1].timingOverride == NoteTiming{.startOffset = -120, .playedLength = 3000});
    CHECK_THAT(seq.notes()[1].start, WithinAbs(0.375, 1e-9));
    CHECK_THAT(seq.notes()[1].end, WithinAbs(3.50, 1e-9));

    const auto events = seq.events();
    const auto findEvent = [&](audio::EventKind kind, int key) {
        return std::ranges::find_if(events, [kind, key](const audio::NoteEvent& ev) {
            return ev.kind == kind && ev.note.key == key;
        });
    };
    const auto dOn = findEvent(audio::EventKind::NoteOn, 62);
    const auto dOff = findEvent(audio::EventKind::NoteOff, 62);
    REQUIRE(dOn != events.end());
    REQUIRE(dOff != events.end());
    CHECK_THAT(dOn->time, WithinAbs(0.375, 1e-9));
    CHECK_THAT(dOff->time, WithinAbs(3.50, 1e-9));
}

TEST_CASE(
    "MusicXML: export writes attack and release for single notes, ties, and multi-staff songs",
    "[io][musicxml][timing]") {
    using ghostnote::io::exportMusicXml;
    using ghostnote::io::ExportResult;

    auto roundTrip = [](const core::Song& song, bool compressed = false) {
        const ExportResult exported =
            exportMusicXml(song, {.compressed = compressed, .threads = 1});
        CHECK(exported.warnings.empty());
        const auto imported = importMusicXmlBytes(std::span<const std::uint8_t>{
            reinterpret_cast<const std::uint8_t*>(exported.data.data()), exported.data.size()});
        REQUIRE(imported.has_value());
        CHECK(imported->warnings.empty());
        return std::make_pair(exported.data, std::move(imported->song));
    };

    // 1. Default NoteTiming emits neither attack nor release; single-note combinations round-trip.
    {
        core::Song song;
        song.addTrack(core::Track(
            "Lead", core::Instrument{.name = "Lead", .kind = core::InstrumentKind::Pitched},
            {core::Staff(core::Clef::Treble)}));
        song.appendMeasures(2);
        auto& staff = song.track(0).staff(0);
        auto makeNote = [](core::Step step, int octave, NoteTiming timing) {
            core::Note n{.pitch = {step, 0, octave}};
            n.effects.timing = timing;
            return n;
        };
        // Measure 0: default (0,0), startOffset only (+90,0) -> shifts whole duration, playedLength
        // only (0,200), both (-17,481) -> fractional divisions=1 in XML.
        staff.measure(0).voices[0].beats = {
            core::Beat{.duration = core::Duration(core::NoteValue::Quarter),
                       .notes = {makeNote(core::Step::C, 4, {})}},
            core::Beat{.duration = core::Duration(core::NoteValue::Quarter),
                       .notes = {makeNote(core::Step::D, 4, {.startOffset = 90})}},
            core::Beat{.duration = core::Duration(core::NoteValue::Quarter),
                       .notes = {makeNote(core::Step::E, 4, {.playedLength = 200})}},
            core::Beat{
                .duration = core::Duration(core::NoteValue::Quarter),
                .notes = {makeNote(core::Step::F, 4, {.startOffset = -17, .playedLength = 481})}},
        };
        // Measure 1: combined earlier start & shorter release, plus equal start & written-matching
        // release (playedLength = 420 -> release == 0 so omitted).
        staff.measure(1).voices[0].beats = {
            core::Beat{
                .duration = core::Duration(core::NoteValue::Quarter),
                .notes = {makeNote(core::Step::G, 4, {.startOffset = 60, .playedLength = 420})}},
            core::Beat{
                .duration = core::Duration(core::NoteValue::Quarter),
                .notes = {makeNote(core::Step::A, 4, {.startOffset = -45, .playedLength = 525})}},
            core::Beat{
                .duration = core::Duration(core::NoteValue::Half),
                .notes = {makeNote(core::Step::B, 4, {.startOffset = 30, .playedLength = 870})}},
        };

        const auto [xml, back] = roundTrip(song);
        // Plain C4 first note should not emit attack= or release=.
        const auto firstNoteEnd = xml.find("</note>");
        REQUIRE(firstNoteEnd != std::string::npos);
        CHECK(xml.substr(0, firstNoteEnd).find("attack=") == std::string::npos);
        CHECK(xml.substr(0, firstNoteEnd).find("release=") == std::string::npos);

        CHECK(noteOf(back, 0, 0).effects.timing == NoteTiming{});
        CHECK(noteOf(back, 0, 1).effects.timing ==
              NoteTiming{.startOffset = 90, .playedLength = 0});
        CHECK(noteOf(back, 0, 2).effects.timing ==
              NoteTiming{.startOffset = 0, .playedLength = 200});
        CHECK(noteOf(back, 0, 3).effects.timing ==
              NoteTiming{.startOffset = -17, .playedLength = 481});
        CHECK(noteOf(back, 1, 0).effects.timing ==
              NoteTiming{.startOffset = 60, .playedLength = 420});
        CHECK(noteOf(back, 1, 1).effects.timing ==
              NoteTiming{.startOffset = -45, .playedLength = 525});
        CHECK(noteOf(back, 1, 2).effects.timing ==
              NoteTiming{.startOffset = 30, .playedLength = 870});
    }

    // 2. Tied chain across a barline + guitar TAB + MXL archive.
    {
        core::Song song;
        song.addTrack(core::Track::fromPreset(*core::findInstrumentPreset("electric-guitar")));
        song.appendMeasures(2);
        auto& staff = song.track(0).staff(0);
        const auto tuning = staff.tuning();
        REQUIRE(tuning.has_value());

        core::Note head{.pitch = {core::Step::E, 0, 4},
                        .position = core::FretPosition{.string = 1, .fret = 0}};
        head.effects.timing = {.startOffset = 25, .playedLength = 900};

        core::Note mid{.pitch = {core::Step::E, 0, 4},
                       .position = core::FretPosition{.string = 1, .fret = 0}};
        mid.effects.tiedFromPrevious = true;

        core::Note tail{.pitch = {core::Step::E, 0, 4},
                        .position = core::FretPosition{.string = 1, .fret = 0}};
        tail.effects.tiedFromPrevious = true;

        staff.measure(0).voices[0].beats = {
            core::Beat{.duration = core::Duration(core::NoteValue::Half), .notes = {head}},
            core::Beat{.duration = core::Duration(core::NoteValue::Half), .notes = {mid}},
        };
        staff.measure(1).voices[0].beats = {
            core::Beat{.duration = core::Duration(core::NoteValue::Half), .notes = {tail}},
            core::Beat{.duration = core::Duration(core::NoteValue::Half), .notes = {}},
        };

        const auto [mxlData, back] = roundTrip(song, true);
        (void)mxlData;
        // Total written length = 3/2 whole = 2880 ticks -> playedLength 900 survives on head only.
        CHECK(noteOf(back, 0, 0).effects.timing ==
              NoteTiming{.startOffset = 25, .playedLength = 900});
        CHECK(noteOf(back, 0, 1).effects.tiedFromPrevious);
        CHECK(noteOf(back, 0, 1).effects.timing == NoteTiming{});
        CHECK(noteOf(back, 1, 0).effects.tiedFromPrevious);
        CHECK(noteOf(back, 1, 0).effects.timing == NoteTiming{});
    }

    // 3. Percussion + multi-staff piano round-trip exact NoteTiming.
    {
        core::Song song;
        song.addTrack(core::Track::fromPreset(*core::findInstrumentPreset("drum-kit")));
        song.addTrack(core::Track::fromPreset(*core::findInstrumentPreset("piano")));
        song.appendMeasures(1);

        core::Note kick{.pitch = {core::Step::C, 0, 2}}; // MIDI 36
        kick.effects.timing = {.startOffset = 18, .playedLength = 342};
        song.track(0).staff(0).measure(0).voices[0].beats = {
            core::Beat{.duration = core::Duration(core::NoteValue::Quarter), .notes = {kick}},
            core::Beat{.duration = core::Duration(core::NoteValue::Half, 1), .notes = {}},
        };

        core::Note rh{.pitch = {core::Step::C, 0, 5}};
        rh.effects.timing = {.startOffset = 20, .playedLength = 1940};
        core::Note lh{.pitch = {core::Step::C, 0, 3}};
        lh.effects.timing = {.startOffset = -30, .playedLength = 1890};
        song.track(1).staff(0).measure(0).voices[0].beats = {
            core::Beat{.duration = core::Duration(core::NoteValue::Whole), .notes = {rh}},
        };
        song.track(1).staff(1).measure(0).voices[0].beats = {
            core::Beat{.duration = core::Duration(core::NoteValue::Whole), .notes = {lh}},
        };

        const auto [xml, back] = roundTrip(song);
        (void)xml;
        CHECK(voiceOf(back, 0, 0, 0).beats[0].notes[0].effects.timing ==
              NoteTiming{.startOffset = 18, .playedLength = 342});
        CHECK(voiceOf(back, 1, 0, 0).beats[0].notes[0].effects.timing ==
              NoteTiming{.startOffset = 20, .playedLength = 1940});
        CHECK(voiceOf(back, 1, 1, 0).beats[0].notes[0].effects.timing ==
              NoteTiming{.startOffset = -30, .playedLength = 1890});
    }
}
