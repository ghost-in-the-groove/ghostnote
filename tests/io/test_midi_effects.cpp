// SPDX-License-Identifier: AGPL-3.0-or-later
// MIDI's effect controllers (ADR-0347): controller 91, the reverb send, is a
// track's send both ways, moving during the song as volume and pan do
// (ADR-0456); controller 93, the chorus, is reported as an import loss.
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/mix_changes.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/io/midi.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <ranges>
#include <string>
#include <vector>

namespace core = ghostnote::core;
using ghostnote::io::exportMidi;
using ghostnote::io::importMidi;

namespace {

struct Event {
    std::int64_t tick;
    std::vector<int> data;
};

// A format 0 file of one track, 480 ticks to the quarter note.
std::vector<std::uint8_t> smf(const std::vector<Event>& events) {
    std::vector<std::uint8_t> out{'M', 'T', 'h', 'd', 0, 0, 0, 6, 0, 0, 0, 1, 1, 0xE0};
    std::vector<std::uint8_t> body;
    std::int64_t tick = 0;
    for (const Event& event : events) {
        auto delta = static_cast<std::uint32_t>(event.tick - tick);
        tick = event.tick;
        std::vector<std::uint8_t> groups{static_cast<std::uint8_t>(delta & 0x7F)};
        while ((delta >>= 7) != 0) {
            groups.insert(groups.begin(), static_cast<std::uint8_t>((delta & 0x7F) | 0x80));
        }
        body.insert(body.end(), groups.begin(), groups.end());
        for (const int byte : event.data) {
            body.push_back(static_cast<std::uint8_t>(byte));
        }
    }
    body.insert(body.end(), {0, 0xFF, 0x2F, 0});
    const auto size = static_cast<std::uint32_t>(body.size());
    out.insert(out.end(), {'M', 'T', 'r', 'k', static_cast<std::uint8_t>(size >> 24),
                           static_cast<std::uint8_t>(size >> 16),
                           static_cast<std::uint8_t>(size >> 8), static_cast<std::uint8_t>(size)});
    out.insert(out.end(), body.begin(), body.end());
    return out;
}

Event control(std::int64_t tick, int channel, int number, int value) {
    return {tick, {0xB0 | channel, number, value}};
}
Event on(std::int64_t tick, int channel, int key) {
    return {tick, {0x90 | channel, key, 80}};
}
Event off(std::int64_t tick, int channel, int key) {
    return {tick, {0x80 | channel, key, 0}};
}

bool has(const std::vector<std::string>& warnings, const std::string& line) {
    return std::ranges::find(warnings, line) != warnings.end();
}

core::Song twoTracks() {
    core::Song song;
    song.addTrack(core::Track::fromPreset(*core::findInstrumentPreset("electric-bass")));
    song.addTrack(core::Track::fromPreset(*core::findInstrumentPreset("violin")));
    song.appendMeasures(1);
    return song;
}

// A whole note in each measure of the track `t`: a track MIDI has notes of.
void addNotes(core::Song& song, std::size_t t) {
    for (std::size_t m = 0; m < song.measureCount(); ++m) {
        song.track(t).staff(0).measure(m).voices[0].beats = {
            core::Beat{.duration = core::Duration(core::NoteValue::Whole),
                       .notes = {core::Note{.pitch = core::Pitch::fromMidi(70)}}}};
    }
}

std::size_t countOf(const std::string& data, const std::string& bytes) {
    std::size_t n = 0;
    for (auto at = data.find(bytes); at != std::string::npos; at = data.find(bytes, at + 1)) {
        ++n;
    }
    return n;
}

std::vector<std::uint8_t> bytesOf(const std::string& data) {
    return {data.begin(), data.end()};
}

} // namespace

TEST_CASE("MIDI import reads controller 91 as the track's reverb send", "[io][midi][effects]") {
    const auto imported =
        importMidi(smf({control(0, 0, 91, 127), control(0, 1, 91, 64), control(0, 1, 91, 32),
                        on(0, 0, 60), on(0, 1, 64), off(480, 0, 60), off(480, 1, 64)}));
    REQUIRE(imported.has_value());
    const core::Song& song = imported->song;
    REQUIRE(song.trackCount() == 2);
    CHECK(song.track(0).sends().reverb == 1.0);
    CHECK(song.track(1).sends().reverb == 32.0 / 127.0); // the last before the notes
    CHECK(song.track(1).sends().delay == 0.0);
    // A send into an empty bus returns the track on top of itself: it gets a reverb.
    const auto& reverb = song.effects(core::ChainPlace::ofBus(core::Bus::Reverb));
    REQUIRE(reverb.size() == 1);
    CHECK(reverb[0].kind == core::EffectKind::Reverb);
    CHECK(imported->warnings.empty());
}

