// SPDX-License-Identifier: AGPL-3.0-or-later
// The blocks a rig makes at its source (ADR-0410, section 7): an octaver and a
// whammy pedal, only in a rig, standing at its input before every other
// block, one of each at most; added there; their parameters; the whammy bar
// as a lane a block may follow.
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/document.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace core = ghostnote::core;
using Catch::Matchers::ContainsSubstring;
using core::Effect;
using core::EffectKind;
using core::Rig;
using core::RigBlock;

namespace {

RigBlock blockOf(core::RigBlockId id, EffectKind kind) {
    return RigBlock{.id = id, .effect = Effect::of(kind)};
}

Rig rigOf(std::vector<RigBlock> blocks) {
    Rig rig{.id = 1, .name = "Rig", .blocks = std::move(blocks)};
    for (const RigBlock& b : rig.blocks) {
        rig.nextBlock = std::max(rig.nextBlock, b.id + 1);
    }
    return rig;
}

std::string refusal(const Rig& rig) {
    try {
        core::checkRig(rig);
    } catch (const std::invalid_argument& error) {
        return error.what();
    }
    return "";
}

std::vector<EffectKind> kinds(const Rig& rig) {
    std::vector<EffectKind> out;
    for (const RigBlock& b : rig.blocks) {
        out.push_back(b.effect.kind);
    }
    return out;
}

} // namespace

TEST_CASE("source blocks: an octaver and a whammy pedal are made at the source, only in a rig",
          "[core][rig][pitch]") {
    for (const EffectKind kind : {EffectKind::Octaver, EffectKind::Whammy}) {
        CHECK(core::madeAtSource(kind));
        CHECK(core::onlyInRig(kind));
    }
    CHECK_FALSE(core::madeAtSource(EffectKind::Wah));
    CHECK(core::nameOf(EffectKind::Octaver) == "octaver");
    CHECK(core::nameOf(EffectKind::Whammy) == "whammy");
    CHECK(core::nameOf(core::LaneSource::WhammyBar) == "whammy-bar");

    // Their intervals in semitones, two octaves either way; the whammy's
    // position glides, so it may follow a lane; its intervals do not move.
    const auto octaver = core::effectParameters(EffectKind::Octaver);
    CHECK(octaver[core::OctaverParameter::kFirst].unit == core::ParameterUnit::Semitones);
    CHECK(octaver[core::OctaverParameter::kFirst].initial == -12.0);
    CHECK(octaver[core::OctaverParameter::kSecond].initial == -24.0);
    CHECK(octaver[core::OctaverParameter::kSecond].min == -24.0);
    CHECK(octaver[core::OctaverParameter::kSecond].max == 24.0);
    const auto whammy = core::effectParameters(EffectKind::Whammy);
    CHECK(whammy[core::WhammyParameter::kPosition].glides());
    CHECK(whammy[core::WhammyParameter::kToe].initial == 12.0);
    CHECK(whammy[core::WhammyParameter::kDry].initial == 0.0);

    // As made, both change the sound; dry alone they leave it as it is.
    CHECK(core::changesSound(Effect::of(EffectKind::Octaver)));
    CHECK(core::changesSound(Effect::of(EffectKind::Whammy)));
    Effect dry = Effect::of(EffectKind::Whammy);
    dry.values[core::WhammyParameter::kLevel] = 0.0;
    dry.values[core::WhammyParameter::kDry] = 100.0;
    CHECK_FALSE(core::changesSound(dry));
}

TEST_CASE("source blocks: they stand at the rig's input, in a row, one of each at most",
          "[core][rig][pitch]") {
    CHECK(refusal(rigOf({blockOf(1, EffectKind::Octaver)})).empty());
    CHECK(refusal(rigOf({blockOf(1, EffectKind::Whammy), blockOf(2, EffectKind::Octaver),
                         blockOf(3, EffectKind::Amp)}))
              .empty());
    CHECK_THAT(refusal(rigOf({blockOf(1, EffectKind::Amp), blockOf(2, EffectKind::Octaver)})),
               ContainsSubstring("stands at the rig's input"));
    CHECK_THAT(refusal(rigOf({blockOf(1, EffectKind::Octaver), blockOf(2, EffectKind::Utility),
                              blockOf(3, EffectKind::Whammy)})),
               ContainsSubstring("before every other block"));
    CHECK_THAT(refusal(rigOf({blockOf(1, EffectKind::Octaver), blockOf(2, EffectKind::Octaver)})),
               ContainsSubstring("one octaver at most"));
    // In a row, the cable from the block before written or not; a second
    // fed from the input stands beside the first, not after it.
    Rig fed = rigOf({blockOf(1, EffectKind::Whammy), blockOf(2, EffectKind::Octaver)});
    fed.blocks[1].from = {core::RigCable::ofBlock(1)};
    CHECK(refusal(fed).empty());
    fed.blocks[1].from = {core::RigCable::ofInput()};
    CHECK_THAT(refusal(fed), ContainsSubstring("stands at the rig's input"));
    // The whammy's position may follow the whammy bar.
    Rig following = rigOf({blockOf(1, EffectKind::Whammy)});
    following.blocks[0].follows = {
        {.parameter = core::WhammyParameter::kPosition, .source = core::LaneSource::WhammyBar}};
    CHECK(refusal(following).empty());
    following.blocks[0].follows = {
        {.parameter = core::WhammyParameter::kToe, .source = core::LaneSource::WhammyBar}};
    CHECK(refusal(following).empty()); // an interval glides too
}

TEST_CASE("source blocks: added with no place, they go to the input after the others made there",
          "[core][rig][pitch]") {
    core::Song song;
    song.addTrack(core::Track::fromPreset(*core::findInstrumentPreset("electric-guitar")));
    song.appendMeasures(1);
    core::Document doc(std::move(song));
    doc.execute(core::addRig(doc.song(), 0, "Pitch"));
    doc.execute(core::addRigBlock(doc.song(), 0, 1, EffectKind::Amp));
    doc.execute(core::addRigBlock(doc.song(), 0, 1, EffectKind::Whammy));
    doc.execute(core::addRigBlock(doc.song(), 0, 1, EffectKind::Octaver));
    doc.execute(core::addRigBlock(doc.song(), 0, 1, EffectKind::Utility));
    const Rig& rig = doc.song().track(0).rigs().front();
    CHECK(kinds(rig) == std::vector{EffectKind::Whammy, EffectKind::Octaver, EffectKind::Amp,
                                    EffectKind::Utility});
    // In front of the amp, then the amp moved before them: refused.
    CHECK_THROWS_WITH(core::addRigBlock(doc.song(), 0, 1, EffectKind::Octaver),
                      ContainsSubstring("one octaver at most"));
    CHECK_THROWS_WITH(core::moveRigBlock(doc.song(), 0, 1, 1, rig.blocks.front().id),
                      ContainsSubstring("stands at the rig's input"));
    CHECK_THROWS_WITH(core::addRigBlock(doc.song(), 0, 1, EffectKind::Amp, rig.blocks.front().id),
                      ContainsSubstring("stands at the rig's input"));
}
