// SPDX-License-Identifier: AGPL-3.0-or-later
// What Guitar Pro files hold of the mixing effects (ADR-0347): the channel's
// reverb as a track's send, the rest as import losses. The files are written
// by tests/corpus/gp/generate_binary.py.
#include <ghostnote/core/mix_changes.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/io/guitar_pro.hpp>
#include <ghostnote/io/midi.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <ranges>
#include <string>
#include <vector>

namespace core = ghostnote::core;
using ghostnote::io::ImportResult;

namespace {

ImportResult load(const std::string& name) {
    auto result = ghostnote::io::importGuitarProFile(std::filesystem::path(GHOSTNOTE_CORPUS_DIR) /
                                                     "gp" / name);
    if (!result) {
        FAIL(result.error().message);
    }
    return *result;
}

bool has(const ImportResult& result, const std::string& line) {
    return std::ranges::find(result.warnings, line) != result.warnings.end();
}

} // namespace

TEST_CASE("Guitar Pro 5: a channel's reverb is the track's send, on the song's reverb",
          "[io][guitarpro][effects]") {
    const ImportResult result = load("channel-effects-v5.gp5");
    const core::Song& song = result.song;
    REQUIRE(song.trackCount() == 4);
    CHECK(song.track(0).sends() == core::TrackSends{.reverb = 0.75});
    // A mix table on the very first beat sets the track's own: 4 of 16.
    CHECK(song.track(1).sends() == core::TrackSends{.reverb = 0.25});
    CHECK(song.track(2).sends() == core::TrackSends{.reverb = 0.75});
    CHECK(song.track(3).sends() == core::TrackSends{});
    // A send into an empty bus would only double the track: the bus gets a reverb.
    const auto& reverb = song.effects(core::ChainPlace::ofBus(core::Bus::Reverb));
    REQUIRE(reverb.size() == 1);
    // At its defaults, numbered first on its bus (ADR-0415).
    core::Effect atDefaults = core::Effect::of(core::EffectKind::Reverb);
    atDefaults.id = 1;
    CHECK(reverb[0] == atDefaults);
    CHECK(song.effects(core::ChainPlace::ofBus(core::Bus::Delay)).empty());
    CHECK(song.effects(core::ChainPlace::ofBus(core::Bus::Master)).empty());
    CHECK(song.track(0).effects().empty());
}

TEST_CASE("Guitar Pro 5: what the song has no place for is reported", "[io][guitarpro][effects]") {
    const ImportResult result = load("channel-effects-v5.gp5");
    CHECK(has(result, "Guitar: chorus dropped"));
    CHECK(has(result, "Bass: phaser dropped"));
    CHECK(has(result, "Piano: tremolo dropped"));
    CHECK(has(result, "Piano: tremolo changes dropped")); // 2 to 0
    // A reverb that moves is the track's send changing, not a loss (ADR-0456),
    // and one set to the level it already has is no change.
    CHECK_FALSE(has(result, "Bass: reverb changes dropped"));
    CHECK_FALSE(has(result, "Guitar: reverb changes dropped"));
    CHECK(has(result, "master equalizer dropped"));
    CHECK(has(result, "master reverb dropped"));
}

TEST_CASE("Guitar Pro 4: the channel's reverb reads as in 5, and there is no master",
          "[io][guitarpro][effects]") {
    const ImportResult result = load("channel-effects-v4.gp4");
    CHECK(result.song.track(0).sends().reverb == 0.75);
    CHECK(result.song.track(1).sends().reverb == 0.25);
    CHECK(has(result, "Guitar: chorus dropped"));
    CHECK_FALSE(has(result, "master equalizer dropped"));
    CHECK_FALSE(has(result, "master reverb dropped"));
}

TEST_CASE("A file without sends gets no reverb and no new warning", "[io][guitarpro][effects]") {
    const ImportResult result = load("start-mix.gp5");
    CHECK(result.song.effects(core::ChainPlace::ofBus(core::Bus::Reverb)).empty());
    for (std::size_t t = 0; t < result.song.trackCount(); ++t) {
        CHECK(result.song.track(t).sends() == core::TrackSends{});
    }
    CHECK(result.warnings.size() == 1); // the kit's instrument change, as before
}

TEST_CASE("Guitar Pro's reverb sends reach a MIDI file as controller 91",
          "[io][guitarpro][midi][effects]") {
    const ImportResult result = load("channel-effects-v5.gp5");
    const auto exported = ghostnote::io::exportMidi(result.song);
    const auto back = ghostnote::io::importMidi(
        std::vector<std::uint8_t>(exported.data.begin(), exported.data.end()));
    REQUIRE(back.has_value());
    REQUIRE(back->song.trackCount() == 4);
    // MIDI counts 127 steps, Guitar Pro 16: 12 of 16 is 95 of 127.
    CHECK_THAT(back->song.track(0).sends().reverb, Catch::Matchers::WithinAbs(0.75, 0.01));
    CHECK_THAT(back->song.track(1).sends().reverb, Catch::Matchers::WithinAbs(0.25, 0.01));
    // And so does the bass's send moving (see the test below).
    REQUIRE_FALSE(core::changesOf(back->song.track(1), core::MixParameter::ReverbSend).empty());
}

TEST_CASE("Guitar Pro 5: a mix table's reverb is a change of the track's send",
          "[io][guitarpro][effects]") {
    const ImportResult result = load("channel-effects-v5.gp5");
    const core::Track& bass = result.song.track(1);
    // From 4 of 16 on the second beat, rising in a line over two beats to 16,
    // reached on the fourth.
    const auto sends = std::ranges::to<std::vector<core::MixChange>>(
        core::changesOf(bass, core::MixParameter::ReverbSend));
    REQUIRE(sends.size() == 2);
    CHECK(sends[0] == core::MixChange{.measure = 0,
                                      .offset = core::Fraction(1, 4),
                                      .parameter = core::MixParameter::ReverbSend,
                                      .value = 0.25,
                                      .gradual = true});
    CHECK(sends[1] == core::MixChange{.measure = 0,
                                      .offset = core::Fraction(3, 4),
                                      .parameter = core::MixParameter::ReverbSend,
                                      .value = 1.0});
    // The others have none.
    CHECK_FALSE(core::hasSendChanges(result.song.track(0)));
    CHECK_FALSE(core::hasSendChanges(result.song.track(2)));
    CHECK(core::startValue(bass, core::MixParameter::ReverbSend) == 0.25);
}
