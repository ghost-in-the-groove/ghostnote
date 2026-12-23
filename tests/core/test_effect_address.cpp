// SPDX-License-Identifier: AGPL-3.0-or-later
// One effect at an address (ADR-0464): an effect of a chain and a block of a
// rig are edited by the same rules, whichever holds them.
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/effect_address.hpp>
#include <ghostnote/core/effect_defaults.hpp>
#include <ghostnote/core/effect_macros.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <cstddef>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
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

TEST_CASE("effect address: a reset goes back to the values it is given, in a chain and in a rig",
          "[core][effects][rig]") {
    Song song = songWithBoth();
    const core::EffectAddress chain = core::chainEffectAddress(song, ChainPlace::ofTrack(0), 0);
    const core::EffectAddress block = core::RigBlockAddress{.track = 0, .rig = 1, .block = 1};
    // The player's own default for a compressor: not the kind's own values.
    std::vector<double> own = Effect::of(EffectKind::Compressor).values;
    own[CompP::kThreshold] = -33.0;
    own[CompP::kKnee] = 4.0;
    const std::span<const std::size_t> every;

    for (const auto& [at, name] : {std::pair(chain, std::string_view("Reset effect")),
                                   std::pair(block, std::string_view("Reset block"))}) {
        const std::vector<ParameterValue> moved{{CompP::kThreshold, -10.0}, {CompP::kKnee, 1.0}};
        core::setEffectParameters(song, at, moved)->apply(song);
        CHECK_FALSE(core::effectAtDefaults(core::effectAt(song, at), {}, own));

        // One step, named as a reset is, to their values, the same wherever it sits.
        auto reset = core::resetEffect(song, at, every, own);
        REQUIRE(reset != nullptr);
        CHECK(reset->name() == name);
        reset->apply(song);
        CHECK(core::effectAt(song, at).values[CompP::kThreshold] == -33.0);
        CHECK(core::effectAt(song, at).values[CompP::kKnee] == 4.0);
        CHECK(core::effectAtDefaults(core::effectAt(song, at), {}, own));
        // Not at the kind's own values, and with none given it goes back to those.
        CHECK_FALSE(core::effectAtDefaults(core::effectAt(song, at)));
        CHECK(core::resetEffect(song, at, every, own) == nullptr);
        CHECK(core::resetEffect(song, at) != nullptr);

        // Only the parameters named.
        core::setEffectParameters(song, at, moved)->apply(song);
        const std::vector<std::size_t> threshold{CompP::kThreshold};
        auto some = core::resetEffect(song, at, threshold, own);
        REQUIRE(some != nullptr);
        some->apply(song);
        CHECK(core::effectAt(song, at).values[CompP::kThreshold] == -33.0);
        CHECK(core::effectAt(song, at).values[CompP::kKnee] == 1.0);
        CHECK(core::effectAtDefaults(core::effectAt(song, at), threshold, own));

        // Another number of values than the kind has is refused; one out of
        // range is held, as a preset's is.
        CHECK_THROWS_AS(core::resetEffect(song, at, every, std::vector<double>{1.0}),
                        std::invalid_argument);
        std::vector<double> over = own;
        over[CompP::kThreshold] = -99.0;
        core::resetEffect(song, at, every, over)->apply(song);
        CHECK(core::effectAt(song, at).values[CompP::kThreshold] == -60.0);
        core::resetEffect(song, at)->apply(song);
    }
    CHECK(rigBlock(song).values == chainEffect(song).values);
}

TEST_CASE("effect address: an effect added starts from the values it is given, in one step",
          "[core][effects]") {
    Song song = songWithBoth();
    std::vector<double> own = Effect::of(EffectKind::Compressor).values;
    own[CompP::kThreshold] = -33.0;
    own[CompP::kRatio] = 8.0;

    auto added =
        core::addEffect(song, ChainPlace::ofTrack(0), EffectKind::Compressor, std::nullopt, own);
    REQUIRE(added != nullptr);
    CHECK(added->name() == "Add effect");
    added->apply(song);
    const Effect& made = song.effects(ChainPlace::ofTrack(0)).back();
    CHECK(made.kind == EffectKind::Compressor);
    CHECK(made.values[CompP::kThreshold] == -33.0);
    CHECK(made.values[CompP::kRatio] == 8.0);
    added->revert(song);
    CHECK(song.effects(ChainPlace::ofTrack(0)).size() == 1);

    // Out of range is held; another number of values is refused; none is the
    // kind's own.
    own[CompP::kThreshold] = -99.0;
    core::addEffect(song, ChainPlace::ofTrack(0), EffectKind::Compressor, std::nullopt, own)
        ->apply(song);
    CHECK(song.effects(ChainPlace::ofTrack(0)).back().values[CompP::kThreshold] == -60.0);
    CHECK_THROWS_AS(core::addEffect(song, ChainPlace::ofTrack(0), EffectKind::Compressor,
                                    std::nullopt, std::vector<double>{1.0}),
                    std::invalid_argument);
    core::addEffect(song, ChainPlace::ofTrack(0), EffectKind::Compressor)->apply(song);
    CHECK(song.effects(ChainPlace::ofTrack(0)).back().values ==
          Effect::of(EffectKind::Compressor).values);
}
