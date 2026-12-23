// SPDX-License-Identifier: AGPL-3.0-or-later
// A song heard without its effects, to compare (ADR-0484): songWithoutEffects()
// bypasses the tracks' chains and silences what they send, and leaves the rest
// and the song it was given alone.
#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/song_without_effects.hpp>

#include <catch2/catch_test_macros.hpp>

namespace core = ghostnote::core;

namespace {

core::Song mixed() {
    core::Song song;
    song.addTrack(core::Track::fromPreset(*core::findInstrumentPreset("electric-guitar")));
    song.addTrack(core::Track::fromPreset(*core::findInstrumentPreset("electric-bass")));
    song.appendMeasures(2);
    song.setEffects(core::ChainPlace::ofTrack(0), {core::Effect::of(core::EffectKind::Equalizer),
                                                   core::Effect::of(core::EffectKind::Compressor)});
    song.setEffects(core::ChainPlace::ofBus(core::Bus::Master),
                    {core::Effect::of(core::EffectKind::Limiter)});
    song.track(0).setSends({.reverb = 0.4, .delay = 0.2});
    return song;
}

} // namespace

TEST_CASE("songWithoutEffects: the tracks' effects are bypassed and send nothing",
          "[core][effects]") {
    const core::Song song = mixed();
    const core::Song heard = core::songWithoutEffects(song);

    REQUIRE(heard.track(0).effects().size() == 2);
    CHECK(heard.track(0).effects()[0].bypassed);
    CHECK(heard.track(0).effects()[1].bypassed);
    CHECK(heard.track(0).effects()[1].id == song.track(0).effects()[1].id);
    CHECK(heard.track(0).sends() == core::TrackSends{});
    // The master's chain and the tracks without effects are as they were.
    const auto master = core::ChainPlace::ofBus(core::Bus::Master);
    CHECK(heard.effects(master) == song.effects(master));
    CHECK(heard.track(1) == song.track(1));
    CHECK_FALSE(song.track(0).effects()[0].bypassed);
}

TEST_CASE("songWithoutEffects: a send that moves goes, a volume that moves stays",
          "[core][effects]") {
    core::Song song = mixed();
    CHECK_FALSE(core::movesSends(song));
    song.setMixChanges(
        0, {{.measure = 1, .offset = {}, .parameter = core::MixParameter::ReverbSend, .value = 0.9},
            {.measure = 1, .offset = {}, .parameter = core::MixParameter::Volume, .value = 0.5}});
    CHECK(core::movesSends(song));

    const core::Song heard = core::songWithoutEffects(song);
    CHECK_FALSE(core::movesSends(heard));
    REQUIRE(heard.track(0).mixChanges().size() == 1);
    CHECK(heard.track(0).mixChanges()[0].parameter == core::MixParameter::Volume);
}

TEST_CASE("songWithEffectFlipped: one effect is heard the other way", "[core][effects]") {
    const core::Song song = mixed();
    const auto place = core::ChainPlace::ofTrack(0);
    const core::EffectId id = song.track(0).effects()[1].id;

    const core::Song off = core::songWithEffectFlipped(song, {place, id});
    CHECK_FALSE(off.track(0).effects()[0].bypassed);
    CHECK(off.track(0).effects()[1].bypassed);
    CHECK_FALSE(song.track(0).effects()[1].bypassed);
    CHECK(core::songWithEffectFlipped(off, {place, id}).track(0) == song.track(0));

    // The master's too; one that is not there, or a track that went, changes nothing.
    const auto master = core::ChainPlace::ofBus(core::Bus::Master);
    CHECK(core::songWithEffectFlipped(song, {master, song.effects(master)[0].id})
              .effects(master)[0]
              .bypassed);
    CHECK(core::songWithEffectFlipped(song, {place, 9999}).track(0) == song.track(0));
    CHECK(core::songWithEffectFlipped(song, {core::ChainPlace::ofTrack(7), id}).track(0) ==
          song.track(0));
}
