// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tuning.hpp>
#include <ghostnote/io/midi.hpp>
#include <ghostnote/io/musicxml.hpp>
#include <ghostnote/io/native_format.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <span>
#include <string_view>

namespace core = ghostnote::core;
using ghostnote::io::decodeNative;
using ghostnote::io::encodeNative;
using ghostnote::io::exportMidi;
using ghostnote::io::importMidi;
using ghostnote::io::importMusicXml;

TEST_CASE("A custom instrument keeps its values across native save and load",
          "[io][native][instrument]") {
    const auto baritone = core::Tuning::parse("B1 E2 A2 D3 F#3 B3");
    REQUIRE(baritone.has_value());

    core::Song song;
    song.appendMeasures(1);

    core::Staff baritoneStaff(core::Clef::Treble8vb, *baritone, 2);
    song.addTrack(core::Track("Baritone Custom",
                              core::Instrument{
                                  .name = "Baritone Custom",
                                  .kind = core::InstrumentKind::Fretted,
                                  .midiProgram = 28, // muted guitar — not a built-in preset program
                                  .writtenOffset = 12,
                              },
                              {baritoneStaff}));

    song.addTrack(core::Track("Alto Ocarina",
                              core::Instrument{
                                  .name = "Alto Ocarina",
                                  .kind = core::InstrumentKind::Pitched,
                                  .midiProgram = 79, // Ocarina — not a built-in preset
                                  .writtenOffset = 5,
                              },
                              {core::Staff(core::Clef::Tenor)}));

    const auto archive = encodeNative(song);
    const auto loaded = decodeNative(archive);
    REQUIRE(loaded.has_value());
    REQUIRE(loaded->trackCount() == 2);

    const core::Track& loadedBaritone = loaded->track(0);
    CHECK(loadedBaritone.name() == "Baritone Custom");
    CHECK(loadedBaritone.instrument().name == "Baritone Custom");
    CHECK(loadedBaritone.instrument().kind == core::InstrumentKind::Fretted);
    CHECK(loadedBaritone.instrument().midiProgram == 28);
    CHECK(loadedBaritone.instrument().writtenOffset == 12);
    REQUIRE(loadedBaritone.staff(0).tuning().has_value());
    CHECK(loadedBaritone.staff(0).tuning()->toString() == "B1 E2 A2 D3 F#3 B3");
    CHECK(loadedBaritone.staff(0).capo() == 2);

    const core::Track& loadedOcarina = loaded->track(1);
    CHECK(loadedOcarina.name() == "Alto Ocarina");
    CHECK(loadedOcarina.instrument().name == "Alto Ocarina");
    CHECK(loadedOcarina.instrument().kind == core::InstrumentKind::Pitched);
    CHECK(loadedOcarina.instrument().midiProgram == 79);
    CHECK(loadedOcarina.instrument().writtenOffset == 5);
    CHECK(loadedOcarina.staff(0).clef() == core::Clef::Tenor);
    CHECK_FALSE(loadedOcarina.staff(0).isFretted());
}

