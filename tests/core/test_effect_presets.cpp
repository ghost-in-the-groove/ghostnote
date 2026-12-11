// SPDX-License-Identifier: AGPL-3.0-or-later
// The presets of the kinds of effect (ADR-0430): a compressor pedal among the
// compressor's, applied as one undo step, the other values left as they were.
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/effect_macros.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/song.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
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
    CHECK(ghostnote::core::effectPresets(EffectKind::Reverb).empty());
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
