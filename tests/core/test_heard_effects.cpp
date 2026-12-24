// SPDX-License-Identifier: AGPL-3.0-or-later
// What of a song's effects is heard (heard_effects.hpp): every field of an
// effect, a rig, its blocks, cables, followed parameters, files and macros is
// changed in turn and must either change what is heard or be named as left
// out. A field added to one of these types stops this file compiling until it
// is put in one list or the other.
#include <ghostnote/core/asset.hpp>
#include <ghostnote/core/heard_effects.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using namespace ghostnote::core;

std::vector<std::uint8_t> bytesOf(std::string_view text) {
    return {text.begin(), text.end()};
}

AssetAbout aboutIr(std::string name = "Room") {
    return {.kind = AssetKind::ImpulseResponse,
            .extension = "wav",
            .name = std::move(name),
            .author = "Someone",
            .licence = "CC0-1.0"};
}

AssetRef response(std::string_view bytes, std::string name = "Room") {
    return AssetRef(Asset::make(bytesOf(bytes), aboutIr(std::move(name))));
}

Effect gainEffect() {
    Effect effect = Effect::of(EffectKind::Utility);
    effect.id = 1;
    effect.changes.push_back({.measure = 0, .parameter = 0, .value = -3.0});
    return effect;
}

// A rig with every field set to something that is not its default.
Rig fullRig() {
    Rig rig{.id = 3, .name = "Lead", .nextBlock = 9, .trim = 1.5};
    RigBlock amp{.id = 1, .effect = Effect::of(EffectKind::Utility)};
    RigBlock cabinet{.id = 2,
                     .effect = Effect::of(EffectKind::Cabinet),
                     .from = {RigCable{.from = 1, .fromPort = 0, .toPort = 0}},
                     .at = BoardCell{.x = 4, .y = 2},
                     .follows = {RigFollow{.parameter = 0, .source = LaneSource::Wah}},
                     .files = {response("first"), response("second")}};
    rig.blocks = {amp, cabinet};
    rig.macros.push_back({.slot = 1,
                          .name = "Gain",
                          .value = 0.25,
                          .targets = {MacroTarget{.block = 1, .parameter = 0, .from = 0, .to = 1}},
                          .changes = {{.measure = 0, .parameter = 0, .value = 0.5}}});
    rig.snapshots.push_back({.slot = 2, .name = "Solo"});
    return rig;
}

Song fullSong() {
    Song song;
    const auto* guitar = findInstrumentPreset("electric-guitar");
    REQUIRE(guitar != nullptr);
    song.addTrack(Track::fromPreset(*guitar));
    song.addTrack(Track::fromPreset(*guitar));
    song.appendMeasures(1);
    song.setEffects(ChainPlace::ofTrack(0), {gainEffect()});
    song.setRigs(0, {fullRig()});
    song.track(1).setSends({.reverb = 0.2, .delay = 0.4});
    song.setEffects(ChainPlace::ofBus(Bus::Reverb), {Effect::of(EffectKind::Reverb)});
    return song;
}

// The field-count guards: a structured binding names every field, so adding
// one breaks the build here, where the lists below are.
[[maybe_unused]] void everyFieldIsListed() {
    {
        [[maybe_unused]] const auto& [kind, bypassed, id, values, changes] = Effect{};
    }
    {
        [[maybe_unused]] const auto& [id, effect, from, at, follows, files, circuit] = RigBlock{};
    }
    {
        [[maybe_unused]] const auto& [from, fromPort, toPort] = RigCable{};
    }
    {
        [[maybe_unused]] const auto& [parameter, source] = RigFollow{};
    }
    {
        [[maybe_unused]] const auto& [block, parameter, from, to] = MacroTarget{};
    }
    {
        [[maybe_unused]] const auto& [slot, name, value, targets, changes] = RigMacro{};
    }
    {
        [[maybe_unused]] const auto& [id, name, blocks, nextBlock, trim, macros, snapshots] = Rig{};
    }
    {
        [[maybe_unused]] const auto& [reverb, delay] = TrackSends{};
    }
}

template <typename T, typename Edit>
bool heardAfter(const T& held, Edit edit) {
    T changed = held;
    edit(changed);
    return sameHeard(held, changed);
}

} // namespace

