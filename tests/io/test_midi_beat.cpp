// SPDX-License-Identifier: AGPL-3.0-or-later
// Performances whose file does not know their beat (ADR-0517).
#include <ghostnote/core/song.hpp>
#include <ghostnote/io/midi.hpp>

#include "midi_beat.hpp"
#include "smf.hpp"
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using ghostnote::core::Beat;
using ghostnote::core::Duration;
using ghostnote::core::NoteValue;
using ghostnote::core::Song;
using ghostnote::io::importMidi;
using ghostnote::io::detail::kMetaEvent;
using ghostnote::io::detail::kMetaTempo;
using ghostnote::io::detail::kNoteOff;
using ghostnote::io::detail::kNoteOn;
using ghostnote::io::detail::MidiEvent;
using ghostnote::io::detail::MidiFile;
using ghostnote::io::detail::MidiTrack;

// One key on a line of sixteenths: a note where there is no dot.
struct Line {
    int key;
    std::string_view steps;
    int velocity;
};

// Four measures of a rock beat: eighths on the hi-hat, the snare on 2 and 4.
const std::vector<Line> kRock{
    {42, "x.x.x.x.x.x.x.x.x.x.x.x.x.x.x.x.x.x.x.x.x.x.x.x.x.x.x.x.x.x.x.x.", 80},
    {38, "....x.......x.......x.......x.......x.......x.......x.......x...", 110},
    {36, "x.....x.x.......x.....x.x.x.....x.....x.x.......x.......x.x.....", 105},
    {49, "x...............................x...............................", 115},
};

// A hand's strays, up to one either way, the same in every run.
double stray(std::size_t i) {
    return std::sin(static_cast<double>(i) * 12.9898) * std::cos(static_cast<double>(i) * 78.233);
}

// `lines` played at `bpm` from `late` seconds on, each note up to `loose` seconds
// off, in a file that says 120 whatever the beat, as a recording in seconds does.
std::string played(const std::vector<Line>& lines, double bpm, double late, double loose,
                   int channel = 9) {
    constexpr int kDivision = 480;
    constexpr double kTicksPerSecond = kDivision * 2.0;
    std::vector<MidiEvent> events{MidiEvent{
        .status = kMetaEvent, .type = kMetaTempo, .payload = std::string("\x07\xA1\x20", 3)}};
    std::size_t i = 0;
    for (const Line& line : lines) {
        for (std::size_t step = 0; step < line.steps.size(); ++step) {
            if (line.steps[step] == '.') {
                continue;
            }
            const double at = late + (static_cast<double>(step) * 15 / bpm) + (stray(++i) * loose);
            const auto tick = std::max<std::int64_t>(0, std::llround(at * kTicksPerSecond));
            const auto key = static_cast<std::uint8_t>(line.key);
            events.push_back({.tick = tick,
                              .status = static_cast<std::uint8_t>(kNoteOn | channel),
                              .data = {key, static_cast<std::uint8_t>(line.velocity)}});
            events.push_back({.tick = tick + 40,
                              .status = static_cast<std::uint8_t>(kNoteOff | channel),
                              .data = {key, 64}});
        }
    }
    std::ranges::stable_sort(events, {}, &MidiEvent::tick);
    const std::int64_t end = events.back().tick;
    return ghostnote::io::detail::writeSmf(
        MidiFile{.format = 0,
                 .division = kDivision,
                 .tracks = {MidiTrack{.events = std::move(events), .end = end}}});
}

Song imported(const std::string& bytes, std::size_t warnings = 1) {
    const auto result = importMidi(std::vector<std::uint8_t>(bytes.begin(), bytes.end()));
    REQUIRE(result.has_value());
    CHECK(result->warnings.size() == warnings);
    return result->song;
}

// The sixteenth each beat with notes starts on, counted from the start of the
// song, or -1 off them.
std::vector<int> sixteenths(const Song& song, std::size_t voice) {
    std::vector<int> found;
    for (std::size_t m = 0; m < song.measureCount(); ++m) {
        ghostnote::core::Fraction at(static_cast<std::int64_t>(m));
        for (const Beat& beat : song.track(0).staff(0).measure(m).voices[voice].beats) {
            const auto step = at * ghostnote::core::Fraction(16);
            if (!beat.notes.empty()) {
                found.push_back(step.denominator() == 1 ? static_cast<int>(step.numerator()) : -1);
            }
            at += beat.duration.length();
        }
    }
    return found;
}

