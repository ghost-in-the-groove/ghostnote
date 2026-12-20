// SPDX-License-Identifier: AGPL-3.0-or-later
// What each kind of effect is, said once (ADR-0466): one test walks every kind
// and holds the tables that say the same things in other places to its row, so
// that a new kind fails here until every table has it.
#include <ghostnote/core/asset.hpp>
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/document.hpp>
#include <ghostnote/core/effect_kind_facts.hpp>
#include <ghostnote/core/effect_macros.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/names.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace core = ghostnote::core;
using core::Effect;
using core::EffectKind;
using core::Placement;

namespace {

EffectKind kindAt(std::size_t k) {
    return static_cast<EffectKind>(k);
}

core::Document documentWithARig() {
    core::Song song;
    song.addTrack(core::Track::fromPreset(*core::findInstrumentPreset("electric-guitar")));
    song.appendMeasures(1);
    core::Document doc(std::move(song));
    doc.execute(core::addRig(doc.song(), 0, "Rig"));
    return doc;
}

std::shared_ptr<const core::Asset> fileFor(core::AssetKind kind) {
    return core::Asset::make({std::uint8_t{1}, std::uint8_t{2}},
                             {.kind = kind,
                              .extension = kind == core::AssetKind::Capture ? "nam" : "wav",
                              .name = "File",
                              .author = "Someone",
                              .licence = "CC0-1.0"});
}

} // namespace

TEST_CASE("core.effect kinds: every kind has its row, in its place", "[core][effects]") {
    for (std::size_t k = 0; k < core::kEnumCount<EffectKind>; ++k) {
        const EffectKind kind = kindAt(k);
        INFO(core::nameOf(kind));
        const core::EffectKindFacts& facts = core::effectKindFacts(kind);
        CHECK(facts.kind == kind);
        // What is said about a kind agrees with itself: what routes the sound,
        // is made at the source or stands at a rig's input needs a rig.
        if (facts.routes || facts.madeAtSource || facts.atRigInput) {
            CHECK(facts.placement == Placement::RigOnly);
        }
        if (facts.madeAtSource) {
            CHECK(facts.atRigInput);
        }
        // The functions the rest of the code asks read the row.
        CHECK(core::onlyInRig(kind) == (facts.placement == Placement::RigOnly));
        CHECK(core::madeAtSource(kind) == facts.madeAtSource);
        // A kind that plays files needs a rig, which carries them.
        if (core::blockFiles(kind).most > 0) {
            CHECK(facts.placement == Placement::RigOnly);
        }
    }
}

TEST_CASE("core.effect kinds: every kind has names for its parameters and macros",
          "[core][effects]") {
    for (std::size_t k = 0; k < core::kEnumCount<EffectKind>; ++k) {
        const EffectKind kind = kindAt(k);
        INFO(core::nameOf(kind));
        CHECK_FALSE(core::nameOf(kind).empty());
        for (const core::EffectParameter& parameter : core::effectParameters(kind)) {
            CHECK_FALSE(parameter.name.empty());
        }
        for (const core::Macro& macro : core::effectMacros(kind)) {
            CHECK_FALSE(macro.name.empty());
        }
    }
}

TEST_CASE("core.effect kinds: where a kind goes is what the chain and the rig accept",
          "[core][effects][rig]") {
    for (std::size_t k = 0; k < core::kEnumCount<EffectKind>; ++k) {
        const EffectKind kind = kindAt(k);
        INFO(core::nameOf(kind));
        const core::Document doc = documentWithARig();

        // A chain takes the kinds that go in a chain, and refuses the others.
        if (core::effectKindFacts(kind).placement == Placement::ChainAndRig) {
            CHECK_NOTHROW(core::addEffect(doc.song(), core::ChainPlace::ofTrack(0), kind));
        } else {
            CHECK_THROWS_AS(core::addEffect(doc.song(), core::ChainPlace::ofTrack(0), kind),
                            std::invalid_argument);
        }

        // A rig takes every kind.
        CHECK_NOTHROW(core::addRigBlock(doc.song(), 0, 1, kind));
    }
}

TEST_CASE("core.effect kinds: a kind that plays files takes them, the others refuse them",
          "[core][effects][rig]") {
    for (std::size_t k = 0; k < core::kEnumCount<EffectKind>; ++k) {
        const EffectKind kind = kindAt(k);
        INFO(core::nameOf(kind));
        const core::BlockFiles files = core::blockFiles(kind);
        const core::Document doc = documentWithARig();
        if (files.most > 0) {
            CHECK_NOTHROW(
                core::addRigBlock(doc.song(), 0, 1, kind, std::nullopt, fileFor(files.kind)));
        } else {
            CHECK_THROWS_AS(core::addRigBlock(doc.song(), 0, 1, kind, std::nullopt,
                                              fileFor(core::AssetKind::ImpulseResponse)),
                            std::invalid_argument);
        }
    }
}

TEST_CASE("core.effect kinds: a block that needs a file and has none changes nothing",
          "[core][effects][rig]") {
    // The card says what the audio does: a cabinet or a capture with no file
    // passes the sound as it does switched off (ADR-0447).
    for (std::size_t k = 0; k < core::kEnumCount<EffectKind>; ++k) {
        const EffectKind kind = kindAt(k);
        INFO(core::nameOf(kind));
        const core::BlockFiles files = core::blockFiles(kind);
        core::RigBlock block{.id = 1, .effect = Effect::of(kind)};
        if (files.most == 0) {
            // The effect says it all.
            CHECK(core::blockChangesSound(block) == core::changesSound(block.effect));
            continue;
        }
        CHECK(core::changesSound(block.effect));
        CHECK_FALSE(core::blockChangesSound(block));
        block.files = {core::AssetRef()};
        CHECK_FALSE(core::blockChangesSound(block));
        block.files = {fileFor(files.kind)};
        CHECK(core::blockChangesSound(block));
        block.effect.bypassed = true;
        CHECK_FALSE(core::blockChangesSound(block));
    }
}
