// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/io/guitar_pro.hpp>
#include <ghostnote/io/midi.hpp>
#include <ghostnote/io/musicxml.hpp>
#include <ghostnote/io/native_format.hpp>
#include <ghostnote/io/open.hpp>
#include <ghostnote/io/text_tab.hpp>

#include "song_invariants.hpp"
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

namespace core = ghostnote::core;
using ghostnote::io::decodeNative;
using ghostnote::io::encodeNative;
using ghostnote::io::FormatError;
using ghostnote::io::importGpif;
using ghostnote::io::importGuitarPro;
using ghostnote::io::importMidi;
using ghostnote::io::importMusicXml;
using ghostnote::io::importTextTab;
using ghostnote::io::openExtensions;
using ghostnote::io::openFile;
using ghostnote::io::readSongJson;

namespace {

void requireNativeRoundTrip(const core::Song& song) {
    const std::vector<std::uint8_t> encoded = encodeNative(song);
    const auto decoded = decodeNative(encoded);
    if (!decoded) {
        FAIL(decoded.error().message);
    }
    CHECK(*decoded == song);
}

void putLe32(std::vector<std::uint8_t>& out, std::uint32_t value) {
    out.push_back(static_cast<std::uint8_t>(value & 0xFFU));
    out.push_back(static_cast<std::uint8_t>((value >> 8U) & 0xFFU));
    out.push_back(static_cast<std::uint8_t>((value >> 16U) & 0xFFU));
    out.push_back(static_cast<std::uint8_t>((value >> 24U) & 0xFFU));
}

void appendGp3ByteString(std::vector<std::uint8_t>& out, std::string_view text, std::size_t size) {
    const std::size_t len = std::min(text.size(), size);
    out.push_back(static_cast<std::uint8_t>(len));
    out.insert(out.end(), text.begin(), text.begin() + static_cast<std::ptrdiff_t>(len));
    out.resize(out.size() + (size - len), 0);
}

void appendGpIntByteString(std::vector<std::uint8_t>& out, std::string_view text) {
    putLe32(out, static_cast<std::uint32_t>(text.size() + 1));
    out.push_back(static_cast<std::uint8_t>(text.size()));
    out.insert(out.end(), text.begin(), text.end());
}

// Builds a minimal Guitar Pro 3 binary score with custom `songKey` and beat sequence.
std::vector<std::uint8_t> buildGp3(std::int32_t songKey,
                                   const std::vector<std::vector<std::uint8_t>>& beats) {
    std::vector<std::uint8_t> out;
    appendGp3ByteString(out, "FICHIER GUITAR PRO v3.00", 30);
    for (int i = 0; i < 8; ++i) {
        appendGpIntByteString(out, "");
    }
    putLe32(out, 0);   // notice lines
    out.push_back(0);  // triplet eighths flag
    putLe32(out, 120); // start bpm
    putLe32(out, static_cast<std::uint32_t>(songKey));
    out.resize(out.size() + 64 * 12, 0); // 64 MIDI channels
    putLe32(out, 1);                     // 1 measure
    putLe32(out, 1);                     // 1 track
    out.push_back(0);                    // measure 0 header flags

    // Track 0: 6-string standard guitar on port 1, channel 1.
    out.push_back(0); // flags
    appendGp3ByteString(out, "Guitar", 40);
    putLe32(out, 6);
    for (const int open : {64, 59, 55, 50, 45, 40, 0}) {
        putLe32(out, static_cast<std::uint32_t>(open));
    }
    putLe32(out, 1);  // port
    putLe32(out, 1);  // channel
    putLe32(out, 2);  // effect channel
    putLe32(out, 24); // fret count
    putLe32(out, 0);  // capo
    putLe32(out, 0);  // colour

    // Measure 0 (1 voice in GP3).
    putLe32(out, static_cast<std::uint32_t>(beats.size()));
    for (const auto& beat : beats) {
        out.insert(out.end(), beat.begin(), beat.end());
    }
    return out;
}

std::string midiBytes(std::initializer_list<int> values) {
    std::string out;
    for (const int v : values) {
        out.push_back(static_cast<char>(v));
    }
    return out;
}

std::string varLen(std::uint32_t value) {
    std::string groups(1, static_cast<char>(value & 0x7FU));
    while ((value >>= 7U) != 0) {
        groups.insert(groups.begin(), static_cast<char>((value & 0x7FU) | 0x80U));
    }
    return groups;
}

struct MidiEventSpec {
    std::int64_t tick = 0;
    std::string data;
};

std::string buildSmf(const std::vector<MidiEventSpec>& events) {
    std::string body;
    std::int64_t last = 0;
    for (const auto& event : events) {
        body += varLen(static_cast<std::uint32_t>(event.tick - last)) + event.data;
        last = event.tick;
    }
    body += midiBytes({0, 0xFF, 0x2F, 0});
    std::string out = midiBytes({'M', 'T', 'h', 'd', 0, 0, 0, 6, 0, 1, 0, 1, 0x01, 0xE0});
    const auto size = static_cast<std::uint32_t>(body.size());
    out += midiBytes({'M', 'T', 'r', 'k', static_cast<int>((size >> 24U) & 0xFFU),
                      static_cast<int>((size >> 16U) & 0xFFU),
                      static_cast<int>((size >> 8U) & 0xFFU), static_cast<int>(size & 0xFFU)});
    out += body;
    return out;
}

std::vector<std::uint8_t> bytesOf(std::string_view text) {
    return {reinterpret_cast<const std::uint8_t*>(text.data()),
            reinterpret_cast<const std::uint8_t*>(text.data()) + text.size()};
}

} // namespace

