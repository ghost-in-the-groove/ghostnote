// SPDX-License-Identifier: AGPL-3.0-or-later
// Mixing effects in the model (ADR-0340): each kind's parameters, the chains a
// song holds on its tracks, buses and master, the sends, and the edits of a
// chain, each one undo step.
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/document.hpp>
#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/song.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstddef>
#include <limits>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

using ghostnote::core::addEffect;
using ghostnote::core::approximateBytes;
using ghostnote::core::Bus;
using ghostnote::core::bypassEffect;
using ghostnote::core::ChainPlace;
using ghostnote::core::changeEffect;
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
    REQUIRE(parameters.size() == 6);
    CHECK(parameters[UtilityParameter::kGain].name == "gain");
    CHECK(parameters[UtilityParameter::kGain].unit == ParameterUnit::Decibels);
    CHECK(parameters[UtilityParameter::kPhase].unit == ParameterUnit::Switch);
    CHECK(parameters[UtilityParameter::kMono].name == "mono");
    CHECK(parameters[UtilityParameter::kWidth].initial == 100.0);
    CHECK(parameterIndex(EffectKind::Utility, "width") == UtilityParameter::kWidth);
    CHECK(parameters[UtilityParameter::kSwap].unit == ParameterUnit::Switch);
    // The lows kept mono below a frequency, off at 0 (ADR-0386).
    CHECK(parameters[UtilityParameter::kMonoBelow].name == "mono-below");
    CHECK(parameters[UtilityParameter::kMonoBelow].unit == ParameterUnit::Hertz);
    CHECK(parameters[UtilityParameter::kMonoBelow].initial == 0.0);
    CHECK(parameters[UtilityParameter::kMonoBelow].max == 500.0);
    CHECK_FALSE(parameterIndex(EffectKind::Utility, "drive").has_value());

    const Effect fresh = Effect::of(EffectKind::Utility);
    CHECK(fresh.values == std::vector<double>{0.0, 0.0, 0.0, 100.0, 0.0, 0.0});
    CHECK_FALSE(fresh.bypassed);
    // At its defaults a utility leaves the sound as it is; bypassed, any.
    CHECK_FALSE(changesSound(fresh));
    CHECK(changesSound(utility(-6.0)));
    Effect swapped = Effect::of(EffectKind::Utility);
    swapped.values[UtilityParameter::kSwap] = 1.0;
    CHECK(changesSound(swapped));
    Effect monoLows = Effect::of(EffectKind::Utility);
    monoLows.values[UtilityParameter::kMonoBelow] = 120.0;
    CHECK(changesSound(monoLows));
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

TEST_CASE("mix effects: the eq's output and 24 bands of six parameters each",
          "[core][effects][eq]") {
    using EqP = ghostnote::core::EqParameter;
    using ghostnote::core::EqShape;
    const auto parameters = effectParameters(EffectKind::Equalizer);
    REQUIRE(parameters.size() == 1 + (24 * 6) + 2);
    CHECK(parameters[EqP::kOutput].name == "output");
    CHECK(parameters[EqP::kWarmth].name == "warmth");
    CHECK(parameters[EqP::kWarmth].unit == ParameterUnit::Percent);
    CHECK(parameters[EqP::kWarmth].initial == 0.0);
    CHECK(parameterIndex(EffectKind::Equalizer, "warmth") == EqP::kWarmth);
    CHECK(parameters[EqP::kAutoGain].name == "auto-gain");
    CHECK(parameters[EqP::kAutoGain].unit == ParameterUnit::Switch);
    CHECK(parameters[EqP::kAutoGain].initial == 0.0);
    CHECK(parameters.size() == EqP::kAutoGain + 1);
    CHECK(parameters[EqP::of(0, EqP::kShape)].name == "band0-shape");
    CHECK(parameters[EqP::of(0, EqP::kShape)].unit == ParameterUnit::Choice);
    CHECK(parameters[EqP::of(0, EqP::kShape)].choices.size() == 7);
    CHECK(parameters[EqP::of(7, EqP::kFrequency)].name == "band7-frequency");
    CHECK(parameters[EqP::of(7, EqP::kFrequency)].unit == ParameterUnit::Hertz);
    CHECK(parameters[EqP::of(23, EqP::kBypass)].name == "band23-bypass");
    CHECK(parameters[EqP::of(12, EqP::kQ)].initial == 0.707);
    CHECK(parameterIndex(EffectKind::Equalizer, "band11-slope") == EqP::of(11, EqP::kSlope));
    CHECK_FALSE(parameterIndex(EffectKind::Equalizer, "band24-gain").has_value());
    const auto repeated = ghostnote::core::repeatedParameters(EffectKind::Equalizer);
    CHECK(repeated.prefix == "band");
    CHECK(repeated.first == EqP::kFirstBand);
    CHECK(repeated.size == EqP::kPerBand);
    CHECK(repeated.count == EqP::kBands);
    CHECK(ghostnote::core::repeatedParameters(EffectKind::Utility).count == 0);

    // A choice is a whole number within its list.
    const auto& shape = parameters[EqP::of(0, EqP::kShape)];
    CHECK(shape.allows(6.0));
    CHECK_FALSE(shape.allows(7.0));
    CHECK_FALSE(shape.allows(1.5));

    // Fresh, it changes nothing; a band of no shape, a bell at 0 dB and a
    // bypassed band neither; a cut, a notch and an output gain do.
    Effect eq = Effect::of(EffectKind::Equalizer);
    CHECK_FALSE(changesSound(eq));
    ghostnote::core::setEqBand(eq.values, 3, {.shape = EqShape::Bell});
    CHECK_FALSE(changesSound(eq));
    ghostnote::core::setEqBand(eq.values, 4, {.shape = EqShape::LowCut, .bypassed = true});
    CHECK_FALSE(changesSound(eq));
    ghostnote::core::setEqBand(eq.values, 5, {.shape = EqShape::Notch});
    CHECK(changesSound(eq));
    CHECK(ghostnote::core::eqBand(eq.values, 5).shape == EqShape::Notch);
    Effect louder = Effect::of(EffectKind::Equalizer);
    louder.values[EqP::kOutput] = 3.0;
    CHECK(changesSound(louder));
    // Its warmth bends the sound whatever the bands do (ADR-0412).
    Effect warm = Effect::of(EffectKind::Equalizer);
    warm.values[EqP::kWarmth] = 10.0;
    CHECK(changesSound(warm));
}

