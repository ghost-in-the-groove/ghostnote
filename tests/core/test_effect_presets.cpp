// SPDX-License-Identifier: AGPL-3.0-or-later
// The presets of the kinds of effect (ADR-0430): a compressor pedal among the
// compressor's, applied as one undo step, the other values left as they were.
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/effect_macros.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/song.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <set>
#include <string_view>
#include <vector>

using ghostnote::core::ChainPlace;
using ghostnote::core::Effect;
using ghostnote::core::EffectKind;
using Comp = ghostnote::core::CompressorParameter;

TEST_CASE("Effect presets: the compressor has a pedal among its settings", "[core][effects]") {
    const auto presets = ghostnote::core::effectPresets(EffectKind::Compressor);
    REQUIRE(presets.size() == 1);
    CHECK(presets[0].name == "pedal");
    CHECK(ghostnote::core::findPreset(EffectKind::Compressor, "pedal") == 0u);
    CHECK_FALSE(ghostnote::core::findPreset(EffectKind::Compressor, "vintage").has_value());
    CHECK(ghostnote::core::effectPresets(EffectKind::Utility).empty());
    // Every value of a preset is one its parameter allows.
    for (const auto& set : presets[0].values) {
        const auto& parameter =
            ghostnote::core::effectParameters(EffectKind::Compressor)[set.parameter];
        CHECK(parameter.allows(set.value));
    }
}

TEST_CASE("Effect presets: the compressor pedal's feel", "[core][effects]") {
    ghostnote::core::Song song;
    song.setEffects(ChainPlace::ofBus(ghostnote::core::Bus::Master),
                    {Effect::of(EffectKind::Compressor)});
    const ChainPlace master = ChainPlace::ofBus(ghostnote::core::Bus::Master);
    auto edit = ghostnote::core::setEffectPreset(song, master, 0, 0);
    REQUIRE(edit != nullptr);
    CHECK(edit->name() == "Apply preset");
    edit->apply(song);
    const Effect& effect = song.effects(master)[0];
    // A high ratio, a soft knee, a release that blooms, the level made up.
    CHECK(effect.values[Comp::kRatio] == 10.0);
    CHECK(effect.values[Comp::kKnee] == 12.0);
    CHECK(effect.values[Comp::kRelease] == 400.0);
    CHECK(effect.values[Comp::kThreshold] == -24.0);
    CHECK(effect.values[Comp::kAttack] == 5.0);
    CHECK(effect.values[Comp::kMakeup] == 6.0);
    CHECK(effect.values[Comp::kAutoMakeup] == 0.0);
    // What it does not name stays.
    CHECK(effect.values[Comp::kLink] == 100.0);
    CHECK(effect.values[Comp::kHold] == 0.0);
    // Again: nothing changes, so no edit.
    CHECK(ghostnote::core::setEffectPreset(song, master, 0, 0) == nullptr);
}

TEST_CASE("Effect presets: every preset sets values its parameters allow, once each",
          "[core][effects][builtin]") {
    std::size_t total = 0;
    for (const ghostnote::core::EffectKind kind :
         ghostnote::core::enumValues<ghostnote::core::EffectKind>()) {
        const auto presets = ghostnote::core::effectPresets(kind);
        const auto parameters = ghostnote::core::effectParameters(kind);
        std::set<std::string_view> names;
        for (const auto& preset : presets) {
            CAPTURE(ghostnote::core::nameOf(kind), preset.name);
            CHECK(names.insert(preset.name).second);
            CHECK_FALSE(preset.values.empty());
            std::set<std::size_t> set;
            for (const auto& value : preset.values) {
                REQUIRE(value.parameter < parameters.size());
                CHECK(parameters[value.parameter].allows(value.value));
                CHECK(set.insert(value.parameter).second);
            }
            ++total;
        }
    }
    CHECK(total >= 40);
    // Each kind a player plays through a rig has some: the drives, the amp,
    // the equaliser, the modulation kinds, the wah, the delay and the reverb.
    using K = ghostnote::core::EffectKind;
    for (const K kind :
         {K::Overdrive, K::Distortion, K::Fuzz, K::Amp, K::Equalizer, K::Chorus, K::Flanger,
          K::Phaser, K::Tremolo, K::Rotary, K::Wah, K::Delay, K::Reverb, K::Compressor}) {
        CHECK_FALSE(ghostnote::core::effectPresets(kind).empty());
    }
}

TEST_CASE("Effect presets: each applies as one undo step and takes back", "[core][effects]") {
    using K = ghostnote::core::EffectKind;
    for (const K kind : ghostnote::core::enumValues<K>()) {
        for (std::size_t p = 0; p < ghostnote::core::effectPresets(kind).size(); ++p) {
            CAPTURE(ghostnote::core::nameOf(kind), p);
            ghostnote::core::Song song;
            const ChainPlace master = ChainPlace::ofBus(ghostnote::core::Bus::Master);
            song.setEffects(master, {Effect::of(kind)});
            const std::vector<Effect> before = song.effects(master);
            auto edit = ghostnote::core::setEffectPreset(song, master, 0, p);
            if (edit == nullptr) {
                continue; // the kind already stands at the preset's values
            }
            CHECK(edit->name() == "Apply preset");
            edit->apply(song);
            for (const auto& set : ghostnote::core::effectPresets(kind)[p].values) {
                CHECK(song.effects(master)[0].values[set.parameter] == set.value);
            }
            edit->revert(song);
            CHECK(song.effects(master) == before);
        }
    }
}