TEST_CASE("SEC-10: prime tuplets, extreme MusicXML divisions and .ghost offsets return FormatError",
          "[io][security][fraction]") {
    // 1. Prime tuplets in GP3 overflowing Fraction offset addition.
    std::vector<std::vector<std::uint8_t>> primeBeats;
    for (const int tuplet : {3, 5, 7, 11, 13, 17, 19, 23, 29, 31, 37, 41, 43, 47, 53, 59, 61}) {
        std::vector<std::uint8_t> beat;
        beat.push_back(0x20);                              // tuplet flag
        beat.push_back(static_cast<std::uint8_t>(-1));     // half note
        putLe32(beat, static_cast<std::uint32_t>(tuplet)); // actual
        beat.push_back(0x00);                              // no strings struck (rest)
        primeBeats.push_back(std::move(beat));
    }
    const auto gp3Overflow = importGuitarPro(buildGp3(0, primeBeats));
    CHECK_FALSE(gp3Overflow.has_value());

    // 2. MusicXML <divisions> outside 1..2^20 is refused, while 2^20 round-trips cleanly.
    const auto xmlWithDivisions = [](std::string_view divText) {
        return std::format(
            R"(<score-partwise version="4.0"><part-list><score-part id="P1"><part-name>P1</part-name></score-part></part-list><part id="P1"><measure number="1"><attributes><divisions>{}</divisions><time><beats>4</beats><beat-type>4</beat-type></time></attributes><note><pitch><step>C</step><octave>4</octave></pitch><duration>1</duration><type>quarter</type></note><sound tempo="120"/><direction><direction-type><words>x</words></direction-type></direction></measure></part></score-partwise>)",
            divText);
    };
    CHECK_FALSE(importMusicXml(xmlWithDivisions("0")).has_value());
    CHECK_FALSE(importMusicXml(xmlWithDivisions("-4")).has_value());
    CHECK_FALSE(importMusicXml(xmlWithDivisions("1048577")).has_value());
    CHECK_FALSE(importMusicXml(xmlWithDivisions("99999999999999")).has_value());
    CHECK_FALSE(importMusicXml(xmlWithDivisions("abc")).has_value());

    const auto maxDivOk = importMusicXml(xmlWithDivisions("1048576"));
    REQUIRE(maxDivOk.has_value());
    requireNativeRoundTrip(maxDivOk->song);

    // Changing <divisions> repeatedly within one measure to large primes overflows cleanly.
    std::string divSpam =
        R"(<score-partwise version="4.0"><part-list><score-part id="P1"><part-name>P1</part-name></score-part></part-list><part id="P1"><measure number="1"><attributes><time><beats>4</beats><beat-type>4</beat-type></time></attributes>)";
    for (const int div : {1048573, 1048571, 1048567, 1048549, 1048531}) {
        divSpam += std::format(
            R"(<attributes><divisions>{}</divisions></attributes><forward><duration>1</duration></forward>)",
            div);
    }
    divSpam += "</measure></part></score-partwise>";
    CHECK_FALSE(importMusicXml(divSpam).has_value());

    // 3. .ghost offsets with huge or negative denominators are refused.
    const auto ghostWithOffset = [](std::string_view offsetText) {
        return std::format(
            R"({{"format":"ghostnote","formatVersion":1,"measures":[{{"tempoChanges":[{{"bpm":120,"offset":"{}"}}]}}]}})",
            offsetText);
    };
    CHECK_FALSE(readSongJson(ghostWithOffset("1/4194305")).has_value());
    CHECK_FALSE(readSongJson(ghostWithOffset("1/9223372036854775807")).has_value());
    CHECK_FALSE(readSongJson(ghostWithOffset("1/-9223372036854775808")).has_value());
    CHECK_FALSE(readSongJson(ghostWithOffset("-1/4")).has_value());
    CHECK_FALSE(readSongJson(ghostWithOffset("1/0")).has_value());
    REQUIRE(readSongJson(ghostWithOffset("1/4194304")).has_value());
}