TEST_CASE("MIDI import leaves a file without controller 91 as it was", "[io][midi][effects]") {
    const auto imported = importMidi(smf({control(0, 0, 91, 0), on(0, 0, 60), off(480, 0, 60)}));
    REQUIRE(imported.has_value());
    CHECK(imported->song.track(0).sends() == core::TrackSends{});
    CHECK(imported->song.effects(core::ChainPlace::ofBus(core::Bus::Reverb)).empty());
    CHECK(imported->warnings.empty());
}

TEST_CASE("MIDI import reports the chorus as a loss", "[io][midi][effects]") {
    const auto imported = importMidi(
        smf({control(0, 0, 91, 40), control(0, 0, 93, 60), on(0, 0, 60), off(960, 0, 60)}));
    REQUIRE(imported.has_value());
    CHECK(has(ghostnote::core::toStrings(imported->warnings),
              imported->song.track(0).name() + ": chorus send dropped"));
    CHECK(imported->warnings.size() == 1);
}

TEST_CASE("MIDI import keeps a reverb send that moves during the song", "[io][midi][effects]") {
    const auto imported = importMidi(
        smf({control(0, 0, 91, 40), control(0, 1, 91, 0), control(0, 2, 91, 0), on(0, 0, 60),
             on(0, 1, 62), on(0, 2, 64), control(240, 0, 91, 80), // moves, and stays
             control(600, 1, 91, 0),                              // the send it already has
             control(1000, 2, 91, 70),                            // a send from nothing
             control(1400, 2, 91, 70),                            // and the same again
             off(1440, 0, 60), off(1440, 1, 62), off(1440, 2, 64)}));
    REQUIRE(imported.has_value());
    const core::Song& song = imported->song;
    REQUIRE(song.trackCount() == 3);
    CHECK(imported->warnings.empty());
    CHECK(song.track(0).sends().reverb == 40.0 / 127.0); // the one it starts with
    CHECK(song.track(2).sends().reverb == 0.0);
    const auto sendsOf = [&](std::size_t t) {
        return std::ranges::to<std::vector<core::MixChange>>(
            core::changesOf(song.track(t), core::MixParameter::ReverbSend));
    };
    // 240 ticks of 1920 to the whole note: an eighth into the measure.
    REQUIRE(sendsOf(0).size() == 1);
    CHECK(sendsOf(0)[0].offset == core::Fraction(1, 8));
    CHECK(sendsOf(0)[0].value == 80.0 / 127.0);
    CHECK_FALSE(sendsOf(0)[0].gradual);
    CHECK(sendsOf(1).empty());
    REQUIRE(sendsOf(2).size() == 1);
    CHECK(sendsOf(2)[0].offset == core::Fraction(25, 48));
    CHECK(sendsOf(2)[0].value == 70.0 / 127.0);
    CHECK(core::hasSendChanges(song.track(0)));
    CHECK_FALSE(core::hasSendChanges(song.track(1)));
    CHECK_FALSE(core::hasLevelChanges(song.track(0))); // a send is no lane of the fader
}

TEST_CASE("MIDI import gives a song whose send only comes later the reverb bus",
          "[io][midi][effects]") {
    const auto imported =
        importMidi(smf({on(0, 0, 60), control(480, 0, 91, 100), off(960, 0, 60)}));
    REQUIRE(imported.has_value());
    CHECK(imported->song.track(0).sends() == core::TrackSends{});
    CHECK(core::hasSendChanges(imported->song.track(0)));
    CHECK(imported->song.effects(core::ChainPlace::ofBus(core::Bus::Reverb)).size() == 1);
}

TEST_CASE("MIDI export writes a send that moves as controller 91 and reads it back",
          "[io][midi][effects]") {
    core::Song song = twoTracks();
    song.appendMeasures(1);
    addNotes(song, 1);
    song.track(1).setSends({.reverb = 0.5});
    song.setMixChanges(1,
                       {{.measure = 0,
                         .offset = core::Fraction(1, 2),
                         .parameter = core::MixParameter::ReverbSend,
                         .value = 1.0},
                        {.measure = 1, .parameter = core::MixParameter::ReverbSend, .value = 0.0}});
    const auto exported = exportMidi(song);
    // 64 from the start, 127 half-way into the measure, 0 in the next, on the
    // second track's channel.
    CHECK(countOf(exported.data, std::string{'\xB1', 91, 64}) == 1);
    CHECK(countOf(exported.data, std::string{'\xB1', 91, 127}) == 1);
    CHECK(countOf(exported.data, std::string{'\xB1', 91, 0}) == 1);
    CHECK(countOf(exported.data, std::string{'\xB0', 91}) == 0);
    CHECK(exported.warnings.empty());
    const auto back = importMidi(bytesOf(exported.data));
    REQUIRE(back.has_value());
    const core::Song& again = back->song;
    REQUIRE(again.trackCount() == 2);
    CHECK(again.track(1).sends().reverb == 64.0 / 127.0);
    const auto changes = std::ranges::to<std::vector<core::MixChange>>(
        core::changesOf(again.track(1), core::MixParameter::ReverbSend));
    REQUIRE(changes.size() == 2);
    CHECK(changes[0].offset == core::Fraction(1, 2));
    CHECK(changes[0].value == 1.0);
    CHECK(changes[1].measure == 1);
    CHECK(changes[1].value == 0.0);
}

