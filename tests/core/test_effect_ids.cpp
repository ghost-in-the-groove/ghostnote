// SPDX-License-Identifier: AGPL-3.0-or-later
// An effect's identifier (ADR-0415): given by the song, unique in its chain,
// and kept through every edit of the chain, a track moved, and undo and redo.
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/document.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/song.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

using ghostnote::core::addEffect;
using ghostnote::core::Bus;
using ghostnote::core::bypassEffect;
using ghostnote::core::ChainPlace;
using ghostnote::core::checkEffects;
using ghostnote::core::Document;
using ghostnote::core::Effect;
using ghostnote::core::EffectId;
using ghostnote::core::effectIndexOf;
using ghostnote::core::EffectKind;
using ghostnote::core::findInstrumentPreset;
using ghostnote::core::kMaxEffectId;
using ghostnote::core::moveEffect;
using ghostnote::core::nextEffectId;
using ghostnote::core::removeEffect;
using ghostnote::core::setEffectParameter;
using ghostnote::core::Song;
using ghostnote::core::Track;

namespace {

Song oneTrack() {
    Song song;
    const auto* guitar = findInstrumentPreset("electric-guitar");
    REQUIRE(guitar != nullptr);
    song.addTrack(Track::fromPreset(*guitar));
    song.addTrack(Track::fromPreset(*guitar));
    song.appendMeasures(2);
    return song;
}

std::vector<EffectId> idsOf(const std::vector<Effect>& chain) {
    std::vector<EffectId> ids;
    for (const Effect& effect : chain) {
        ids.push_back(effect.id);
    }
    return ids;
}

Effect withId(EffectKind kind, EffectId id) {
    Effect effect = Effect::of(kind);
    effect.id = id;
    return effect;
}

} // namespace

TEST_CASE("effect ids: an effect costs no byte more for its identifier", "[core][effects]") {
    // The identifier fills the padding after the kind and the bypass flag.
    struct Before {
        EffectKind kind;
        bool bypassed;
        std::vector<double> values;
        std::vector<ghostnote::core::EffectChange> changes;
    };
    CHECK(sizeof(Effect) == sizeof(Before));
    CHECK(Effect::of(EffectKind::Utility).id == 0);
}

TEST_CASE("effect ids: the song numbers the effects it is given, from 1, above the highest",
          "[core][effects]") {
    Song song = oneTrack();
    const ChainPlace guitar = ChainPlace::ofTrack(0);
    song.setEffects(guitar, {Effect::of(EffectKind::Utility), Effect::of(EffectKind::Compressor),
                             Effect::of(EffectKind::Reverb)});
    CHECK(idsOf(song.effects(guitar)) == std::vector<EffectId>{1, 2, 3});

    // Those it is given with one keep it; the others take one above the highest.
    song.setEffects(guitar, {withId(EffectKind::Utility, 7), Effect::of(EffectKind::Delay),
                             withId(EffectKind::Limiter, 2), Effect::of(EffectKind::Saturation)});
    CHECK(idsOf(song.effects(guitar)) == std::vector<EffectId>{7, 8, 2, 9});

    // Each chain numbers its own: a bus's, the master's, another track's.
    song.setEffects(ChainPlace::ofBus(Bus::Master), {Effect::of(EffectKind::Limiter)});
    song.setEffects(ChainPlace::ofTrack(1), {Effect::of(EffectKind::Equalizer)});
    CHECK(song.effects(ChainPlace::ofBus(Bus::Master)).front().id == 1);
    CHECK(song.track(1).effects().front().id == 1);

    CHECK(nextEffectId(song.effects(guitar)) == 10);
    CHECK(nextEffectId({}) == 1);
    CHECK(effectIndexOf(song.effects(guitar), 2) == std::optional<std::size_t>(2));
    CHECK(effectIndexOf(song.effects(guitar), 5) == std::nullopt);
    CHECK(effectIndexOf(song.effects(guitar), 0) == std::nullopt);
}