TEST_CASE("SEC-11: INT32_MIN GP3 key, INT32_MAX bend, and NaN/Inf floats import cleanly",
          "[io][security]") {
    // 1. GP3 INT32_MIN songKey + note bend with INT32_MAX position.
    std::vector<std::uint8_t> bendBeat;
    bendBeat.push_back(0x00); // beat flags
    bendBeat.push_back(0x00); // quarter note
    bendBeat.push_back(0x40); // string 1 struck
    bendBeat.push_back(0x28); // note flags: type/fret (0x20) + effects (0x08)
    bendBeat.push_back(0x01); // normal note
    bendBeat.push_back(0x00); // fret 0
    bendBeat.push_back(0x01); // effect flags: bend present
    bendBeat.push_back(0x01); // bend type
    putLe32(bendBeat, 100);   // highest value
    putLe32(bendBeat, 1);     // 1 bend point
    putLe32(bendBeat, static_cast<std::uint32_t>(std::numeric_limits<std::int32_t>::max()));
    putLe32(bendBeat, 100); // value -> 200 cents
    bendBeat.push_back(0);  // vibrato

    const auto gp3 =
        importGuitarPro(buildGp3(std::numeric_limits<std::int32_t>::min(), {bendBeat}));
    REQUIRE(gp3.has_value());
    CHECK(gp3->song.measureHeader(0).keySignature == core::KeySignature{});
    requireNativeRoundTrip(gp3->song);

    // 2. GPIF with NaN/Inf/1e308 floats and extreme <Transpose>.
    const std::string gpif = R"(<?xml version="1.0" encoding="utf-8"?>
<GPIF>
  <Score><Title><![CDATA[NaNTest]]></Title></Score>
  <MasterTrack>
    <Tracks>0</Tracks>
    <Automations>
      <Automation><Type>Tempo</Type><Linear>false</Linear><Bar>0</Bar><Position>NaN</Position><Value>140 2</Value></Automation>
      <Automation><Type>Tempo</Type><Linear>false</Linear><Bar>0</Bar><Position>Infinity</Position><Value>150 2</Value></Automation>
    </Automations>
  </MasterTrack>
  <Tracks>
    <Track id="0">
      <Name><![CDATA[Gtr]]></Name>
      <InstrumentSet><Name>Electric Guitar</Name><Type>electricGuitar</Type></InstrumentSet>
      <Transpose><Chromatic>500</Chromatic><Octave>100</Octave></Transpose>
      <Sounds><Sound><MIDI><Program>27</Program></MIDI></Sound></Sounds>
      <ChannelStrip>
        <Parameters>0 0 0 0 0 0 0 0 0 0 0 1e308 NaN</Parameters>
        <Automations>
          <Automation><Type>DSPParam_12</Type><Linear>false</Linear><Bar>0</Bar><Position>NaN</Position><Value>0.5</Value></Automation>
        </Automations>
      </ChannelStrip>
      <Staves><Staff><Properties>
        <Property name="Tuning"><Pitches>40 45 50 55 59 64</Pitches></Property>
      </Properties></Staff></Staves>
    </Track>
  </Tracks>
  <MasterBars><MasterBar><Key><AccidentalCount>0</AccidentalCount><Mode>Major</Mode></Key><Time>4/4</Time><Bars>0</Bars></MasterBar></MasterBars>
  <Bars><Bar id="0"><Clef>G2</Clef><Voices>0 -1 -1 -1</Voices></Bar></Bars>
  <Voices><Voice id="0"><Beats>0</Beats></Voice></Voices>
  <Beats><Beat id="0"><Rhythm ref="0"/><Notes>0</Notes></Beat></Beats>
  <Notes><Note id="0"><Properties>
    <Property name="String"><String>0</String></Property>
    <Property name="Fret"><Fret>2147483647</Fret></Property>
    <Property name="Midi"><Number>40</Number></Property>
    <Property name="BendOriginValue"><Float>1e308</Float></Property>
    <Property name="BendDestinationOffset"><Float>NaN</Float></Property>
    <Property name="HarmonicType"><HType>Natural</HType></Property>
    <Property name="HarmonicFret"><HFret>1e308</HFret></Property>
  </Properties></Note></Notes>
  <Rhythms><Rhythm id="0"><NoteValue>Whole</NoteValue></Rhythm></Rhythms>
</GPIF>)";
    const auto gp7 = importGpif(gpif);
    REQUIRE(gp7.has_value());
    CHECK(gp7->song.measureHeader(0).tempoChanges.empty());
    CHECK(gp7->song.track(0).instrument().writtenOffset == -core::kMidiMax);
    requireNativeRoundTrip(gp7->song);
}