TEST_CASE("MIDI export steps a gradual send on one value at a time", "[io][midi][effects]") {
    core::Song song = twoTracks();
    addNotes(song, 1);
    song.track(1).setSends({.reverb = 0.5});
    song.setMixChanges(1, {{.measure = 0,
                            .offset = core::Fraction(1, 8),
                            .parameter = core::MixParameter::ReverbSend,
                            .value = 0.0,
                            .gradual = true},
                           {.measure = 0,
                            .offset = core::Fraction(1, 2),
                            .parameter = core::MixParameter::ReverbSend,
                            .value = 1.0}});
    const auto exported = exportMidi(song);
    // Running status leaves the status byte out of all but the first, so read it
    // back: the standing 64, then 0 to 127, every value between as a change.
    const auto back = importMidi(bytesOf(exported.data));
    REQUIRE(back.has_value());
    REQUIRE(back->song.trackCount() == 2);
    CHECK(back->song.track(1).sends().reverb == 64.0 / 127.0);
    const auto changes = std::ranges::to<std::vector<core::MixChange>>(
        core::changesOf(back->song.track(1), core::MixParameter::ReverbSend));
    REQUIRE(changes.size() == 128);
    CHECK(changes.front().value == 0.0);
    CHECK(changes.back().value == 1.0);
    CHECK_FALSE(changes.front().gradual);
}

TEST_CASE("MIDI export writes the reverb send as controller 91 and reads it back",
          "[io][midi][effects]") {
    core::Song song = twoTracks();
    song.track(0).setSends({.reverb = 0.5});
    const auto exported = exportMidi(song);
    // 0.5 of 127, rounded: 64, on the first track's channel only.
    CHECK(countOf(exported.data, std::string{'\xB0', 91, 64}) == 1);
    CHECK(countOf(exported.data, std::string{'\xB1', 91, 64}) == 0);
    const auto back = importMidi(bytesOf(exported.data));
    REQUIRE(back.has_value());
    REQUIRE(back->song.trackCount() == 2);
    CHECK(back->song.track(0).sends().reverb == 64.0 / 127.0);
    CHECK(back->song.track(1).sends() == core::TrackSends{});
    CHECK(back->song.effects(core::ChainPlace::ofBus(core::Bus::Reverb)).size() == 1);
    // The reverb the import added says nothing when the song goes out again.
    CHECK(exportMidi(back->song).warnings.empty());
}

TEST_CASE("MIDI export of a song without sends writes no controller 91", "[io][midi][effects]") {
    const auto exported = exportMidi(twoTracks());
    CHECK(countOf(exported.data, std::string{'\xB0', 91}) == 0);
    CHECK(exported.warnings.empty());
}

TEST_CASE("MIDI export lists the effects it cannot hold", "[io][midi][effects]") {
    core::Song song = twoTracks();
    song.track(0).setSends({.reverb = 0.25, .delay = 0.5});
    song.setEffects(core::ChainPlace::ofTrack(0), {core::Effect::of(core::EffectKind::Saturation)});
    core::Effect gain = core::Effect::of(core::EffectKind::Utility);
    gain.values[0] = -6.0;
    song.setEffects(core::ChainPlace::ofBus(core::Bus::Master), {gain});
    const auto exported = exportMidi(song);
    const std::string who = song.track(0).name();
    CHECK(has(ghostnote::core::toStrings(exported.warnings), who + ": delay send dropped"));
    CHECK(has(ghostnote::core::toStrings(exported.warnings), who + ": effects dropped"));
    CHECK(has(ghostnote::core::toStrings(exported.warnings), "master effects dropped"));
    CHECK_FALSE(has(ghostnote::core::toStrings(exported.warnings), "reverb effects dropped"));
}

TEST_CASE("MIDI export says a delay send that moves is dropped", "[io][midi][effects]") {
    core::Song song = twoTracks();
    song.setMixChanges(1,
                       {{.measure = 0, .parameter = core::MixParameter::DelaySend, .value = 0.5}});
    const auto exported = exportMidi(song);
    CHECK(has(ghostnote::core::toStrings(exported.warnings),
              song.track(1).name() + ": delay send dropped"));
}
