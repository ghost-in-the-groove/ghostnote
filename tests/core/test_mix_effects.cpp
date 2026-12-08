// SPDX-License-Identifier: AGPL-3.0-or-later
// Mixing effects in the model (ADR-0340): each kind's parameters, the chains a
// song holds on its tracks, buses and master, the sends, and the edits of a
// chain, each one undo step.
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/document.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/song.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstddef>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

using ghostnote::core::addEffect;
using ghostnote::core::approximateBytes;
using ghostnote::core::Bus;
using ghostnote::core::bypassEffect;
using ghostnote::core::ChainPlace;
using ghostnote::core::changesSound;
using ghostnote::core::changeTrackSends;
using ghostnote::core::checkEffects;
using ghostnote::core::Document;
using ghostnote::core::Effect;
using ghostnote::core::EffectKind;
using ghostnote::core::effectParameters;
using ghostnote::core::findInstrumentPreset;
using ghostnote::core::kMaxEffects;
using ghostnote::core::moveEffect;
using ghostnote::core::parameterIndex;
using ghostnote::core::ParameterUnit;
using ghostnote::core::removeEffect;
using ghostnote::core::setEffectParameter;
using ghostnote::core::Song;
using ghostnote::core::Track;
using ghostnote::core::TrackSends;
using ghostnote::core::UtilityParameter;

namespace {

Song twoTracks() {
    Song song;
    const auto* guitar = findInstrumentPreset("electric-guitar");
    const auto* bass = findInstrumentPreset("electric-bass");
    REQUIRE(guitar != nullptr);
    REQUIRE(bass != nullptr);
    song.addTrack(Track::fromPreset(*guitar));
    song.addTrack(Track::fromPreset(*bass));
    song.appendMeasures(2);
    return song;
}

Effect utility(double gain) {
    Effect effect = Effect::of(EffectKind::Utility);
    effect.values[UtilityParameter::kGain] = gain;
    return effect;
}

} // namespace

TEST_CASE("mix effects: the utility's parameters are named, in order, with their defaults",
          "[core][effects]") {
    const auto parameters = effectParameters(EffectKind::Utility);
    REQUIRE(parameters.size() == 4);
    CHECK(parameters[UtilityParameter::kGain].name == "gain");
    CHECK(parameters[UtilityParameter::kGain].unit == ParameterUnit::Decibels);
    CHECK(parameters[UtilityParameter::kPhase].unit == ParameterUnit::Switch);
    CHECK(parameters[UtilityParameter::kMono].name == "mono");
    CHECK(parameters[UtilityParameter::kWidth].initial == 100.0);
    CHECK(parameterIndex(EffectKind::Utility, "width") == UtilityParameter::kWidth);
    CHECK_FALSE(parameterIndex(EffectKind::Utility, "drive").has_value());

    const Effect fresh = Effect::of(EffectKind::Utility);
    CHECK(fresh.values == std::vector<double>{0.0, 0.0, 0.0, 100.0});
    CHECK_FALSE(fresh.bypassed);
    // At its defaults a utility leaves the sound as it is; bypassed, any.
    CHECK_FALSE(changesSound(fresh));
    CHECK(changesSound(utility(-6.0)));
    Effect bypassed = utility(-6.0);
    bypassed.bypassed = true;
    CHECK_FALSE(changesSound(bypassed));
}

TEST_CASE("mix effects: a song holds no effect until given one, and nothing more",
          "[core][effects]") {
    Song song = twoTracks();
    CHECK(song.effects(ChainPlace::ofTrack(0)).empty());
    CHECK(song.effects(ChainPlace::ofBus(Bus::Reverb)).empty());
    CHECK(song.effects(ChainPlace::ofBus(Bus::Delay)).empty());
    CHECK(song.effects(ChainPlace::ofBus(Bus::Master)).empty());
    CHECK(song.track(1).sends() == TrackSends{});
    const std::size_t before = approximateBytes(song.track(0));

    song.setEffects(ChainPlace::ofTrack(0), {utility(-6.0), Effect::of(EffectKind::Utility)});
    song.setEffects(ChainPlace::ofBus(Bus::Master), {utility(3.0)});
    CHECK(song.track(0).effects().size() == 2);
    CHECK(song.effects(ChainPlace::ofBus(Bus::Master)).front().values[0] == 3.0);
    // The bytes a track holds count its effects' values.
    CHECK(approximateBytes(song.track(0)) >= before + (8 * sizeof(double)));

    // A song equals another only with the same effects.
    Song other = twoTracks();
    CHECK_FALSE(other == song);
    other.setEffects(ChainPlace::ofTrack(0), song.track(0).effects());
    other.setEffects(ChainPlace::ofBus(Bus::Master), song.effects(ChainPlace::ofBus(Bus::Master)));
    CHECK(other == song);
}

