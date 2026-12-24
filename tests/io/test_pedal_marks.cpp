// SPDX-License-Identifier: AGPL-3.0-or-later
// The sustain pedal read from MusicXML and MIDI lasts what the file says
// (ADR-0092): it goes on the beats that start and end with it, whatever longer
// ones sound under it.
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/io/midi.hpp>
#include <ghostnote/io/musicxml.hpp>

#include "smf.hpp"
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace core = ghostnote::core;
namespace detail = ghostnote::io::detail;
using ghostnote::io::ImportResult;
using enum core::Pedal;

namespace {

constexpr core::Duration kWhole(core::NoteValue::Whole);
constexpr core::Duration kHalf(core::NoteValue::Half);
constexpr core::Duration kQuarter(core::NoteValue::Quarter);

core::Beat beatOf(core::Duration duration, int midi, core::Pedal pedal = None) {
    core::Beat beat{.duration = duration,
                    .notes = {core::Note{.pitch = core::Pitch::fromMidi(midi)}}};
    beat.effects.pedal = pedal;
    return beat;
}

core::Song pianoSong(std::size_t measures) {
    core::Song song;
    song.appendMeasures(measures);
    (void)song.addTrack(core::Track::fromPreset(*core::findInstrumentPreset("piano")));
    return song;
}

std::vector<core::Beat>& beatsOf(core::Song& song, std::size_t staff, std::size_t measure,
                                 std::size_t voice = 0) {
    return song.track(0).staff(staff).measure(measure).voices.at(voice).beats;
}

ImportResult fromXml(const std::string& xml) {
    auto read = ghostnote::io::importMusicXml(xml);
    REQUIRE(read.has_value());
    return std::move(*read);
}

ImportResult fromMidi(const std::string& data) {
    auto read = ghostnote::io::importMidi(std::vector<std::uint8_t>(data.begin(), data.end()));
    REQUIRE(read.has_value());
    return std::move(*read);
}

// When each note starts and ends, in milliseconds, and its key.
std::vector<std::tuple<long long, long long, int>> soundOf(const core::Song& song) {
    std::vector<std::tuple<long long, long long, int>> notes;
    const ghostnote::audio::Sequence sequence(song);
    for (const ghostnote::audio::PlayedNote& note : sequence.notes()) {
        notes.emplace_back(std::llround(note.start * 1000.0), std::llround(note.end * 1000.0),
                           note.key);
    }
    std::ranges::sort(notes);
    return notes;
}

void checkSamePedal(const core::Song& song, const ImportResult& back) {
    CHECK(back.warnings.empty());
    REQUIRE(back.song.measureCount() == song.measureCount());
    for (std::size_t m = 0; m < song.measureCount(); ++m) {
        INFO("measure " << m);
        CHECK(back.song.pedalSpans(0, m) == song.pedalSpans(0, m));
    }
    CHECK(soundOf(back.song) == soundOf(song));
}

// Through both formats, the pedal goes down, changes and comes up where it did.
void checkRoundTrips(const core::Song& song) {
    {
        INFO("MusicXML");
        const auto exported = ghostnote::io::exportMusicXml(song);
        CHECK(exported.warnings.empty());
        checkSamePedal(song, fromXml(exported.data));
    }
    {
        INFO("MIDI");
        checkSamePedal(song, fromMidi(ghostnote::io::exportMidi(song).data));
    }
}

// The pedal of each beat of a voice of the first staff.
std::vector<core::Pedal> pedalsOf(const core::Song& song, std::size_t measure) {
    std::vector<core::Pedal> pedals;
    for (const core::Beat& beat : song.track(0).staff(0).measure(measure).voices[0].beats) {
        pedals.push_back(beat.effects.pedal);
    }
    return pedals;
}

std::string pedalXml(std::string_view type) {
    return std::format(R"(<direction><direction-type><pedal type="{}"/></direction-type>)"
                       R"(</direction>)",
                       type);
}

constexpr std::string_view kWholeC =
    "<note><pitch><step>C</step><octave>4</octave></pitch><duration>16</duration>"
    "<voice>1</voice><type>whole</type></note>";

// A part of one staff with divisions of a sixteenth in 4/4.
std::string partXml(std::string_view measures) {
    return std::string(R"(<score-partwise version="4.0"><part-list>)"
                       R"(<score-part id="P1"><part-name>Test</part-name></score-part>)"
                       R"(</part-list><part id="P1"><measure number="1"><attributes>)"
                       R"(<divisions>4</divisions><time><beats>4</beats><beat-type>4</beat-type>)"
                       R"(</time></attributes>)") +
           std::string(measures) + "</measure></part></score-partwise>";
}

constexpr std::string_view kMoved = "sustain pedal moved to where a beat starts or ends";

} // namespace

