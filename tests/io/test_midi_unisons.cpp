// SPDX-License-Identifier: AGPL-3.0-or-later
// A key struck twice at once, as two strings of a guitar play a unison, comes
// back from a Standard MIDI File as two notes of one beat.
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/validation.hpp>
#include <ghostnote/io/midi.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace core = ghostnote::core;

TEST_CASE("MIDI round trip: a unison on two strings keeps its length in one voice", "[io][midi]") {
    for (const core::NoteValue value : {core::NoteValue::Half, core::NoteValue::Quarter}) {
        const core::Duration duration(value);
        INFO("duration " << duration.toString());
        core::Song song;
        song.appendMeasures(1);
        (void)song.addTrack(
            core::Track::fromPreset(*core::findInstrumentPreset("acoustic-guitar")));
        core::Staff& staff = song.track(0).staff(0);
        staff.measure(0).voices[0].beats = {core::Beat{
            .duration = duration, .notes = {staff.frettedNote(1, 0), staff.frettedNote(2, 5)}}};
        REQUIRE(
            core::fillWithRests(staff.measure(0).voices[0], song.measureHeader(0).timeSignature));

        const auto data = ghostnote::io::exportMidi(song).data;
        const auto back =
            ghostnote::io::importMidi(std::vector<std::uint8_t>(data.begin(), data.end()));
        REQUIRE(back.has_value());
        const core::Measure& measure = back->song.track(0).staff(0).measure(0);
        const std::vector<core::Beat>& beats = measure.voices[0].beats;
        REQUIRE(beats.size() >= 2);
        CHECK(beats[0].duration == duration);
        REQUIRE(beats[0].notes.size() == 2);
        CHECK(beats[0].notes[0].pitch.midiNumber() == 64);
        CHECK(beats[0].notes[1].pitch.midiNumber() == 64);
        CHECK(beats[1].isRest());
        CHECK(measure.voices[1].isEmpty());
    }
}

TEST_CASE("MIDI round trip: a note two voices share keeps the length of each", "[io][midi]") {
    // The melody starts on the note the other voice holds: `8 C5 D5 E5 F5 2 G5` over `1 C5`.
    core::Song song;
    song.appendMeasures(1);
    (void)song.addTrack(core::Track::fromPreset(*core::findInstrumentPreset("piano")));
    core::Measure& measure = song.track(0).staff(0).measure(0);
    const auto beat = [](core::NoteValue value, int key) {
        return core::Beat{.duration = core::Duration(value),
                          .notes = {core::Note{.pitch = core::Pitch::fromMidi(key)}}};
    };
    measure.voices[0].beats = {beat(core::NoteValue::Eighth, 72), beat(core::NoteValue::Eighth, 74),
                               beat(core::NoteValue::Eighth, 76), beat(core::NoteValue::Eighth, 77),
                               beat(core::NoteValue::Half, 79)};
    measure.voices[1].beats = {beat(core::NoteValue::Whole, 72)};

    const auto data = ghostnote::io::exportMidi(song).data;
    const auto back =
        ghostnote::io::importMidi(std::vector<std::uint8_t>(data.begin(), data.end()));
    REQUIRE(back.has_value());
    std::vector<std::vector<core::Duration>> read;
    for (const core::Voice& voice : back->song.track(0).staff(0).measure(0).voices) {
        if (!voice.isEmpty()) {
            read.emplace_back();
            for (const core::Beat& played : voice.beats) {
                read.back().push_back(played.duration);
            }
        }
    }
    const core::Duration eighth(core::NoteValue::Eighth);
    CHECK(read == std::vector<std::vector<core::Duration>>{
                      {eighth, eighth, eighth, eighth, core::Duration(core::NoteValue::Half)},
                      {core::Duration(core::NoteValue::Whole)}});
}

TEST_CASE("MIDI round trip: a unison over a longer note of its key keeps both lengths",
          "[io][midi]") {
    // `4 C5 D5 E5 F5` and `4 C5 G4 A4 B4` over `1 C5`, the long one in each voice.
    const auto beat = [](core::NoteValue value, int key) {
        return core::Beat{.duration = core::Duration(value),
                          .notes = {core::Note{.pitch = core::Pitch::fromMidi(key)}}};
    };
    for (std::size_t held = 0; held < 3; ++held) {
        INFO("the long note in voice " << held);
        core::Song song;
        song.appendMeasures(1);
        (void)song.addTrack(core::Track::fromPreset(*core::findInstrumentPreset("piano")));
        core::Measure& measure = song.track(0).staff(0).measure(0);
        std::vector<std::vector<core::Beat>> voices;
        for (const std::vector<int>& keys :
             {std::vector{72, 74, 76, 77}, std::vector{72, 67, 69, 71}}) {
            std::vector<core::Beat>& beats = voices.emplace_back();
            for (const int key : keys) {
                beats.push_back(beat(core::NoteValue::Quarter, key));
            }
        }
        voices.insert(voices.begin() + static_cast<std::ptrdiff_t>(held),
                      std::vector{beat(core::NoteValue::Whole, 72)});
        for (std::size_t v = 0; v < voices.size(); ++v) {
            measure.voices[v].beats = voices[v];
        }

        const auto data = ghostnote::io::exportMidi(song).data;
        const auto back =
            ghostnote::io::importMidi(std::vector<std::uint8_t>(data.begin(), data.end()));
        REQUIRE(back.has_value());
        std::vector<core::Duration> struck; // each C5
        for (const core::Voice& voice : back->song.track(0).staff(0).measure(0).voices) {
            for (const core::Beat& played : voice.beats) {
                for (const core::Note& note : played.notes) {
                    if (note.pitch.midiNumber() == 72) {
                        struck.push_back(played.duration);
                    }
                }
            }
        }
        std::ranges::sort(struck, {}, &core::Duration::length);
        const core::Duration quarter(core::NoteValue::Quarter);
        CHECK(struck == std::vector{quarter, quarter, core::Duration(core::NoteValue::Whole)});
    }
}

TEST_CASE("MIDI round trip: a note two voices share on a string is one of its channel",
          "[io][midi]") {
    core::Song song;
    song.appendMeasures(1);
    (void)song.addTrack(core::Track::fromPreset(*core::findInstrumentPreset("acoustic-guitar")));
    core::Staff& staff = song.track(0).staff(0);
    core::Measure& measure = staff.measure(0);
    const auto beat = [&](core::NoteValue value, int string, int fret) {
        return core::Beat{.duration = core::Duration(value),
                          .notes = {staff.frettedNote(string, fret)}};
    };
    measure.voices[0].beats = {
        beat(core::NoteValue::Quarter, 2, 1), beat(core::NoteValue::Quarter, 3, 0),
        beat(core::NoteValue::Quarter, 4, 0), beat(core::NoteValue::Quarter, 4, 2)};
    measure.voices[1].beats = {beat(core::NoteValue::Half, 2, 1),
                               beat(core::NoteValue::Half, 5, 0)};

    const auto data = ghostnote::io::exportMidi(song, {.stringChannels = true}).data;
    const auto back =
        ghostnote::io::importMidi(std::vector<std::uint8_t>(data.begin(), data.end()));
    REQUIRE(back.has_value());
    REQUIRE(back->song.trackCount() == 1);
    for (const core::Voice& voice : back->song.track(0).staff(0).measure(0).voices) {
        for (const core::Beat& played : voice.beats) {
            CHECK(played.notes.size() <= 1);
        }
    }
}