TEST_CASE("mix effects: a chain or a send out of range is refused and nothing changes",
          "[core][effects]") {
    Song song = twoTracks();
    song.setEffects(ChainPlace::ofTrack(1), {utility(-3.0)});
    const Song before = song;

    CHECK_THROWS_AS(song.setEffects(ChainPlace::ofTrack(1), {utility(30.0)}),
                    std::invalid_argument);
    CHECK_THROWS_AS(song.setEffects(ChainPlace::ofTrack(1),
                                    {utility(std::numeric_limits<double>::quiet_NaN())}),
                    std::invalid_argument);
    Effect halfOn = Effect::of(EffectKind::Utility);
    halfOn.values[UtilityParameter::kMono] = 0.5;
    CHECK_THROWS_AS(song.setEffects(ChainPlace::ofTrack(1), {halfOn}), std::invalid_argument);
    Effect shortOfValues = Effect::of(EffectKind::Utility);
    shortOfValues.values.pop_back();
    CHECK_THROWS_AS(song.setEffects(ChainPlace::ofTrack(1), {shortOfValues}),
                    std::invalid_argument);
    const std::vector<Effect> tooMany(kMaxEffects + 1, Effect::of(EffectKind::Utility));
    CHECK_THROWS_AS(checkEffects(tooMany), std::invalid_argument);
    CHECK_THROWS_AS(song.setEffects(ChainPlace::ofTrack(1), tooMany), std::invalid_argument);
    CHECK_THROWS_AS(song.setEffects(ChainPlace::ofTrack(2), {}), std::out_of_range);
    CHECK_THROWS_AS(song.track(0).setSends({.reverb = 1.5}), std::invalid_argument);
    CHECK_THROWS_AS(song.track(0).setSends({.delay = -0.1}), std::invalid_argument);
    CHECK(song == before);
}

TEST_CASE("mix effects: each edit of a chain is one undo step that says what it did",
          "[core][effects]") {
    Document doc(twoTracks());
    const ChainPlace master = ChainPlace::ofBus(Bus::Master);
    const ChainPlace guitar = ChainPlace::ofTrack(0);

    auto added = addEffect(doc.song(), guitar, EffectKind::Utility);
    REQUIRE(added != nullptr);
    CHECK(added->name() == "Add effect");
    // Not drawn, but heard.
    CHECK_FALSE(added->changes().notation);
    CHECK(added->changes().sound);
    doc.execute(std::move(added));
    doc.execute(setEffectParameter(doc.song(), guitar, 0, UtilityParameter::kGain, -12.0));
    // Before the first one.
    doc.execute(addEffect(doc.song(), guitar, EffectKind::Utility, 0));
    REQUIRE(doc.song().track(0).effects().size() == 2);
    CHECK(doc.song().track(0).effects()[0].values[0] == 0.0);
    CHECK(doc.song().track(0).effects()[1].values[0] == -12.0);

    auto moved = moveEffect(doc.song(), guitar, 1, 0);
    REQUIRE(moved != nullptr);
    CHECK(moved->name() == "Move effect");
    doc.execute(std::move(moved));
    CHECK(doc.song().track(0).effects()[0].values[0] == -12.0);

    auto bypassed = bypassEffect(doc.song(), guitar, 0, true);
    REQUIRE(bypassed != nullptr);
    CHECK(bypassed->name() == "Bypass effect");
    doc.execute(std::move(bypassed));
    CHECK(doc.song().track(0).effects()[0].bypassed);
    auto on = bypassEffect(doc.song(), guitar, 0, false);
    REQUIRE(on != nullptr);
    CHECK(on->name() == "Turn effect on");

    doc.execute(addEffect(doc.song(), master, EffectKind::Utility));
    auto removed = removeEffect(doc.song(), master, 0);
    REQUIRE(removed != nullptr);
    CHECK(removed->name() == "Remove effect");
    doc.execute(std::move(removed));
    CHECK(doc.song().effects(master).empty());

    auto sent = changeTrackSends(doc.song(), 1, {.reverb = 0.5, .delay = 0.25});
    REQUIRE(sent != nullptr);
    CHECK(sent->name() == "Change sends");
    CHECK(sent->changes().sound);
    doc.execute(std::move(sent));
    CHECK(doc.song().track(1).sends() == TrackSends{.reverb = 0.5, .delay = 0.25});

    // Undone one step at a time, back to a song with no effect.
    CHECK(doc.undoCount() == 8);
    while (doc.canUndo()) {
        doc.undo();
    }
    CHECK(doc.song() == twoTracks());
    while (doc.canRedo()) {
        doc.redo();
    }
    CHECK(doc.song().track(0).effects().size() == 2);
    CHECK(doc.song().track(1).sends().delay == 0.25);
}

