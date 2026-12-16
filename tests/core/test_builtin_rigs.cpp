// SPDX-License-Identifier: AGPL-3.0-or-later
// The rigs that come with Ghostnote (ADR-0437): clean, crunch, lead, metal,
// bass and acoustic, well formed, with four macros each, snapshots, and
// cabinets that are the program's own.
#include <ghostnote/core/builtin_cabinets.hpp>
#include <ghostnote/core/builtin_rigs.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>

#include <catch2/catch_test_macros.hpp>

#include <set>
#include <string>
#include <string_view>

namespace core = ghostnote::core;

TEST_CASE("Built-in rigs: clean, crunch, lead, metal, bass and acoustic", "[core][rig][builtin]") {
    std::set<std::string_view> names;
    for (const core::BuiltinRig& each : core::builtinRigs()) {
        names.insert(each.name);
        CHECK_FALSE(each.title.empty());
        CHECK_FALSE(each.description.empty());
        CHECK(core::findBuiltinRig(each.name).has_value());
    }
    CHECK(names ==
          std::set<std::string_view>{"clean", "crunch", "lead", "metal", "bass", "acoustic"});
    CHECK_FALSE(core::findBuiltinRig("banjo").has_value());
}

TEST_CASE("Built-in rigs: well formed, with the four macros and a snapshot or two",
          "[core][rig][builtin]") {
    for (const core::BuiltinRig& each : core::builtinRigs()) {
        CAPTURE(each.name);
        core::Rig held = each.rig;
        held.id = 1;
        CHECK_NOTHROW(core::checkRig(held));
        // They are what a track can hold.
        core::Song song;
        song.addTrack(core::Track::fromPreset(*core::findInstrumentPreset("electric-guitar")));
        core::Rig rig = each.rig;
        rig.id = 1;
        CHECK_NOTHROW(song.setRigs(0, {rig}));
        REQUIRE(each.rig.macros.size() == 4);
        CHECK(each.rig.macros[0].name == "Gain");
        CHECK(each.rig.macros[1].name == "Tone");
        CHECK(each.rig.macros[2].name == "Ambience");
        CHECK(each.rig.macros[3].name == "Level");
        for (const core::RigMacro& macro : each.rig.macros) {
            CHECK_FALSE(macro.targets.empty());
        }
        // Tone and ambience each drive more than one thing.
        CHECK(each.rig.macros[1].targets.size() >= 2);
        CHECK(each.rig.macros[2].targets.size() >= 1);
        CHECK(each.rig.snapshots.size() >= 1);
        CHECK(each.rig.snapshots.size() <= 2);
        // An amp and a cabinet that is the program's own.
        bool amp = false;
        bool cabinet = false;
        for (const core::RigBlock& block : each.rig.blocks) {
            amp = amp || block.effect.kind == core::EffectKind::Amp;
            if (block.effect.kind == core::EffectKind::Cabinet) {
                REQUIRE(block.files.size() == 1);
                CHECK(core::builtinCabinetOf(*block.files[0]).has_value());
                cabinet = true;
            }
        }
        CHECK(amp);
        CHECK(cabinet);
    }
}

TEST_CASE("Built-in rigs: the bass is on the bass cabinet", "[core][rig][builtin]") {
    const core::Rig& rig = core::builtinRigs()[*core::findBuiltinRig("bass")].rig;
    for (const core::RigBlock& block : rig.blocks) {
        if (block.effect.kind == core::EffectKind::Cabinet) {
            CHECK(core::builtinCabinets()[*core::builtinCabinetOf(*block.files[0])].name ==
                  "bass-4x10");
        }
    }
}

TEST_CASE("Built-in rigs: each has a style and a gain tag from the closed lists",
          "[core][rig][builtin]") {
    for (const core::BuiltinRig& each : core::builtinRigs()) {
        CAPTURE(each.name);
        CHECK_FALSE(core::nameOf(each.style).empty());
        CHECK_FALSE(core::nameOf(each.gain).empty());
        // Their names read back as the tags.
        CHECK(core::parseName<core::RigStyle>(core::nameOf(each.style)) == each.style);
        CHECK(core::parseName<core::RigGain>(core::nameOf(each.gain)) == each.gain);
    }
    // Each style is the one of the rig that is named for it.
    for (const core::RigStyle style : core::enumValues<core::RigStyle>()) {
        const auto found = core::findBuiltinRig(core::nameOf(style));
        REQUIRE(found.has_value());
        CHECK(core::builtinRigs()[*found].style == style);
    }
    CHECK(core::builtinRigs()[*core::findBuiltinRig("clean")].gain == core::RigGain::Low);
    CHECK(core::builtinRigs()[*core::findBuiltinRig("crunch")].gain == core::RigGain::Medium);
    CHECK(core::builtinRigs()[*core::findBuiltinRig("metal")].gain == core::RigGain::High);
    CHECK_FALSE(core::parseName<core::RigStyle>("jazz").has_value());
}