TEST_CASE("An imported MusicXML custom instrument keeps its name, program, clef and tuning",
          "[io][musicxml][instrument]") {
    constexpr std::string_view kXml = R"(<?xml version="1.0" encoding="UTF-8"?>
<score-partwise version="4.0">
  <part-list>
    <score-part id="P1">
      <part-name>Custom Baritone</part-name>
      <score-instrument id="P1-I1">
        <instrument-name>Baritone Electric</instrument-name>
      </score-instrument>
      <midi-instrument id="P1-I1">
        <midi-channel>1</midi-channel>
        <midi-program>29</midi-program>
      </midi-instrument>
    </score-part>
    <score-part id="P2">
      <part-name>Custom Ocarina</part-name>
      <score-instrument id="P2-I1">
        <instrument-name>Clay Ocarina</instrument-name>
      </score-instrument>
      <midi-instrument id="P2-I1">
        <midi-channel>2</midi-channel>
        <midi-program>80</midi-program>
      </midi-instrument>
    </score-part>
  </part-list>
  <part id="P1">
    <measure number="1">
      <attributes>
        <divisions>1</divisions>
        <time><beats>4</beats><beat-type>4</beat-type></time>
        <clef><sign>TAB</sign><line>5</line></clef>
        <staff-details>
          <staff-lines>6</staff-lines>
          <staff-tuning line="1"><tuning-step>B</tuning-step><tuning-octave>1</tuning-octave></staff-tuning>
          <staff-tuning line="2"><tuning-step>E</tuning-step><tuning-octave>2</tuning-octave></staff-tuning>
          <staff-tuning line="3"><tuning-step>A</tuning-step><tuning-octave>2</tuning-octave></staff-tuning>
          <staff-tuning line="4"><tuning-step>D</tuning-step><tuning-octave>3</tuning-octave></staff-tuning>
          <staff-tuning line="5"><tuning-step>F</tuning-step><tuning-alter>1</tuning-alter><tuning-octave>3</tuning-octave></staff-tuning>
          <staff-tuning line="6"><tuning-step>B</tuning-step><tuning-octave>3</tuning-octave></staff-tuning>
          <capo>3</capo>
        </staff-details>
      </attributes>
      <note><rest/><duration>4</duration><type>whole</type></note>
    </measure>
  </part>
  <part id="P2">
    <measure number="1">
      <attributes>
        <divisions>1</divisions>
        <time><beats>4</beats><beat-type>4</beat-type></time>
        <clef><sign>C</sign><line>4</line></clef>
        <transpose><diatonic>-3</diatonic><chromatic>-5</chromatic></transpose>
      </attributes>
      <note><rest/><duration>4</duration><type>whole</type></note>
    </measure>
  </part>
</score-partwise>)";

    const auto imported = importMusicXml(kXml);
    REQUIRE(imported.has_value());
    REQUIRE(imported->song.trackCount() == 2);

    const core::Track& baritone = imported->song.track(0);
    CHECK(baritone.name() == "Custom Baritone");
    CHECK(baritone.instrument().name == "Baritone Electric");
    CHECK(baritone.instrument().kind == core::InstrumentKind::Fretted);
    CHECK(baritone.instrument().midiProgram == 28); // MusicXML 1-based 29 -> GM 28
    REQUIRE(baritone.staff(0).tuning().has_value());
    CHECK(baritone.staff(0).tuning()->toString() == "B1 E2 A2 D3 F#3 B3");
    CHECK(baritone.staff(0).capo() == 3);

    const core::Track& ocarina = imported->song.track(1);
    CHECK(ocarina.name() == "Custom Ocarina");
    CHECK(ocarina.instrument().name == "Clay Ocarina");
    CHECK(ocarina.instrument().kind == core::InstrumentKind::Pitched);
    CHECK(ocarina.instrument().midiProgram == 79); // MusicXML 1-based 80 -> GM 79
    CHECK(ocarina.instrument().writtenOffset == 5);
    CHECK(ocarina.staff(0).clef() == core::Clef::Tenor);
}

TEST_CASE("An imported MIDI custom instrument keeps its custom name and program",
          "[io][midi][instrument]") {
    core::Song song;
    song.appendMeasures(1);
    song.addTrack(
        core::Track("Custom Kalimba",
                    core::Instrument{
                        .name = "Custom Kalimba",
                        .kind = core::InstrumentKind::Pitched,
                        .midiProgram = 108, // Kalimba — outside the built-in catalogue presets
                        .writtenOffset = 0,
                    },
                    {core::Staff(core::Clef::Treble)}));

    auto& voice = song.track(0).staff(0).measure(0).voices[0];
    core::Beat beat;
    beat.duration = core::Duration(core::NoteValue::Whole);
    beat.notes.push_back(core::Note{.pitch = core::Pitch(core::Step::C, 0, 5)});
    voice.beats.push_back(beat);

    const auto exported = exportMidi(song);
    const std::span<const std::uint8_t> bytes(
        reinterpret_cast<const std::uint8_t*>(exported.data.data()), exported.data.size());
    const auto imported = importMidi(bytes);
    REQUIRE(imported.has_value());
    REQUIRE(imported->song.trackCount() == 1);

    const core::Track& track = imported->song.track(0);
    CHECK(track.name() == "Custom Kalimba");
    CHECK(track.instrument().kind == core::InstrumentKind::Pitched);
    CHECK(track.instrument().midiProgram == 108);
}