TEST_CASE("Pedal round trip: lifted under a long note, it does not last as long as that note",
          "[io][musicxml][midi]") {
    core::Song song = pianoSong(1);
    SECTION("the long note in a second voice") {
        beatsOf(song, 0, 0) = {beatOf(kQuarter, 72, Down), beatOf(kQuarter, 74),
                               beatOf(kQuarter, 76), beatOf(kQuarter, 77)};
        beatsOf(song, 0, 0, 1) = {beatOf(kWhole, 48)};
    }
    SECTION("the long note in the first voice, the pedal changed under it") {
        beatsOf(song, 0, 0) = {beatOf(kWhole, 88)};
        beatsOf(song, 0, 0, 1) = {beatOf(kQuarter, 72, Down), beatOf(kQuarter, 74, Change),
                                  beatOf(kQuarter, 76), beatOf(kQuarter, 77)};
    }
    SECTION("the long note on the lower staff, the pedal down later") {
        beatsOf(song, 0, 0) = {beatOf(kQuarter, 72), beatOf(kQuarter, 74, Down),
                               beatOf(kQuarter, 76, Down), beatOf(kQuarter, 77)};
        beatsOf(song, 1, 0) = {beatOf(kWhole, 48)};
    }
    SECTION("held by one staff at its start and by the other at its end") {
        beatsOf(song, 0, 0) = {beatOf(kQuarter, 72), beatOf(kQuarter, 74, Down), beatOf(kHalf, 76)};
        beatsOf(song, 1, 0) = {beatOf(kHalf, 48), beatOf(kQuarter, 50, Down), beatOf(kQuarter, 52)};
    }
    checkRoundTrips(song);
}

TEST_CASE("Pedal round trip: held to the barline and over it", "[io][musicxml][midi]") {
    core::Song song = pianoSong(2);
    SECTION("over long notes alone") {
        beatsOf(song, 0, 0) = {beatOf(kWhole, 72)};
        beatsOf(song, 1, 0) = {beatOf(kWhole, 48, Down)};
        beatsOf(song, 0, 1) = {beatOf(kWhole, 74)};
    }
    SECTION("from the middle of a measure into the next") {
        beatsOf(song, 0, 0) = {beatOf(kQuarter, 72), beatOf(kQuarter, 74),
                               beatOf(kQuarter, 76, Down), beatOf(kQuarter, 77, Down)};
        beatsOf(song, 1, 0) = {beatOf(kWhole, 48)};
        beatsOf(song, 0, 1) = {beatOf(kQuarter, 79, Down), beatOf(kQuarter, 81), beatOf(kHalf, 83)};
        beatsOf(song, 1, 1) = {beatOf(kWhole, 50)};
    }
    SECTION("changed at the barline") {
        beatsOf(song, 0, 0) = {beatOf(kWhole, 72, Down)};
        beatsOf(song, 0, 1) = {beatOf(kWhole, 74, Change)};
    }
    checkRoundTrips(song);
}

TEST_CASE("MusicXML: a pedal lifted at a barline and pressed after it is changed there",
          "[io][musicxml]") {
    const std::string pedalled = pedalXml("start") + std::string(kWholeC) + pedalXml("stop");
    const ImportResult read =
        fromXml(partXml(pedalled + R"(</measure><measure number="2">)" + pedalled));
    CHECK(read.warnings.empty());
    CHECK(pedalsOf(read.song, 0) == std::vector{Down});
    CHECK(pedalsOf(read.song, 1) == std::vector{Change});
}

TEST_CASE("Pedal import: a lift no beat ends at waits for the end of one, with a warning",
          "[io][musicxml][midi]") {
    const auto check = [](const ImportResult& read) {
        CHECK(pedalsOf(read.song, 0) == std::vector{Down});
        const std::vector<std::string> warnings = core::toStrings(read.warnings);
        REQUIRE(warnings.size() == 1);
        CHECK(warnings[0].contains(kMoved));
    };
    // One whole note, the pedal up after its first quarter.
    check(fromXml(partXml(pedalXml("start") + std::string(kWholeC) +
                          "<backup><duration>12</duration></backup>" + pedalXml("stop"))));

    const auto event = [](std::int64_t tick, int kind, int first, int second) {
        return detail::MidiEvent{
            .tick = tick,
            .status = static_cast<std::uint8_t>(kind),
            .data = {static_cast<std::uint8_t>(first), static_cast<std::uint8_t>(second)}};
    };
    const detail::MidiFile file{
        .format = 0,
        .division = 480,
        .tracks = {detail::MidiTrack{.events = {event(0, detail::kController, 64, 127),
                                                event(0, detail::kNoteOn, 60, 80),
                                                event(480, detail::kController, 64, 0),
                                                event(1920, detail::kNoteOff, 60, 0)},
                                     .end = 1920}}};
    check(fromMidi(detail::writeSmf(file)));
}

TEST_CASE("MusicXML: a pedal pressed under a held note says when it holds one that had ended",
          "[io][musicxml]") {
    const auto note = [](std::string_view step, int octave, int voice, std::string_view type) {
        return std::format("<note><pitch><step>{}</step><octave>{}</octave></pitch>"
                           "<duration>{}</duration><voice>{}</voice><type>{}</type></note>",
                           step, octave, type == "half" ? 8 : 4, voice, type);
    };
    // Down on the second beat and up on the third, over `4 C5 2 D5 4 E5` and `2 C3 G3`.
    const std::string upper = note("C", 5, 1, "quarter") + pedalXml("start") +
                              note("D", 5, 1, "half") + note("E", 5, 1, "quarter") +
                              "<backup><duration>16</duration></backup>";
    const ImportResult moved = fromXml(
        partXml(upper + note("C", 3, 2, "half") + pedalXml("stop") + note("G", 3, 2, "half")));
    const std::vector<std::string> warnings = core::toStrings(moved.warnings);
    REQUIRE(warnings.size() == 1);
    CHECK(warnings[0].contains(kMoved));

    // Nothing ended between where the whole note starts and the second beat.
    CHECK(fromXml(partXml(std::string(kWholeC) + "<backup><duration>12</duration></backup>" +
                          pedalXml("start") + "<forward><duration>12</duration></forward>" +
                          pedalXml("stop")))
              .warnings.empty());
}
