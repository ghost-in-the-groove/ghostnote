// SPDX-License-Identifier: AGPL-3.0-or-later
// One effect at an address (ADR-0464): an effect of a chain and a block of a
// rig are edited by the same rules, whichever holds them.
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/effect_address.hpp>
#include <ghostnote/core/effect_macros.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <cstddef>
#include <memory>
#include <stdexcept>
#include <string_view>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

namespace core = ghostnote::core;
using Catch::Matchers::ContainsSubstring;
using core::ChainPlace;
using core::Effect;
using core::EffectKind;
using core::ParameterValue;
using core::Song;
using CompP = core::CompressorParameter;

namespace {

// A guitar track whose chain holds a compressor, and whose rig 1 holds one
// as block 1.
Song songWithBoth() {
    Song song;
    song.addTrack(core::Track::fromPreset(*core::findInstrumentPreset("electric-guitar")));
    song.appendMeasures(1);
    song.setEffects(ChainPlace::ofTrack(0), {Effect::of(EffectKind::Compressor)});
    core::Rig rig{.id = 0, .name = "Board"};
    rig.blocks.push_back(core::RigBlock{.id = 1, .effect = Effect::of(EffectKind::Compressor)});
    rig.nextBlock = 2;
    core::loadRig(song, 0, std::move(rig))->apply(song);
    return song;
}

const Effect& chainEffect(const Song& song) {
    return song.effects(ChainPlace::ofTrack(0)).front();
}

const Effect& rigBlock(const Song& song) {
    return song.track(0).rigs().front().blocks.front().effect;
}

} // namespace

TEST_CASE("effect address: a block's values out of range are held, as a chain effect's are",
          "[core][effects][rig]") {
    Song song = songWithBoth();
    const std::vector<ParameterValue> over{{CompP::kThreshold, 9.0}, {CompP::kRatio, 0.5}};

    auto chain = core::setEffectParameters(song, ChainPlace::ofTrack(0), 0, over);
    REQUIRE(chain != nullptr);
    chain->apply(song);
    auto block = core::setRigBlockParameters(song, 0, 1, 1, over);
    REQUIRE(block != nullptr);
    block->apply(song);

    CHECK(chainEffect(song).values[CompP::kThreshold] == 0.0);
    CHECK(chainEffect(song).values[CompP::kRatio] == 1.0);
    CHECK(rigBlock(song).values == chainEffect(song).values);
}

TEST_CASE("effect address: a chain's effect and a rig's block are found by their address",
          "[core][effects][rig]") {
    const Song song = songWithBoth();
    const core::EffectAddress chain = core::chainEffectAddress(song, ChainPlace::ofTrack(0), 0);
    REQUIRE(std::holds_alternative<core::ChainEffectAddress>(chain));
    CHECK(std::get<core::ChainEffectAddress>(chain).effect == chainEffect(song).id);
    CHECK(&core::effectAt(song, chain) == &chainEffect(song));
    const core::RigBlockAddress block{.track = 0, .rig = 1, .block = 1};
    CHECK(&core::effectAt(song, block) == &rigBlock(song));
    CHECK(core::findEffect(song, block) == &rigBlock(song));

    // What is missing is named, and found as nothing.
    const auto missing = [&](const core::EffectAddress& address, const char* reason) {
        CHECK(core::findEffect(song, address) == nullptr);
        CHECK_THROWS_WITH(core::effectAt(song, address), ContainsSubstring(reason));
        CHECK_THROWS_AS(core::bypassEffect(song, address, true), std::out_of_range);
    };
    missing(core::ChainEffectAddress{.place = ChainPlace::ofTrack(0), .effect = 9}, "no effect 9");
    missing(core::ChainEffectAddress{.place = ChainPlace::ofTrack(4), .effect = 1}, "no track 4");
    missing(core::RigBlockAddress{.track = 0, .rig = 1, .block = 9}, "no block 9 in rig 1");
    missing(core::RigBlockAddress{.track = 0, .rig = 7, .block = 1}, "no rig 7 on track 0");
    missing(core::RigBlockAddress{.track = 3, .rig = 1, .block = 1}, "no track 3");
    CHECK_THROWS_AS(core::chainEffectAddress(song, ChainPlace::ofTrack(0), 1), std::out_of_range);
}

TEST_CASE("effect address: every verb follows the same rules in a chain and in a rig",
          "[core][effects][rig]") {
    Song song = songWithBoth();
    const core::EffectAddress chain = core::chainEffectAddress(song, ChainPlace::ofTrack(0), 0);
    const core::EffectAddress block = core::RigBlockAddress{.track = 0, .rig = 1, .block = 1};

    // Each edit is one step named for what holds the effect, undone to the
    // song it was, and nothing when it would change nothing.
    const auto step = [&](std::unique_ptr<core::Command> edit, std::string_view name) {
        REQUIRE(edit != nullptr);
        CHECK(edit->name() == name);
        const Song before = song;
        edit->apply(song);
        CHECK(song != before);
        edit->revert(song);
        CHECK(song == before);
        edit->apply(song);
    };
    const std::size_t knee = CompP::kKnee;
    for (const auto& [at, change, reset, bypass, on] :
         {std::tuple(chain, "Change effect", "Reset effect", "Bypass effect", "Turn effect on"),
          std::tuple(block, "Change block", "Reset block", "Bypass block", "Turn block on")}) {
        step(core::setEffectParameter(song, at, knee, 3.0), change);
        CHECK(core::setEffectParameter(song, at, knee, 3.0) == nullptr);
        CHECK_THROWS_WITH(core::setEffectParameter(song, at, CompP::kThreshold, 9.0),
                          ContainsSubstring("must be from -60 to 0"));
        CHECK_THROWS_AS(core::setEffectParameter(song, at, 99, 0.0), std::out_of_range);

        const std::vector<ParameterValue> over{{CompP::kThreshold, -99.0}};
        step(core::setEffectParameters(song, at, over), change);
        CHECK(core::effectAt(song, at).values[CompP::kThreshold] == -60.0);
        CHECK(core::setEffectParameters(song, at, over) == nullptr);
        step(core::setEffectParameters(song, at, std::vector<ParameterValue>{{knee, 6.0}},
                                       "Named edit"),
             "Named edit");

        step(core::setEffectMacro(song, at, 0, 1.0), change);
        CHECK_THROWS_AS(core::setEffectMacro(song, at, 99, 0.5), std::out_of_range);
        step(core::setEffectPreset(song, at, 0), "Apply preset");
        CHECK(core::setEffectPreset(song, at, 0) == nullptr);
        CHECK_THROWS_AS(core::setEffectPreset(song, at, 999), std::out_of_range);

        const std::vector<std::size_t> threshold{CompP::kThreshold};
        step(core::setEffectParameters(song, at,
                                       std::vector<ParameterValue>{{CompP::kThreshold, -31.5}}),
             change);
        step(core::resetEffect(song, at, threshold), reset);
        step(core::resetEffect(song, at), reset);
        CHECK(core::resetEffect(song, at) == nullptr);

        step(core::bypassEffect(song, at, true), bypass);
        CHECK(core::bypassEffect(song, at, true) == nullptr);
        step(core::bypassEffect(song, at, false), on);
    }
    // The same edits leave the same effect, wherever it sits.
    CHECK(rigBlock(song).values == chainEffect(song).values);
}