// Those of the written lines of a hand or a foot.
std::vector<int> writtenOn(const std::vector<Line>& lines, bool feet) {
    std::vector<int> steps;
    for (int step = 0; step < 64; ++step) {
        if (std::ranges::any_of(lines, [&](const Line& line) {
                return (line.key == 36) == feet &&
                       line.steps[static_cast<std::size_t>(step)] != '.';
            })) {
            steps.push_back(step);
        }
    }
    return steps;
}

} // namespace

TEST_CASE("io.midi beat: drums played at another tempo than the file's are written on their beat",
          "[io][midi][beat]") {
    const double bpm = GENERATE(84.0, 97.0, 124.0, 141.0, 166.0);
    CAPTURE(bpm);
    const Song song = imported(played(kRock, bpm, 0.05, 0.008));
    CHECK(song.startTempo().bpm() == Catch::Approx(bpm).margin(0.3));
    REQUIRE(song.measureCount() == 4);
    CHECK(sixteenths(song, 0) == writtenOn(kRock, false));
    CHECK(sixteenths(song, 1) == writtenOn(kRock, true));
    // The first measure reads as it was thought: eighths, and no short rests.
    const auto& beats = song.track(0).staff(0).measure(0).voices[0].beats;
    CHECK(beats.size() == 8);
    CHECK(std::ranges::all_of(beats, [](const Beat& beat) {
        return beat.duration == Duration(NoteValue::Eighth) && !beat.isRest();
    }));
}

TEST_CASE("io.midi beat: measures start where the drums say, after a pickup too",
          "[io][midi][beat]") {
    // The same, with the last beat of a measure before it.
    std::vector<std::string> steps;
    for (const Line& line : kRock) {
        steps.push_back((line.key == 38 ? "x.xx" : "....") + std::string(line.steps));
    }
    std::vector<Line> lines = kRock;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        lines[i].steps = steps[i];
    }
    const Song song = imported(played(lines, 97, 0.05, 0.005));
    REQUIRE(song.measureCount() == 5);
    CHECK(sixteenths(song, 0).front() == 12);
    CHECK(sixteenths(song, 1).front() == 16);
}

TEST_CASE("io.midi beat: a tune without drums is written on its beat", "[io][midi][beat]") {
    const std::vector<Line> tune{
        {64, "x.x.x...x.x.x...x...x.x.x.x.x...x.x.x...x.x.x...x...x.x.x.......", 80}};
    const Song song = imported(played(tune, 97, 0.04, 0.006, 0));
    CHECK(song.startTempo().bpm() == Catch::Approx(97).margin(0.3));
    CHECK(sixteenths(song, 0) == writtenOn(tune, false));
}

TEST_CASE("io.midi beat: files that know their beat keep it", "[io][midi][beat]") {
    const auto kept = [](const std::string& bytes) {
        ghostnote::io::detail::Warnings warnings;
        auto file = ghostnote::io::detail::readSmf(
            std::vector<std::uint8_t>(bytes.begin(), bytes.end()), warnings);
        REQUIRE(file.has_value());
        ghostnote::io::detail::followPlayedBeat(*file, warnings);
        return ghostnote::io::detail::writeSmf(*file) == bytes && warnings.losses().empty();
    };
    CHECK(kept(played(kRock, 120, 0, 0)));                             // written
    CHECK(kept(played(kRock, 120, 0, 0.012)));                         // played to a click
    CHECK(kept(played(kRock, 120, 0.02, 0.01)));                       // and a little behind it
    CHECK(kept(played(kRock, 90, 0, 0)));                              // written, as triplets
    CHECK(kept(played({{42, "x.x.x.x.x.x.x.x.", 80}}, 97, 0, 0.005))); // too few to tell
    CHECK_FALSE(kept(played(kRock, 97, 0, 0.005)));
    CHECK_FALSE(kept(played(kRock, 120, 0.05, 0.005))); // on its tempo, cut late

    // Notes at any time have no beat to find.
    std::vector<MidiEvent> events;
    for (std::size_t i = 0; i < 80; ++i) {
        const auto tick =
            static_cast<std::int64_t>((static_cast<double>(i) * 180) + (stray(i) * 170)) + 200;
        events.push_back({.tick = tick, .status = kNoteOn, .data = {60, 80}});
        events.push_back({.tick = tick + 30, .status = kNoteOff, .data = {60, 64}});
    }
    std::ranges::stable_sort(events, {}, &MidiEvent::tick);
    CHECK(kept(ghostnote::io::detail::writeSmf(
        MidiFile{.format = 0,
                 .division = 480,
                 .tracks = {MidiTrack{.events = events, .end = events.back().tick}}})));
}
