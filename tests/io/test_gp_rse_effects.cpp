// SPDX-License-Identifier: AGPL-3.0-or-later
#include "gp_rig.hpp"
#include <catch2/catch_test_macros.hpp>
#include <pugixml.hpp>

#include <string>

namespace {
namespace core = ghostnote::core;
using core::EffectKind;

ghostnote::io::detail::SoundRig readChain(const std::string& effects) {
    pugi::xml_document xml;
    const auto text = "<Sound><RSE><EffectChain>" + effects + "</EffectChain></RSE></Sound>";
    REQUIRE(xml.load_string(text.c_str()));
    return ghostnote::io::detail::rigOfSound(xml.child("Sound"));
}

TEST_CASE("Guitar Pro Top 30: bass is independent of drive and zero amounts add no effects",
          "[io][guitarpro][rig]") {
    const auto dry = readChain(R"(<Effect id="A01_ComboTop30">
      <Parameters>0.2 0.8 1 0.5 0.7 0 1 0</Parameters></Effect>)");
    REQUIRE(dry.rig.has_value());
    const auto& blocks = dry.rig->blocks;
    REQUIRE(blocks.size() == 2);
    using A = core::AmpParameter;
    CHECK(blocks[0].effect.kind == EffectKind::Amp);
    CHECK(blocks[0].effect.values[A::kGain] == core::Effect::of(EffectKind::Amp).values[A::kGain]);
    CHECK(blocks[0].effect.values[A::kBass] == 20);
    CHECK(blocks[0].effect.values[A::kTreble] == 80);
    CHECK(blocks[0].effect.values[A::kPresence] == 0);
    CHECK(blocks[0].effect.values[A::kMaster] == 0);
    CHECK(blocks[1].effect.kind == EffectKind::Cabinet);
}

TEST_CASE("Guitar Pro Top 30: keep integrated tremolo and reverb before the next pedal",
          "[io][guitarpro][rig]") {
    const auto wet = readChain(R"(<Effect id="A01_ComboTop30">
      <Parameters>0.5 0.5 0.5 0.3 0.5 0.25 0.5 0.8</Parameters></Effect>
      <Effect id="E03_OverdriveScreamer"><Parameters>0.25 0.75 0.25</Parameters></Effect>
      <Effect id="E23_TremoloOpto"><ByPass/><Parameters>1 1</Parameters></Effect>)");
    REQUIRE(wet.rig.has_value());
    const auto& blocks = wet.rig->blocks;
    REQUIRE(blocks.size() == 5);
    CHECK(blocks[0].effect.values[core::AmpParameter::kMaster] < 0);
    CHECK(blocks[2].effect.kind == EffectKind::Tremolo);
    CHECK(blocks[2].effect.values[core::TremoloParameter::kDepth] == 80);
    CHECK(blocks[3].effect.kind == EffectKind::Reverb);
    CHECK(blocks[3].effect.values[core::ReverbParameter::kMix] > 0);
    CHECK(blocks[4].effect.kind == EffectKind::Overdrive);
    CHECK(blocks[4].effect.values[core::DrivePedalParameter::kDrive] == 12);
    CHECK(blocks[4].effect.values[core::DrivePedalParameter::kTone] == 50);
    CHECK(blocks[4].effect.values[core::DrivePedalParameter::kLevel] == -6);
}

TEST_CASE("Guitar Pro effects: clamp optical tremolo and keep unfamiliar layouts on defaults",
          "[io][guitarpro][rig]") {
    const auto read =
        readChain(R"(<Effect id="E23_TremoloOpto"><Parameters>-1 3</Parameters></Effect>
      <Effect id="E03_OverdriveScreamer"><Parameters>0.25 0</Parameters></Effect>
      <Effect id="A01_ComboTop30"><ByPass/><Parameters>1 1 1 1 1 1 1 1</Parameters></Effect>)");
    REQUIRE(read.rig.has_value());
    const auto& blocks = read.rig->blocks;
    REQUIRE(blocks.size() == 2);
    CHECK(blocks[0].effect.values[core::TremoloParameter::kRate] == 1);
    CHECK(blocks[0].effect.values[core::TremoloParameter::kDepth] == 100);
    CHECK(blocks[1].effect.values[core::DrivePedalParameter::kTone] == 0);
}
} // namespace
