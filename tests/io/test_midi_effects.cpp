// SPDX-License-Identifier: AGPL-3.0-or-later
// MIDI's effect controllers (ADR-0347): controller 91, the reverb send, is a
// track's send both ways; controller 93, the chorus, and sends that move
// during the song are reported as import losses.
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/io/midi.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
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

TEST_CASE("MIDI import reports the chorus and moving sends as losses", "[io][midi][effects]") {
    const auto imported = importMidi(smf(
        {control(0, 0, 91, 40), control(0, 0, 93, 60), control(0, 1, 91, 0), control(0, 2, 91, 0),
         on(0, 0, 60), on(0, 1, 62), on(0, 2, 64), control(240, 0, 91, 80), // moves, and comes back
         control(240, 0, 91, 40), control(600, 1, 91, 0),            // the send it already has
         off(960, 0, 60), off(960, 1, 62), control(1000, 2, 91, 70), // a send from nothing
         off(1440, 2, 64)}));
    REQUIRE(imported.has_value());
    const core::Song& song = imported->song;
    REQUIRE(song.trackCount() == 3);
    CHECK(song.track(0).sends().reverb == 40.0 / 127.0); // the one it starts with
    CHECK(song.track(2).sends().reverb == 0.0);
    // The three tracks share a name, so the warnings count: the chorus once,
    // the moving sends twice (tracks 0 and 2; track 1 set the one it had).
    const std::string who = song.track(0).name();
    CHECK(has(imported->warnings, who + ": chorus send dropped"));
    CHECK(has(imported->warnings, who + ": reverb send changes dropped (2 times)"));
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
    CHECK(has(exported.warnings, who + ": delay send dropped"));
    CHECK(has(exported.warnings, who + ": effects dropped"));
    CHECK(has(exported.warnings, "master effects dropped"));
    CHECK_FALSE(has(exported.warnings, "reverb effects dropped"));
}