TEST_CASE("mix effects: bands added, changed and removed, each one undo step",
          "[core][effects][eq]") {
    using ghostnote::core::EqBand;
    using ghostnote::core::EqShape;
    using ghostnote::core::EqSlope;
    Document doc(twoTracks());
    const ChainPlace guitar = ChainPlace::ofTrack(0);
    doc.execute(addEffect(doc.song(), guitar, EffectKind::Utility));
    doc.execute(addEffect(doc.song(), guitar, EffectKind::Equalizer));
    const auto band = [&](std::size_t b) {
        return ghostnote::core::eqBand(doc.song().track(0).effects()[1].values, b);
    };

    const EqBand bell{.shape = EqShape::Bell, .frequency = 250.0, .gain = -4.0, .q = 2.0};
    auto added = ghostnote::core::addEqBand(doc.song(), guitar, 1, bell);
    REQUIRE(added != nullptr);
    CHECK(added->name() == "Add band");
    CHECK(added->changes().sound);
    CHECK_FALSE(added->changes().notation);
    doc.execute(std::move(added));
    const EqBand cut{.shape = EqShape::LowCut, .frequency = 80.0, .slope = EqSlope::TwentyFour};
    doc.execute(ghostnote::core::addEqBand(doc.song(), guitar, 1, cut));
    // Past the four bands the macros set up (ADR-0417, ADR-0424).
    CHECK(band(0) == EqBand{});
    CHECK(band(4) == bell);
    CHECK(band(5) == cut);

    // Removed, a band frees its place, which the next band takes.
    auto removed = ghostnote::core::removeEqBand(doc.song(), guitar, 1, 4);
    REQUIRE(removed != nullptr);
    CHECK(removed->name() == "Remove band");
    doc.execute(std::move(removed));
    CHECK(band(4) == EqBand{});
    CHECK(band(5) == cut);
    const EqBand shelf{.shape = EqShape::HighShelf, .frequency = 8000.0, .gain = 3.0};
    doc.execute(ghostnote::core::addEqBand(doc.song(), guitar, 1, shelf));
    CHECK(band(4) == shelf);

    EqBand moved = cut;
    moved.frequency = 100.0;
    auto changed = ghostnote::core::changeEqBand(doc.song(), guitar, 1, 5, moved);
    REQUIRE(changed != nullptr);
    CHECK(changed->name() == "Change band");
    doc.execute(std::move(changed));
    CHECK(band(5).frequency == 100.0);
    CHECK(ghostnote::core::changeEqBand(doc.song(), guitar, 1, 5, moved) == nullptr);

    CHECK(doc.undoCount() == 7);
    doc.undo();
    CHECK(band(5).frequency == 80.0);

    // What is refused.
    const Song& song = doc.song();
    CHECK_THROWS_AS(ghostnote::core::addEqBand(song, guitar, 0, bell), std::invalid_argument);
    CHECK_THROWS_AS(ghostnote::core::addEqBand(song, guitar, 1, EqBand{}), std::invalid_argument);
    EqBand loud = bell;
    loud.gain = 31.0;
    CHECK_THROWS_AS(ghostnote::core::addEqBand(song, guitar, 1, loud), std::invalid_argument);
    CHECK_THROWS_AS(ghostnote::core::removeEqBand(song, guitar, 1, 0), std::invalid_argument);
    CHECK_THROWS_AS(ghostnote::core::removeEqBand(song, guitar, 1, 24), std::out_of_range);
    CHECK_THROWS_AS(ghostnote::core::changeEqBand(song, guitar, 1, 30, bell), std::out_of_range);
    CHECK_THROWS_AS(ghostnote::core::addEqBand(song, guitar, 2, bell), std::out_of_range);

    // Full at 24: the macros' bands taken last.
    Song full = doc.song();
    for (std::size_t b = 2; b < 24; ++b) {
        if (b == 20) {
            CHECK(ghostnote::core::eqBand(full.track(0).effects()[1].values, 0).shape ==
                  EqShape::None);
        }
        auto command = ghostnote::core::addEqBand(full, guitar, 1, bell);
        command->apply(full);
    }
    CHECK(ghostnote::core::eqBand(full.track(0).effects()[1].values, 3).shape == EqShape::Bell);
    CHECK_FALSE(ghostnote::core::firstFreeEqBand(full.track(0).effects()[1].values));
    CHECK_THROWS_AS(ghostnote::core::addEqBand(full, guitar, 1, bell), std::invalid_argument);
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

TEST_CASE("mix effects: the compressor's parameters, a ratio up to infinity and its characters",
          "[core][effects][compressor]") {
    using CompP = ghostnote::core::CompressorParameter;
    const auto parameters = effectParameters(EffectKind::Compressor);
    REQUIRE(parameters.size() == 21);
    CHECK(ghostnote::core::nameOf(EffectKind::Compressor) == "compressor");
    CHECK(parameters[CompP::kThreshold].name == "threshold");
    CHECK(parameters[CompP::kThreshold].initial == -18.0);
    CHECK(parameters[CompP::kRatio].unit == ParameterUnit::Ratio);
    CHECK(parameters[CompP::kAttack].unit == ParameterUnit::Milliseconds);
    CHECK(parameters[CompP::kCharacter].choices.size() == 4);
    CHECK(parameters[CompP::kCharacter].choices[3] == "opto");
    CHECK(parameterIndex(EffectKind::Compressor, "sidechain-hp") == CompP::kSidechainHp);
    CHECK(parameterIndex(EffectKind::Compressor, "oversample") == CompP::kOversample);
    // ADR-0412: a colour and the side chain heard, added at the end.
    CHECK(parameterIndex(EffectKind::Compressor, "colour") == CompP::kColour);
    CHECK(parameters[CompP::kColour].choices.size() == 5);
    CHECK(parameters[CompP::kColour].choices[4] == "clip");
    CHECK(parameters[CompP::kColourDrive].initial == 6.0);
    CHECK(parameters[CompP::kColourPlace].choices[1] == "before");
    CHECK(parameters[CompP::kColourLink].glides());
    CHECK_FALSE(parameters[CompP::kListen].glides());
    CHECK(parameterIndex(EffectKind::Compressor, "listen") == CompP::kListen);
    CHECK(parameters.size() == CompP::kListen + 1);
    CHECK(ghostnote::core::repeatedParameters(EffectKind::Compressor).count == 0);

    // A ratio of infinity is a limiter's, allowed; nothing beyond a number.
    const auto& ratio = parameters[CompP::kRatio];
    CHECK(ratio.allows(std::numeric_limits<double>::infinity()));
    CHECK(ratio.allows(1.0));
    CHECK_FALSE(ratio.allows(0.5));
    CHECK_FALSE(ratio.allows(std::numeric_limits<double>::quiet_NaN()));
    Effect limiter = Effect::of(EffectKind::Compressor);
    limiter.values[CompP::kRatio] = std::numeric_limits<double>::infinity();
    CHECK_NOTHROW(checkEffects(std::vector<Effect>{limiter}));

    // Fresh, it compresses; dry, at a ratio of 1 or a range of 0 it changes
    // nothing, unless a makeup lifts it.
    CHECK(changesSound(Effect::of(EffectKind::Compressor)));
    const auto with = [](std::size_t p, double value) {
        Effect effect = Effect::of(EffectKind::Compressor);
        effect.values[p] = value;
        return effect;
    };
    CHECK_FALSE(changesSound(with(CompP::kMix, 0.0)));
    CHECK_FALSE(changesSound(with(CompP::kRatio, 1.0)));
    CHECK_FALSE(changesSound(with(CompP::kRange, 0.0)));
    Effect lifted = with(CompP::kRatio, 1.0);
    lifted.values[CompP::kMakeup] = 2.0;
    CHECK(changesSound(lifted));
    lifted.values[CompP::kMix] = 0.0;
    CHECK_FALSE(changesSound(lifted));
    // A colour or the side chain heard changes it whatever the mix.
    Effect coloured = with(CompP::kMix, 0.0);
    coloured.values[CompP::kColour] = 2.0;
    CHECK(changesSound(coloured));
    Effect listening = with(CompP::kMix, 0.0);
    listening.values[CompP::kListen] = 1.0;
    CHECK(changesSound(listening));
}

TEST_CASE("mix effects: a compressor's edits are one undo step each",
          "[core][effects][compressor]") {
    using CompP = ghostnote::core::CompressorParameter;
    Document doc(twoTracks());
    const ChainPlace bass = ChainPlace::ofTrack(1);
    doc.execute(addEffect(doc.song(), bass, EffectKind::Compressor));
    doc.execute(setEffectParameter(doc.song(), bass, 0, CompP::kRatio,
                                   std::numeric_limits<double>::infinity()));
    doc.execute(setEffectParameter(doc.song(), bass, 0, CompP::kCharacter, 2.0));
    CHECK(std::isinf(doc.song().track(1).effects()[0].values[CompP::kRatio]));
    CHECK(doc.undoName() == "Change effect");
    doc.undo();
    doc.undo();
    CHECK(doc.song().track(1).effects()[0].values[CompP::kRatio] == 4.0);
    CHECK_THROWS_AS(setEffectParameter(doc.song(), bass, 0, CompP::kLookahead, 11.0),
                    std::invalid_argument);
}

namespace {

using ghostnote::core::EffectChange;
using ghostnote::core::EqParameter;
using ghostnote::core::Fraction;

EffectChange gainAt(std::size_t measure, Fraction offset, double value, bool gradual = false) {
    return {.measure = measure,
            .offset = offset,
            .parameter = UtilityParameter::kGain,
            .value = value,
            .gradual = gradual};
}

} // namespace

TEST_CASE("mix effects: an effect's changes are checked like its values", "[core][effects]") {
    Effect effect = utility(-6.0);
    effect.changes = {gainAt(0, Fraction{}, -3.0), gainAt(1, Fraction(1, 2), 6.0, true)};
    CHECK_NOTHROW(checkEffects(std::vector<Effect>{effect}));
    // An effect with changes changes the sound even at its defaults...
    Effect atDefaults = Effect::of(EffectKind::Utility);
    CHECK_FALSE(changesSound(atDefaults));
    atDefaults.changes = {gainAt(1, Fraction{}, 0.0)};
    CHECK(changesSound(atDefaults));
    // ...but not bypassed.
    atDefaults.bypassed = true;
    CHECK_FALSE(changesSound(atDefaults));

    const auto with = [&effect](std::vector<EffectChange> changes) {
        Effect changed = effect;
        changed.changes = std::move(changes);
        return std::vector<Effect>{changed};
    };
    // A parameter the kind lacks.
    CHECK_THROWS_AS(checkEffects(with({{.measure = 0, .parameter = 6, .value = 0.0}})),
                    std::invalid_argument);
    // A value out of the parameter's range.
    CHECK_THROWS_AS(checkEffects(with({gainAt(0, Fraction{}, 30.0)})), std::invalid_argument);
    // A switch moving gradually.
    CHECK_THROWS_AS(
        checkEffects(with(
            {{.measure = 0, .parameter = UtilityParameter::kMono, .value = 1.0, .gradual = true}})),
        std::invalid_argument);
    // Two at one place, or out of order.
    CHECK_THROWS_AS(checkEffects(with({gainAt(0, Fraction{}, 1.0), gainAt(0, Fraction{}, 2.0)})),
                    std::invalid_argument);
    CHECK_THROWS_AS(checkEffects(with({gainAt(1, Fraction{}, 1.0), gainAt(0, Fraction{}, 2.0)})),
                    std::invalid_argument);
    // Two parameters at one place are fine.
    CHECK_NOTHROW(
        checkEffects(with({gainAt(0, Fraction{}, 1.0),
                           {.measure = 0, .parameter = UtilityParameter::kPhase, .value = 1.0}})));

    // A song refuses a change outside its measures, and counts the bytes.
    Song song = twoTracks();
    const ChainPlace guitar = ChainPlace::ofTrack(0);
    const std::size_t before = approximateBytes(song.track(0));
    song.setEffects(guitar, {effect});
    CHECK(approximateBytes(song.track(0)) >= before + (2 * sizeof(EffectChange)));
    const Song kept = song;
    CHECK_THROWS(song.setEffects(guitar, with({gainAt(2, Fraction{}, 1.0)})));
    CHECK_THROWS(song.setEffects(guitar, with({gainAt(1, Fraction(1, 1), 1.0)})));
    CHECK(song == kept);
}

TEST_CASE("mix effects: a change set, replaced and taken away, each one undo step",
          "[core][effects]") {
    Song start = twoTracks();
    start.setEffects(ChainPlace::ofTrack(0), {utility(-6.0), Effect::of(EffectKind::Equalizer)});
    Document doc(start);
    const ChainPlace guitar = ChainPlace::ofTrack(0);
    const std::size_t bandGain = EqParameter::of(0, EqParameter::kGain);

    auto set = changeEffect(doc.song(), guitar, 1, bandGain, 1, Fraction(1, 4), 6.0, true);
    REQUIRE(set != nullptr);
    CHECK(set->name() == "Change effect changes");
    CHECK(set->changes().sound);
    CHECK_FALSE(set->changes().notation);
    doc.execute(std::move(set));
    doc.execute(changeEffect(doc.song(), guitar, 1, bandGain, 0, Fraction{}, -3.0));
    doc.execute(changeEffect(doc.song(), guitar, 0, UtilityParameter::kPhase, 1, Fraction{}, 1.0));
    {
        const auto& eq = doc.song().track(0).effects()[1];
        REQUIRE(eq.changes.size() == 2);
        // In order of place, whatever the order they were made in.
        CHECK(eq.changes[0] == EffectChange{.measure = 0, .parameter = bandGain, .value = -3.0});
        CHECK(eq.changes[1] == EffectChange{.measure = 1,
                                            .offset = Fraction(1, 4),
                                            .parameter = bandGain,
                                            .value = 6.0,
                                            .gradual = true});
    }
    // The same change again is none; another value replaces it.
    CHECK(changeEffect(doc.song(), guitar, 1, bandGain, 0, Fraction{}, -3.0) == nullptr);
    doc.execute(changeEffect(doc.song(), guitar, 1, bandGain, 0, Fraction{}, 3.0));
    CHECK(doc.song().track(0).effects()[1].changes[0].value == 3.0);
    // No value takes it away; taking away one that is not there is none.
    doc.execute(changeEffect(doc.song(), guitar, 1, bandGain, 0, Fraction{}, std::nullopt));
    CHECK(doc.song().track(0).effects()[1].changes.size() == 1);
    CHECK(changeEffect(doc.song(), guitar, 1, bandGain, 0, Fraction{}, std::nullopt) == nullptr);

    // The changes go with their effect when it moves, and when it goes.
    doc.execute(moveEffect(doc.song(), guitar, 1, 0));
    CHECK(doc.song().track(0).effects()[0].changes.size() == 1);
    CHECK(doc.song().track(0).effects()[1].changes.size() == 1);
    doc.execute(removeEffect(doc.song(), guitar, 0));
    REQUIRE(doc.song().track(0).effects().size() == 1);
    CHECK(doc.song().track(0).effects()[0].changes.front().parameter == UtilityParameter::kPhase);

    CHECK(doc.undoCount() == 7);
    while (doc.canUndo()) {
        doc.undo();
    }
    CHECK(doc.song() == start);
    while (doc.canRedo()) {
        doc.redo();
    }
    CHECK(doc.song().track(0).effects().size() == 1);

    // What is refused.
    const Song& song = doc.song();
    CHECK_THROWS_AS(changeEffect(song, guitar, 1, 0, 0, Fraction{}, 0.0), std::out_of_range);
    CHECK_THROWS_AS(changeEffect(song, guitar, 0, 6, 0, Fraction{}, 0.0), std::out_of_range);
    CHECK_THROWS_AS(changeEffect(song, guitar, 0, UtilityParameter::kGain, 2, Fraction{}, 0.0),
                    std::invalid_argument);
    CHECK_THROWS_AS(changeEffect(song, guitar, 0, UtilityParameter::kGain, 1, Fraction(1, 1), 0.0),
                    std::invalid_argument);
    CHECK_THROWS_AS(changeEffect(song, guitar, 0, UtilityParameter::kGain, 1, Fraction(-1, 4), 0.0),
                    std::invalid_argument);
    CHECK_THROWS_AS(changeEffect(song, guitar, 0, UtilityParameter::kGain, 0, Fraction{}, 99.0),
                    std::invalid_argument);
    CHECK_THROWS_AS(
        changeEffect(song, guitar, 0, UtilityParameter::kPhase, 0, Fraction{}, 0.0, true),
        std::invalid_argument);
}

TEST_CASE("mix effects: changes move with their measures, and come back on undo",
          "[core][effects]") {
    Song start = twoTracks();
    start.appendMeasures(2);
    Effect onTrack = utility(0.0);
    onTrack.changes = {gainAt(0, Fraction{}, -1.0), gainAt(2, Fraction(1, 2), -2.0),
                       gainAt(3, Fraction{}, -3.0)};
    Effect onBus = utility(0.0);
    onBus.changes = {gainAt(1, Fraction{}, 4.0)};
    start.setEffects(ChainPlace::ofTrack(1), {onTrack});
    start.setEffects(ChainPlace::ofBus(Bus::Reverb), {onBus});
    Document doc(start);
    const auto measuresOf = [&doc](ChainPlace place) {
        std::vector<std::size_t> measures;
        for (const EffectChange& change : doc.song().effects(place).front().changes) {
            measures.push_back(change.measure);
        }
        return measures;
    };

    doc.execute(ghostnote::core::insertMeasures(doc.song(), 1, 2));
    CHECK(measuresOf(ChainPlace::ofTrack(1)) == std::vector<std::size_t>{0, 4, 5});
    CHECK(measuresOf(ChainPlace::ofBus(Bus::Reverb)) == std::vector<std::size_t>{3});
    // Those in removed measures go with them; later ones move up.
    doc.execute(ghostnote::core::removeMeasures(doc.song(), 3, 2));
    CHECK(measuresOf(ChainPlace::ofTrack(1)) == std::vector<std::size_t>{0, 3});
    CHECK(doc.song().effects(ChainPlace::ofBus(Bus::Reverb)).front().changes.empty());
    CHECK(doc.song().effects(ChainPlace::ofTrack(1)).front().changes[1].value == -3.0);
    doc.undo();
    CHECK(measuresOf(ChainPlace::ofTrack(1)) == std::vector<std::size_t>{0, 4, 5});
    CHECK(measuresOf(ChainPlace::ofBus(Bus::Reverb)) == std::vector<std::size_t>{3});
    doc.undo();
    CHECK(doc.song() == start);
}

TEST_CASE("mix effects: a shorter measure keeps its last change inside the song",
          "[core][effects]") {
    Song start = twoTracks();
    Effect effect = utility(0.0);
    // At 1/4 and 3/4 of measure 0, and 3/4 of the last measure.
    effect.changes = {gainAt(0, Fraction(1, 4), -1.0), gainAt(0, Fraction(3, 4), -2.0),
                      gainAt(1, Fraction(3, 4), -3.0)};
    start.setEffects(ChainPlace::ofBus(Bus::Master), {effect});
    Document doc(start);
    doc.execute(ghostnote::core::changeTimeSignature(doc.song(), 0, {2, 4}));
    // The one past measure 0's end starts measure 1; the last measure's goes.
    const auto& changes = doc.song().effects(ChainPlace::ofBus(Bus::Master)).front().changes;
    REQUIRE(changes.size() == 2);
    CHECK(changes[0] == gainAt(0, Fraction(1, 4), -1.0));
    CHECK(changes[1] == gainAt(1, Fraction{}, -2.0));
    doc.undo();
    CHECK(doc.song() == start);
}

TEST_CASE("mix effects: a compressor's ratio changes during the song at once, to infinity too",
          "[core][effects][compressor][changes]") {
    using CompP = ghostnote::core::CompressorParameter;
    Effect squeeze = Effect::of(EffectKind::Compressor);
    CHECK_FALSE(effectParameters(EffectKind::Compressor)[CompP::kRatio].glides());
    CHECK(effectParameters(EffectKind::Compressor)[CompP::kThreshold].glides());
    squeeze.changes = {
        {.measure = 0,
         .parameter = CompP::kRatio,
         .value = std::numeric_limits<double>::infinity()},
        {.measure = 1, .parameter = CompP::kThreshold, .value = -30.0, .gradual = true}};
    CHECK_NOTHROW(checkEffects(std::vector<Effect>{squeeze}));
    // Nothing glides to or from infinity.
    squeeze.changes[0].gradual = true;
    CHECK_THROWS_AS(checkEffects(std::vector<Effect>{squeeze}), std::invalid_argument);
}

TEST_CASE("mix effects: the reverb's parameters, its types and its pre-delay in note values",
          "[core][effects][reverb]") {
    using RevP = ghostnote::core::ReverbParameter;
    using ghostnote::core::Fraction;
    using ghostnote::core::TempoSync;
    using ghostnote::core::tempoSyncLength;
    const auto parameters = effectParameters(EffectKind::Reverb);
    REQUIRE(parameters.size() == 16);
    CHECK(ghostnote::core::nameOf(EffectKind::Reverb) == "reverb");
    CHECK(parameters[RevP::kType].choices.size() == 3);
    CHECK(parameters[RevP::kType].choices[2] == "plate");
    CHECK(parameters[RevP::kType].initial == 1.0); // hall
    CHECK(parameters[RevP::kDecay].unit == ParameterUnit::Seconds);
    CHECK(parameters[RevP::kDecay].initial == 1.8);
    CHECK(parameters[RevP::kPreDelay].unit == ParameterUnit::Milliseconds);
    CHECK(parameters[RevP::kPreDelayNote].choices.size() == 17);
    CHECK(parameters[RevP::kPreDelayNote].choices[0] == "off");
    CHECK(parameterIndex(EffectKind::Reverb, "high-crossover") == RevP::kHighCrossover);
    CHECK(parameterIndex(EffectKind::Reverb, "pre-delay-note") == RevP::kPreDelayNote);
    CHECK(ghostnote::core::repeatedParameters(EffectKind::Reverb).count == 0);

    // Note values: off is none; a triplet two thirds, a dotted one and a half.
    CHECK_FALSE(tempoSyncLength(TempoSync::Off).has_value());
    CHECK(tempoSyncLength(TempoSync::Quarter) == Fraction(1, 4));
    CHECK(tempoSyncLength(TempoSync::EighthTriplet) == Fraction(1, 12));
    CHECK(tempoSyncLength(TempoSync::DottedSixteenth) == Fraction(3, 32));
    CHECK(tempoSyncLength(TempoSync::SixtyFourth) == Fraction(1, 64));
    CHECK(tempoSyncLength(TempoSync::Whole) == Fraction(1, 1));

    // It changes the sound unless it is all dry.
    CHECK(changesSound(Effect::of(EffectKind::Reverb)));
    Effect dry = Effect::of(EffectKind::Reverb);
    dry.values[RevP::kMix] = 0.0;
    CHECK_FALSE(changesSound(dry));
}

TEST_CASE("mix effects: a reverb's edits are one undo step each", "[core][effects][reverb]") {
    using RevP = ghostnote::core::ReverbParameter;
    Document doc(twoTracks());
    const ChainPlace bus = ChainPlace::ofBus(Bus::Reverb);
    doc.execute(addEffect(doc.song(), bus, EffectKind::Reverb));
    doc.execute(setEffectParameter(doc.song(), bus, 0, RevP::kType, 2.0));
    doc.execute(setEffectParameter(doc.song(), bus, 0, RevP::kDecay, 4.5));
    CHECK(doc.song().effects(bus)[0].values[RevP::kDecay] == 4.5);
    CHECK(doc.undoName() == "Change effect");
    doc.undo();
    CHECK(doc.song().effects(bus)[0].values[RevP::kDecay] == 1.8);
    CHECK(doc.song().effects(bus)[0].values[RevP::kType] == 2.0);
    CHECK_THROWS_AS(setEffectParameter(doc.song(), bus, 0, RevP::kDecay, 0.05),
                    std::invalid_argument);
    CHECK_THROWS_AS(setEffectParameter(doc.song(), bus, 0, RevP::kPreDelayNote, 17.0),
                    std::invalid_argument);
}

TEST_CASE("mix effects: the delay's parameters, its modes and its time in note values",
          "[core][effects][delay]") {
    using DelP = ghostnote::core::DelayParameter;
    using ghostnote::core::TempoSync;
    const auto parameters = effectParameters(EffectKind::Delay);
    REQUIRE(parameters.size() == 14);
    CHECK(ghostnote::core::nameOf(EffectKind::Delay) == "delay");
    CHECK(parameters[DelP::kTime].unit == ParameterUnit::Milliseconds);
    CHECK(parameters[DelP::kTime].initial == 375.0);
    CHECK(parameters[DelP::kTimeNote].choices.size() == 17);
    CHECK(parameters[DelP::kTimeNote].initial == static_cast<double>(TempoSync::DottedEighth));
    CHECK(parameters[DelP::kFeedback].max == 95.0);
    CHECK(parameters[DelP::kMode].choices.size() == 2);
    CHECK(parameters[DelP::kMode].choices[1] == "ping-pong");
    CHECK(parameterIndex(EffectKind::Delay, "time-note") == DelP::kTimeNote);
    CHECK(parameterIndex(EffectKind::Delay, "high-cut") == DelP::kHighCut);
    CHECK(ghostnote::core::repeatedParameters(EffectKind::Delay).count == 0);
    // The time and the feedback glide during the song, the note and the mode
    // change at once.
    CHECK(parameters[DelP::kTime].glides());
    CHECK(parameters[DelP::kFeedback].glides());
    CHECK_FALSE(parameters[DelP::kTimeNote].glides());
    CHECK_FALSE(parameters[DelP::kMode].glides());
    // Its character, wow and glide (ADR-0412, section 7) at the end of the
    // list, all off by default; each name fits the listing's column.
    CHECK(parameters[DelP::kCharacter].choices.size() == 3);
    CHECK(parameters[DelP::kCharacter].choices[2] == "tape");
    CHECK(parameters[DelP::kCharacter].initial ==
          static_cast<double>(ghostnote::core::DelayCharacter::Clean));
    CHECK(parameters[DelP::kDrive].unit == ParameterUnit::Decibels);
    CHECK(parameters[DelP::kDrive].max == 24.0);
    CHECK(parameters[DelP::kWow].initial == 0.0);
    CHECK(parameters[DelP::kGlide].unit == ParameterUnit::Milliseconds);
    CHECK(parameters[DelP::kGlide].initial == 0.0);
    CHECK(parameterIndex(EffectKind::Delay, "character") == DelP::kCharacter);
    CHECK(parameterIndex(EffectKind::Delay, "glide") == DelP::kGlide);
    // Its duck (section 8), off by default.
    CHECK(parameters[DelP::kDuck].initial == 0.0);
    CHECK(parameters[DelP::kDuck].unit == ParameterUnit::Decibels);
    CHECK(parameters[DelP::kRelease].initial == 250.0);
    CHECK(parameterIndex(EffectKind::Delay, "duck") == DelP::kDuck);
    CHECK(parameters[DelP::kDrive].glides());
    CHECK(parameters[DelP::kWow].glides());
    CHECK_FALSE(parameters[DelP::kCharacter].glides());
    for (const auto& parameter : parameters) {
        CHECK(parameter.name.size() <= 9);
    }

    // It changes the sound unless it is all dry, whatever its character.
    CHECK(changesSound(Effect::of(EffectKind::Delay)));
    Effect dry = Effect::of(EffectKind::Delay);
    dry.values[DelP::kMix] = 0.0;
    dry.values[DelP::kCharacter] = static_cast<double>(ghostnote::core::DelayCharacter::Tape);
    dry.values[DelP::kWow] = 50.0;
    dry.values[DelP::kDuck] = 12.0;
    CHECK_FALSE(changesSound(dry));
}

TEST_CASE("mix effects: a delay's edits are one undo step each", "[core][effects][delay]") {
    using DelP = ghostnote::core::DelayParameter;
    Document doc(twoTracks());
    const ChainPlace bus = ChainPlace::ofBus(Bus::Delay);
    doc.execute(addEffect(doc.song(), bus, EffectKind::Delay));
    doc.execute(setEffectParameter(doc.song(), bus, 0, DelP::kMode, 1.0));
    doc.execute(setEffectParameter(doc.song(), bus, 0, DelP::kFeedback, 70.0));
    CHECK(doc.song().effects(bus)[0].values[DelP::kFeedback] == 70.0);
    CHECK(doc.undoName() == "Change effect");
    doc.undo();
    CHECK(doc.song().effects(bus)[0].values[DelP::kFeedback] == 35.0);
    CHECK(doc.song().effects(bus)[0].values[DelP::kMode] == 1.0);
    CHECK_THROWS_AS(setEffectParameter(doc.song(), bus, 0, DelP::kFeedback, 96.0),
                    std::invalid_argument);
    CHECK_THROWS_AS(setEffectParameter(doc.song(), bus, 0, DelP::kTime, 0.5),
                    std::invalid_argument);
    CHECK_THROWS_AS(setEffectParameter(doc.song(), bus, 0, DelP::kMode, 2.0),
                    std::invalid_argument);
}

TEST_CASE("mix effects: the transient shaper's parameters and when it changes the sound",
          "[core][effects][transient-shaper]") {
    using TsP = ghostnote::core::TransientShaperParameter;
    const auto parameters = effectParameters(EffectKind::TransientShaper);
    REQUIRE(parameters.size() == 8);
    CHECK(ghostnote::core::nameOf(EffectKind::TransientShaper) == "transient-shaper");
    CHECK(parameters[TsP::kLows].name == "lows");
    CHECK(parameters[TsP::kLows].unit == ParameterUnit::Hertz);
    CHECK(parameters[TsP::kLows].initial == 0.0);
    CHECK(parameters[TsP::kLows].glides());
    CHECK(parameters[TsP::kAttack].unit == ParameterUnit::Decibels);
    CHECK(parameters[TsP::kAttack].min == -24.0);
    CHECK(parameters[TsP::kSustain].max == 24.0);
    CHECK(parameters[TsP::kSpeed].initial == 100.0);
    CHECK(parameters[TsP::kClip].unit == ParameterUnit::Switch);
    CHECK(parameterIndex(EffectKind::TransientShaper, "sustain") == TsP::kSustain);
    CHECK(parameterIndex(EffectKind::TransientShaper, "mix") == TsP::kMix);
    CHECK(ghostnote::core::repeatedParameters(EffectKind::TransientShaper).count == 0);
    // Every one glides during the song but the clip, a switch.
    CHECK(parameters[TsP::kAttack].glides());
    CHECK(parameters[TsP::kSpeed].glides());
    CHECK_FALSE(parameters[TsP::kClip].glides());

    // At its defaults it moves nothing; it changes the sound once it raises
    // or lowers something that is mixed in, or has a gain or a clip.
    Effect effect = Effect::of(EffectKind::TransientShaper);
    CHECK_FALSE(changesSound(effect));
    effect.values[TsP::kAttack] = 6.0;
    CHECK(changesSound(effect));
    effect.values[TsP::kMix] = 0.0;
    CHECK_FALSE(changesSound(effect));
    effect.values[TsP::kOutput] = -3.0;
    CHECK(changesSound(effect));
    effect.values[TsP::kOutput] = 0.0;
    effect.values[TsP::kClip] = 1.0;
    CHECK(changesSound(effect));
}

TEST_CASE("mix effects: a transient shaper's edits are one undo step each",
          "[core][effects][transient-shaper]") {
    using TsP = ghostnote::core::TransientShaperParameter;
    Document doc(twoTracks());
    const ChainPlace track = ChainPlace::ofTrack(0);
    doc.execute(addEffect(doc.song(), track, EffectKind::TransientShaper));
    doc.execute(setEffectParameter(doc.song(), track, 0, TsP::kAttack, 9.0));
    doc.execute(setEffectParameter(doc.song(), track, 0, TsP::kSustain, -12.0));
    CHECK(doc.song().effects(track)[0].values[TsP::kSustain] == -12.0);
    doc.undo();
    CHECK(doc.song().effects(track)[0].values[TsP::kSustain] == 0.0);
    CHECK(doc.song().effects(track)[0].values[TsP::kAttack] == 9.0);
    CHECK_THROWS_AS(setEffectParameter(doc.song(), track, 0, TsP::kAttack, 25.0),
                    std::invalid_argument);
    CHECK_THROWS_AS(setEffectParameter(doc.song(), track, 0, TsP::kSpeed, 10.0),
                    std::invalid_argument);
}

TEST_CASE("mix effects: multiband dynamics' parameters and when they change the sound",
          "[core][effects][multiband]") {
    using MbP = ghostnote::core::MultibandParameter;
    const auto parameters = effectParameters(EffectKind::Multiband);
    REQUIRE(parameters.size() == 16);
    CHECK(ghostnote::core::nameOf(EffectKind::Multiband) == "multiband");
    CHECK(parameters[MbP::kBands].unit == ParameterUnit::Choice);
    CHECK(parameters[MbP::kBands].initial == 1.0); // three
    CHECK(parameters[MbP::kLowCrossover].unit == ParameterUnit::Hertz);
    CHECK(parameters[MbP::kLowCrossover].max == parameters[MbP::kHighCrossover].min);
    CHECK(parameters[MbP::kDepth].initial == 50.0);
    CHECK(std::isinf(parameters[MbP::ratio(2)].max));
    CHECK(parameterIndex(EffectKind::Multiband, "low-crossover") == MbP::kLowCrossover);
    CHECK(parameterIndex(EffectKind::Multiband, "mid-threshold") == MbP::threshold(1));
    CHECK(parameterIndex(EffectKind::Multiband, "high-gain") == MbP::gain(2));
    CHECK(parameterIndex(EffectKind::Multiband, "mix") == MbP::kMix);
    // Everything glides during the song but the number of bands.
    CHECK_FALSE(parameters[MbP::kBands].glides());
    CHECK(parameters[MbP::kHighCrossover].glides());
    CHECK(parameters[MbP::gain(0)].glides());
    CHECK(ghostnote::core::multibandBands(Effect::of(EffectKind::Multiband).values) == 3);

    // At its defaults it compresses; with no depth it changes nothing until a
    // band has a gain, and the high band's settings go unheard with two.
    Effect effect = Effect::of(EffectKind::Multiband);
    CHECK(changesSound(effect));
    effect.values[MbP::kDepth] = 0.0;
    CHECK_FALSE(changesSound(effect));
    effect.values[MbP::kHighGain] = 4.0;
    CHECK(changesSound(effect));
    effect.values[MbP::kBands] = 0.0;
    CHECK(ghostnote::core::multibandBands(effect.values) == 2);
    CHECK_FALSE(changesSound(effect));
    effect.values[MbP::kDepth] = 50.0;
    for (std::size_t band = 0; band < MbP::kMostBands; ++band) {
        effect.values[MbP::ratio(band)] = 1.0;
    }
    CHECK_FALSE(changesSound(effect));
    effect.values[MbP::kLowGain] = -2.0;
    CHECK(changesSound(effect));
    effect.values[MbP::kMix] = 0.0;
    CHECK_FALSE(changesSound(effect));
}

TEST_CASE("mix effects: the limiter's parameters", "[core][effects][limiter]") {
    using LimP = ghostnote::core::LimiterParameter;
    const auto parameters = effectParameters(EffectKind::Limiter);
    REQUIRE(parameters.size() == 5);
    CHECK(ghostnote::core::nameOf(EffectKind::Limiter) == "limiter");
    CHECK(parameters[LimP::kCeiling].unit == ParameterUnit::Decibels);
    CHECK(parameters[LimP::kCeiling].initial == -1.0);
    CHECK(parameters[LimP::kCeiling].max == 0.0);
    CHECK(parameters[LimP::kRelease].unit == ParameterUnit::Milliseconds);
    CHECK(parameters[LimP::kRelease].initial == 100.0);
    CHECK(parameters[LimP::kAutoRelease].initial == 1.0);
    CHECK(parameters[LimP::kTruePeak].initial == 1.0);
    CHECK(parameterIndex(EffectKind::Limiter, "true-peak") == LimP::kTruePeak);
    CHECK(parameterIndex(EffectKind::Limiter, "auto-release") == LimP::kAutoRelease);
    CHECK(ghostnote::core::repeatedParameters(EffectKind::Limiter).count == 0);
    // The gain, the ceiling and the release glide, the switches change at once.
    CHECK(parameters[LimP::kGain].glides());
    CHECK(parameters[LimP::kCeiling].glides());
    CHECK_FALSE(parameters[LimP::kAutoRelease].glides());
    CHECK_FALSE(parameters[LimP::kTruePeak].glides());

    // A limiter always changes the sound: whatever passes it comes out late.
    CHECK(changesSound(Effect::of(EffectKind::Limiter)));
    Document doc(twoTracks());
    const ChainPlace master = ChainPlace::ofBus(Bus::Master);
    doc.execute(addEffect(doc.song(), master, EffectKind::Limiter));
    doc.execute(setEffectParameter(doc.song(), master, 0, LimP::kCeiling, -0.3));
    CHECK(doc.song().effects(master)[0].values[LimP::kCeiling] == -0.3);
    CHECK_THROWS_AS(setEffectParameter(doc.song(), master, 0, LimP::kCeiling, 0.5),
                    std::invalid_argument);
    CHECK_THROWS_AS(setEffectParameter(doc.song(), master, 0, LimP::kRelease, 0.5),
                    std::invalid_argument);
}