TEST_CASE("heard effects: an effect is heard in its kind, bypass and values alone",
          "[core][effects][heard]") {
    const Effect held = gainEffect();
    CHECK(sameHeard(held, held));

    // Heard.
    CHECK_FALSE(heardAfter(held, [](Effect& e) { e.kind = EffectKind::Equalizer; }));
    CHECK_FALSE(heardAfter(held, [](Effect& e) { e.bypassed = true; }));
    CHECK_FALSE(heardAfter(held, [](Effect& e) { e.values.at(0) += 1.0; }));
    CHECK_FALSE(heardAfter(held, [](Effect& e) { e.values.pop_back(); }));

    // Left out: its place in the chain's numbering, and what changes during
    // the song (the sequence's).
    CHECK(heardAfter(held, [](Effect& e) { e.id = 7; }));
    CHECK(heardAfter(held, [](Effect& e) { e.changes.clear(); }));
    CHECK(heardAfter(held, [](Effect& e) { e.changes.front().value = 9.0; }));
}

TEST_CASE("heard effects: a rig is heard in what it sounds like at rest", "[core][rig][heard]") {
    const Rig held = fullRig();
    CHECK(sameHeard(held, held));

    // Heard: the rig.
    CHECK_FALSE(heardAfter(held, [](Rig& r) { r.id = 4; }));
    CHECK_FALSE(heardAfter(held, [](Rig& r) { r.trim = -1.0; }));
    CHECK_FALSE(heardAfter(held, [](Rig& r) { r.blocks.pop_back(); }));
    CHECK_FALSE(heardAfter(held, [](Rig& r) { std::swap(r.blocks[0], r.blocks[1]); }));
    CHECK_FALSE(heardAfter(held, [](Rig& r) { r.macros.clear(); }));

    // Heard: its blocks.
    CHECK_FALSE(heardAfter(held, [](Rig& r) { r.blocks[0].id = 5; }));
    CHECK_FALSE(heardAfter(held, [](Rig& r) { r.blocks[0].effect.bypassed = true; }));
    CHECK_FALSE(heardAfter(held, [](Rig& r) { r.blocks[0].effect.values.at(0) += 1.0; }));
    CHECK_FALSE(heardAfter(held, [](Rig& r) { r.blocks[1].from.clear(); }));
    CHECK_FALSE(heardAfter(held, [](Rig& r) { r.blocks[1].from[0].from = std::nullopt; }));
    CHECK_FALSE(heardAfter(held, [](Rig& r) { r.blocks[1].from[0].fromPort = 1; }));
    CHECK_FALSE(heardAfter(held, [](Rig& r) { r.blocks[1].from[0].toPort = 1; }));
    CHECK_FALSE(heardAfter(held, [](Rig& r) { r.blocks[1].follows.clear(); }));
    CHECK_FALSE(
        heardAfter(held, [](Rig& r) { r.blocks[1].follows[0].source = LaneSource::Notes; }));
    CHECK_FALSE(heardAfter(held, [](Rig& r) { r.blocks[1].follows[0].parameter = 1; }));
    CHECK_FALSE(heardAfter(held, [](Rig& r) { r.blocks[1].files.pop_back(); }));
    CHECK_FALSE(heardAfter(held, [](Rig& r) { r.blocks[1].files[0] = response("other"); }));
    CHECK_FALSE(heardAfter(held, [](Rig& r) { r.blocks[1].files[1] = AssetRef(); }));

    // Heard: its macros.
    CHECK_FALSE(heardAfter(held, [](Rig& r) { r.macros[0].slot = 2; }));
    CHECK_FALSE(heardAfter(held, [](Rig& r) { r.macros[0].value = 0.75; }));
    CHECK_FALSE(heardAfter(held, [](Rig& r) { r.macros[0].targets.clear(); }));
    CHECK_FALSE(heardAfter(held, [](Rig& r) { r.macros[0].targets[0].block = 2; }));
    CHECK_FALSE(heardAfter(held, [](Rig& r) { r.macros[0].targets[0].parameter = 1; }));
    CHECK_FALSE(heardAfter(held, [](Rig& r) { r.macros[0].targets[0].from = 0.5; }));
    CHECK_FALSE(heardAfter(held, [](Rig& r) { r.macros[0].targets[0].to = 0.5; }));

    // Left out: names, the next identifier, the board, the snapshots and
    // what changes during the song, which belong to the sequence or to the
    // screen.
    CHECK(heardAfter(held, [](Rig& r) { r.name = "Rhythm"; }));
    CHECK(heardAfter(held, [](Rig& r) { r.nextBlock = 20; }));
    CHECK(heardAfter(held, [](Rig& r) { r.snapshots.clear(); }));
    CHECK(heardAfter(held, [](Rig& r) { r.snapshots[0].name = "Other"; }));
    CHECK(heardAfter(held, [](Rig& r) { r.blocks[1].at = std::nullopt; }));
    CHECK(heardAfter(held, [](Rig& r) { r.blocks[0].circuit = 3; }));
    CHECK(heardAfter(held, [](Rig& r) { r.blocks[1].at->x = 40; }));
    CHECK(heardAfter(held, [](Rig& r) { r.blocks[0].effect.id = 8; }));
    CHECK(heardAfter(held, [](Rig& r) { r.blocks[0].effect.changes.clear(); }));
    CHECK(heardAfter(held, [](Rig& r) { r.macros[0].name = "Drive"; }));
    CHECK(heardAfter(held, [](Rig& r) { r.macros[0].changes.clear(); }));
}