TEST_CASE("SEC-12: MusicXML negative duration, MIDI retuning string mismatch, and non-UTF-8 text "
          "save and reopen",
          "[io][security]") {
    // 1. MusicXML negative <duration> on note, forward, backup before <sound tempo="90"/>.
    const std::string xml = R"(
<score-partwise version="4.0">
  <part-list><score-part id="P1"><part-name>Gtr</part-name></score-part></part-list>
  <part id="P1">
    <measure number="1">
      <attributes><divisions>4</divisions><time><beats>4</beats><beat-type>4</beat-type></time></attributes>
      <note><pitch><step>C</step><octave>4</octave></pitch><duration>-4</duration><type>quarter</type></note>
      <forward><duration>-4</duration></forward>
      <backup><duration>-4</duration></backup>
      <sound tempo="90"/>
      <note><pitch><step>D</step><octave>4</octave></pitch><duration>4</duration><type>quarter</type></note>
    </measure>
  </part>
</score-partwise>)";
    const auto mxml = importMusicXml(xml);
    REQUIRE(mxml.has_value());
    CHECK(mxml->song.startTempo().bpm() == 90.0);
    for (const auto& change : mxml->song.measureHeader(0).tempoChanges) {
        CHECK(change.offset >= core::Fraction(0));
    }
    requireNativeRoundTrip(mxml->song);

    // 2. MIDI tuning texts changing string count + non-UTF-8 Latin-1 byte in metadata & lyric.
    const auto meta = [](std::int64_t tick, int type, std::string_view text) {
        return MidiEventSpec{tick, midiBytes({0xFF, type}) +
                                       varLen(static_cast<std::uint32_t>(text.size())) +
                                       std::string(text)};
    };
    const auto smf = buildSmf({
        meta(0, 0x03, std::string("Track \xFF Name")),
        meta(0, 0x01, "tuning: E2 A2 D3 G3 B3 E4"),
        MidiEventSpec{0, midiBytes({0x90, 40, 80})},
        MidiEventSpec{480, midiBytes({0x80, 40, 0})},
        meta(1920, 0x01, "tuning: E1 A1 D2 G2"),
        meta(1920, 0x05, std::string("la\xFF")),
        MidiEventSpec{1920, midiBytes({0x90, 45, 80})},
        MidiEventSpec{2400, midiBytes({0x80, 45, 0})},
    });
    const auto midi = importMidi(bytesOf(smf));
    if (!midi) {
        FAIL(midi.error().message);
    }
    CHECK_FALSE(midi->song.track(0).staff(0).measure(1).tuning.hasValue());
    requireNativeRoundTrip(midi->song);

    // 2b. MIDI starting 4-string tuning then later 6-string tuning text across 6 channels.
    std::vector<MidiEventSpec> sixChanEvents{
        meta(0, 0x01, "tuning: E1 A1 D2 G2"),
    };
    for (int ch = 0; ch < 6; ++ch) {
        sixChanEvents.push_back({0, midiBytes({0x90 | ch, 40 + ch, 80})});
    }
    for (int ch = 0; ch < 6; ++ch) {
        sixChanEvents.push_back({480, midiBytes({0x80 | ch, 40 + ch, 0})});
    }
    sixChanEvents.push_back(meta(1920, 0x01, "tuning: E2 A2 D3 G3 B3 E4"));
    const auto midiSix = importMidi(bytesOf(buildSmf(sixChanEvents)));
    if (!midiSix) {
        FAIL(midiSix.error().message);
    }
    requireNativeRoundTrip(midiSix->song);

    // 3. validateImportedSong catches broken invariants directly.
    core::Song invalid;
    invalid.appendMeasures(1);
    invalid.measureHeader(0).tempoChanges.push_back(
        core::TempoChange{.offset = core::Fraction(-1, 4), .tempo = core::Tempo(120)});
    CHECK_THROWS_AS(ghostnote::io::detail::validateImportedSong(invalid, "Test"), FormatError);

    const auto checkInvalidNoteVel = [](core::NoteVelocity vel, bool onGrace) {
        core::Song s;
        s.appendMeasures(1);
        s.addTrack(core::Track::fromPreset(*core::findInstrumentPreset("piano")));
        core::Note n{.pitch = core::Pitch(core::Step::C, 0, 4)};
        core::Beat b{.duration = core::Duration(core::NoteValue::Whole)};
        if (onGrace) {
            core::Note g{.pitch = core::Pitch(core::Step::D, 0, 4)};
            g.effects.velocity = vel;
            b.notes = {n};
            b.graces = {
                core::Grace{.duration = core::Duration(core::NoteValue::Eighth), .notes = {g}}};
        } else {
            n.effects.velocity = vel;
            b.notes = {n};
        }
        s.track(0).staff(0).measure(0).voices[0].beats = {std::move(b)};
        CHECK_THROWS_AS(ghostnote::io::detail::validateImportedSong(s, "Test"), FormatError);
    };
    checkInvalidNoteVel({.mode = core::VelocityMode::Dynamic, .value = 1}, false);
    checkInvalidNoteVel({.mode = core::VelocityMode::Offset, .value = -128}, false);
    checkInvalidNoteVel({.mode = core::VelocityMode::Value, .value = 0}, false);
    checkInvalidNoteVel({.mode = core::VelocityMode::Value, .value = 0}, true);

    const auto checkInvalidNoteTiming = [](core::NoteTiming timing, bool onGrace) {
        core::Song s;
        s.appendMeasures(1);
        s.addTrack(core::Track::fromPreset(*core::findInstrumentPreset("piano")));
        core::Note n{.pitch = core::Pitch(core::Step::C, 0, 4)};
        core::Beat b{.duration = core::Duration(core::NoteValue::Whole)};
        if (onGrace) {
            core::Note g{.pitch = core::Pitch(core::Step::D, 0, 4)};
            g.effects.timing = timing;
            b.notes = {n};
            b.graces = {
                core::Grace{.duration = core::Duration(core::NoteValue::Eighth), .notes = {g}}};
        } else {
            n.effects.timing = timing;
            b.notes = {n};
        }
        s.track(0).staff(0).measure(0).voices[0].beats = {std::move(b)};
        CHECK_THROWS_AS(ghostnote::io::detail::validateImportedSong(s, "Test"), FormatError);
    };
    checkInvalidNoteTiming({.startOffset = -7681}, false);
    checkInvalidNoteTiming({.startOffset = 7681}, false);
    checkInvalidNoteTiming({.playedLength = 61441}, false);
    checkInvalidNoteTiming({.playedLength = 61441}, true);
}

TEST_CASE("SEC-12: every corpus file opens and round-trips through .ghost",
          "[io][security][corpus]") {
    const std::filesystem::path root(GHOSTNOTE_CORPUS_DIR);
    REQUIRE(std::filesystem::exists(root));
    const auto extensions = openExtensions();
    std::size_t checked = 0;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(root)) {
        if (!entry.is_regular_file()) {
            continue;
        }
        std::string ext = entry.path().extension().string();
        std::ranges::transform(ext, ext.begin(), [](char c) {
            return static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        });
        if (std::ranges::find(extensions, ext) == extensions.end()) {
            continue;
        }
        INFO(entry.path().string());
        const auto opened = openFile(entry.path());
        REQUIRE(opened.has_value());
        requireNativeRoundTrip(opened->song);
        ++checked;
    }
    CHECK(checked > 0);
}