TEST_CASE("mix effects: an edit that changes nothing is none, one out of range throws",
          "[core][effects]") {
    Song song = twoTracks();
    song.setEffects(ChainPlace::ofTrack(0), {utility(-6.0)});
    const ChainPlace guitar = ChainPlace::ofTrack(0);
    CHECK(moveEffect(song, guitar, 0, 0) == nullptr);
    CHECK(bypassEffect(song, guitar, 0, false) == nullptr);
    CHECK(setEffectParameter(song, guitar, 0, UtilityParameter::kGain, -6.0) == nullptr);
    CHECK(changeTrackSends(song, 0, {}) == nullptr);

    CHECK_THROWS_AS(removeEffect(song, guitar, 1), std::out_of_range);
    CHECK_THROWS_AS(moveEffect(song, guitar, 0, 1), std::out_of_range);
    CHECK_THROWS_AS(bypassEffect(song, guitar, 3, true), std::out_of_range);
    CHECK_THROWS_AS(setEffectParameter(song, guitar, 0, 9, 1.0), std::out_of_range);
    CHECK_THROWS_AS(setEffectParameter(song, guitar, 0, UtilityParameter::kGain, 25.0),
                    std::invalid_argument);
    CHECK_THROWS_AS(setEffectParameter(song, guitar, 0, UtilityParameter::kPhase, 2.0),
                    std::invalid_argument);
    CHECK_THROWS_AS(addEffect(song, guitar, EffectKind::Utility, 2), std::out_of_range);
    CHECK_THROWS_AS(addEffect(song, ChainPlace::ofTrack(5), EffectKind::Utility),
                    std::out_of_range);
    CHECK_THROWS_AS(changeTrackSends(song, 0, {.reverb = 2.0}), std::invalid_argument);

    song.setEffects(guitar, std::vector<Effect>(kMaxEffects, Effect::of(EffectKind::Utility)));
    CHECK_THROWS_AS(addEffect(song, guitar, EffectKind::Utility), std::invalid_argument);
}

TEST_CASE("mix effects: a track's chain and sends go with it", "[core][effects]") {
    Song song = twoTracks();
    song.setEffects(ChainPlace::ofTrack(1), {utility(-9.0)});
    song.track(1).setSends({.reverb = 0.3});
    Track moved = song.takeTrack(1);
    CHECK(moved.effects().size() == 1);
    CHECK(moved.sends().reverb == 0.3);
    song.insertTrack(0, std::move(moved));
    CHECK(song.track(0).effects().front().values[0] == -9.0);
    CHECK(song.track(1).effects().empty());
    // Measures inserted or removed leave every chain as it is.
    song.setEffects(ChainPlace::ofBus(Bus::Delay), {utility(2.0)});
    song.insertMeasures(0, 3);
    song.removeMeasures(1, 2);
    CHECK(song.effects(ChainPlace::ofBus(Bus::Delay)).size() == 1);
    CHECK(song.track(0).effects().size() == 1);
}