TEST_CASE("heard effects: a file found is not the file missing, and the same bytes are the same",
          "[core][rig][heard][missing]") {
    Rig found = fullRig();
    Rig missing = found;
    // The same file without its bytes: the digest of the file found, and
    // nothing to play (ADR-0447).
    const AssetRef& file = found.blocks[1].files[0];
    missing.blocks[1].files[0] = AssetRef(Asset::withoutBytes(file->hash(), file->about()));
    REQUIRE(missing.blocks[1].files[0]->hash() == file->hash());
    CHECK_FALSE(sameHeard(found, missing));
    CHECK_FALSE(sameHeard(missing, found));
    CHECK(sameHeard(missing, missing));

    // The same bytes made again, or named otherwise, play the same.
    Rig again = found;
    again.blocks[1].files[0] = response("first", "Renamed");
    CHECK(sameHeard(found, again));
}

TEST_CASE(
    "heard effects: a song is heard in its chains, rigs and sends, track by track and bus by bus",
    "[core][effects][heard]") {
    const Song held = fullSong();
    CHECK(sameHeard(held, held));
    CHECK(sameHeard(held, Song(held)));

    const auto heardAs = [&held](auto edit) {
        Song changed = held;
        edit(changed);
        return sameHeard(held, changed);
    };

    // Heard.
    CHECK_FALSE(heardAs([](Song& s) { s.track(0).setSends({.reverb = 0.5}); }));
    CHECK_FALSE(heardAs([](Song& s) { s.track(1).setSends({.reverb = 0.2, .delay = 0.5}); }));
    CHECK_FALSE(heardAs([](Song& s) {
        std::vector<Effect> chain = s.effects(ChainPlace::ofTrack(0));
        chain[0].values.at(0) += 1.0;
        s.setEffects(ChainPlace::ofTrack(0), chain);
    }));
    CHECK_FALSE(heardAs(
        [](Song& s) { s.setEffects(ChainPlace::ofTrack(1), {Effect::of(EffectKind::Utility)}); }));
    CHECK_FALSE(heardAs([](Song& s) {
        std::vector<Rig> rigs = s.track(0).rigs();
        rigs[0].trim = 0.0;
        s.setRigs(0, rigs);
    }));
    CHECK_FALSE(heardAs([](Song& s) { s.setRigs(0, {}); }));
    CHECK_FALSE(heardAs([](Song& s) { s.setRigs(1, {fullRig()}); }));
    for (const Bus bus : {Bus::Reverb, Bus::Delay, Bus::Master}) {
        CHECK_FALSE(heardAs([bus](Song& s) {
            std::vector<Effect> chain = s.effects(ChainPlace::ofBus(bus));
            chain.push_back(Effect::of(EffectKind::Limiter));
            s.setEffects(ChainPlace::ofBus(bus), chain);
        }));
    }
    CHECK_FALSE(heardAs(
        [](Song& s) { s.addTrack(Track::fromPreset(*findInstrumentPreset("electric-guitar"))); }));

    // Left out: what is not heard of the effects, and everything that is not
    // the effects (the notes, the mix).
    CHECK(heardAs([](Song& s) { s.appendMeasures(1); }));
    CHECK(heardAs([](Song& s) {
        std::vector<Rig> rigs = s.track(0).rigs();
        rigs[0].name = "Other";
        s.setRigs(0, rigs);
    }));
    CHECK(heardAs([](Song& s) { s.setMixChanges(0, {}); }));
}