TEST_CASE("effect ids: two effects with one identifier are refused, and nothing changes",
          "[core][effects]") {
    Song song = oneTrack();
    const ChainPlace guitar = ChainPlace::ofTrack(0);
    song.setEffects(guitar, {Effect::of(EffectKind::Utility)});
    const Song before = song;
    const std::vector<Effect> twice{withId(EffectKind::Utility, 4),
                                    withId(EffectKind::Compressor, 4)};
    CHECK_THROWS_AS(checkEffects(twice), std::invalid_argument);
    CHECK_THROWS_AS(song.setEffects(guitar, twice), std::invalid_argument);
    CHECK_THROWS_AS(song.setEffects(guitar, {withId(EffectKind::Utility, kMaxEffectId + 1)}),
                    std::invalid_argument);
    CHECK(song == before);

    // The highest identifier taken, the next is the smallest free one.
    const std::vector<Effect> top{withId(EffectKind::Utility, 1),
                                  withId(EffectKind::Utility, kMaxEffectId)};
    CHECK(nextEffectId(top) == 2);
}

TEST_CASE("effect ids: an effect keeps its identifier when moved, others removed, and on undo",
          "[core][effects]") {
    Document doc(oneTrack());
    const ChainPlace guitar = ChainPlace::ofTrack(0);
    doc.execute(addEffect(doc.song(), guitar, EffectKind::Utility));
    doc.execute(addEffect(doc.song(), guitar, EffectKind::Compressor));
    doc.execute(addEffect(doc.song(), guitar, EffectKind::Equalizer, 0));
    // Added before the others, the eq still takes the next identifier.
    CHECK(idsOf(doc.song().effects(guitar)) == std::vector<EffectId>{3, 1, 2});

    // The compressor moved first: its identifier goes with it.
    doc.execute(moveEffect(doc.song(), guitar, 2, 0));
    CHECK(idsOf(doc.song().effects(guitar)) == std::vector<EffectId>{2, 3, 1});
    CHECK(doc.song().effects(guitar)[0].kind == EffectKind::Compressor);
    doc.execute(bypassEffect(doc.song(), guitar, 0, true));
    doc.execute(setEffectParameter(doc.song(), guitar, 2, 0, -6.0));
    CHECK(idsOf(doc.song().effects(guitar)) == std::vector<EffectId>{2, 3, 1});

    // The compressor removed: the others keep theirs at their new places.
    doc.execute(removeEffect(doc.song(), guitar, 0));
    CHECK(idsOf(doc.song().effects(guitar)) == std::vector<EffectId>{3, 1});
    CHECK(effectIndexOf(doc.song().effects(guitar), 1) == std::optional<std::size_t>(1));

    // Undone, the compressor comes back with its identifier; redone, it goes.
    doc.undo();
    CHECK(idsOf(doc.song().effects(guitar)) == std::vector<EffectId>{2, 3, 1});
    doc.undo();
    doc.undo();
    doc.undo();
    CHECK(idsOf(doc.song().effects(guitar)) == std::vector<EffectId>{3, 1, 2});
    while (doc.canRedo()) {
        doc.redo();
    }
    CHECK(idsOf(doc.song().effects(guitar)) == std::vector<EffectId>{3, 1});
    CHECK(doc.song().effects(guitar)[1].values[0] == -6.0);

    // Undone to the start and redone, every effect gets the same identifier.
    while (doc.canUndo()) {
        doc.undo();
    }
    CHECK(doc.song().effects(guitar).empty());
    while (doc.canRedo()) {
        doc.redo();
    }
    CHECK(idsOf(doc.song().effects(guitar)) == std::vector<EffectId>{3, 1});
}

TEST_CASE("effect ids: a track moved or copied takes its chain's identifiers", "[core][effects]") {
    Song song = oneTrack();
    song.setEffects(ChainPlace::ofTrack(1),
                    {withId(EffectKind::Utility, 5), withId(EffectKind::Delay, 2)});
    Track moved = song.takeTrack(1);
    const Track copy = moved;
    song.insertTrack(0, std::move(moved));
    song.addTrack(copy);
    CHECK(idsOf(song.track(0).effects()) == std::vector<EffectId>{5, 2});
    CHECK(idsOf(song.track(2).effects()) == std::vector<EffectId>{5, 2});
}
