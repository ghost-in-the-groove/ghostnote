// SPDX-License-Identifier: AGPL-3.0-or-later
// What the cards of a rig's blocks need (ADR-0441, section 10.4 and 10.5):
// several values of a block as one step, a macro of its kind (the main knobs,
// now also of the kinds that only sit in a rig), a preset, a reset, its kind
// changed in place and a snapshot's value given to the whole rig. Each is one
// undo step, undone and redone to exactly the rig it was.
#include <ghostnote/core/builtin_cabinets.hpp>
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/document.hpp>
#include <ghostnote/core/effect_defaults.hpp>
#include <ghostnote/core/effect_macros.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace core = ghostnote::core;
using Catch::Approx;
using Catch::Matchers::ContainsSubstring;
using core::Document;
using core::Effect;
using core::EffectKind;
using core::ParameterValue;
using core::Rig;
using core::RigBlock;
using core::RigBlockId;
using core::RigCable;
using core::Song;

namespace {

RigBlock blockOf(RigBlockId id, EffectKind kind, std::vector<RigCable> from = {}) {
    return RigBlock{.id = id, .effect = Effect::of(kind), .from = std::move(from)};
}

Document documentWith(std::vector<RigBlock> blocks) {
    Song song;
    song.addTrack(core::Track::fromPreset(*core::findInstrumentPreset("electric-guitar")));
    song.appendMeasures(1);
    Document doc(std::move(song));
    Rig rig{.id = 0, .name = "Board", .blocks = std::move(blocks)};
    for (const RigBlock& block : rig.blocks) {
        rig.nextBlock = std::max(rig.nextBlock, block.id + 1);
    }
    doc.execute(core::loadRig(doc.song(), 0, std::move(rig)));
    return doc;
}

const Rig& rigOf(const Document& doc) {
    return doc.song().track(0).rigs().front();
}

const Effect& effectOf(const Document& doc, RigBlockId block) {
    return rigOf(doc).find(block)->effect;
}

double valueOf(const Document& doc, RigBlockId block, std::size_t parameter) {
    return effectOf(doc, block).values[parameter];
}

// Runs `command` as one undo step named `name`: undone it gives the rig back
// as it was, redone as it came out.
void runAsOneStep(Document& doc, std::unique_ptr<core::Command> command, std::string_view name) {
    REQUIRE(command != nullptr);
    CHECK(command->name() == name);
    const std::vector<Rig> before = doc.song().track(0).rigs();
    const std::size_t undoable = doc.undoCount();
    doc.execute(std::move(command));
    CHECK(doc.undoCount() == undoable + 1);
    const std::vector<Rig> after = doc.song().track(0).rigs();
    CHECK(after != before);
    doc.undo();
    CHECK(doc.song().track(0).rigs() == before);
    doc.redo();
    CHECK(doc.song().track(0).rigs() == after);
}

void refused(const Document& doc, const std::function<void()>& edit, std::string_view reason) {
    const std::vector<Rig> before = doc.song().track(0).rigs();
    CHECK_THROWS_WITH(edit(), ContainsSubstring(std::string(reason)));
    CHECK(doc.song().track(0).rigs() == before);
}

constexpr EffectKind kRigOnly[] = {EffectKind::Gate,    EffectKind::Cabinet, EffectKind::Capture,
                                   EffectKind::Octaver, EffectKind::Whammy,  EffectKind::Split,
                                   EffectKind::Mix};

} // namespace

TEST_CASE("rig block values: the kinds that only sit in a rig have main knobs", "[core][rig]") {
    for (const EffectKind kind : kRigOnly) {
        CAPTURE(core::nameOf(kind));
        const auto parameters = core::effectParameters(kind);
        const auto macros = core::effectMacros(kind);
        CHECK(macros.size() >= 2);
        const auto face = core::faceMacros(Effect::of(kind));
        CHECK((face.count >= 1 || kind == EffectKind::Split)); // a split's knobs show with a mode
        CHECK(face.count <= core::kMostMacros);
        std::set<std::string> names;
        for (const core::Macro& macro : macros) {
            CAPTURE(macro.name);
            REQUIRE_FALSE(macro.moves.empty());
            for (const core::MacroMove& move : macro.moves) {
                REQUIRE(move.parameter < parameters.size());
                CHECK(parameters[move.parameter].allows(move.from));
                CHECK(parameters[move.parameter].allows(move.to));
                CHECK(move.from != move.to);
            }
            if (macro.need) {
                REQUIRE(macro.need->parameter < parameters.size());
            }
            // The names of one kind differ, even the ones that show in turn.
            CHECK(names.insert(std::string(macro.name)).second);
        }
    }
    using V = std::vector<std::string>;
    const auto namesOf = [](const Effect& effect) {
        V names;
        const auto face = core::faceMacros(effect);
        for (std::size_t i = 0; i < face.count; ++i) {
            names.emplace_back(core::effectMacros(effect.kind)[face.places[i]].name);
        }
        return names;
    };
    CHECK(namesOf(Effect::of(EffectKind::Cabinet)) == V{"blend", "level"});
    CHECK(namesOf(Effect::of(EffectKind::Capture)) == V{"input", "level"});
    CHECK(namesOf(Effect::of(EffectKind::Octaver)) == V{"dry", "first", "second"});
    CHECK(namesOf(Effect::of(EffectKind::Whammy)) == V{"position", "level", "dry"});
    CHECK(namesOf(Effect::of(EffectKind::Mix)) == V{"level-1", "level-2", "level-3", "level-4"});
    // A gate's threshold and a split's knobs show with the mode that hears them.
    Effect gate = Effect::of(EffectKind::Gate);
    gate.values[core::GateParameter::kMode] = static_cast<double>(core::GateMode::Level);
    CHECK(namesOf(gate) == V{"threshold", "release", "range"});
    gate.values[core::GateParameter::kMode] = static_cast<double>(core::GateMode::Notes);
    CHECK(namesOf(gate) == V{"release", "range"});
    Effect split = Effect::of(EffectKind::Split);
    CHECK(namesOf(split).empty()); // both outputs get all: no knob to turn
    split.values[core::SplitParameter::kMode] = static_cast<double>(core::SplitMode::Balance);
    CHECK(namesOf(split) == V{"balance"});
    split.values[core::SplitParameter::kMode] = static_cast<double>(core::SplitMode::Frequency);
    CHECK(namesOf(split) == V{"crossover"});
}

TEST_CASE("rig block values: several values of a block are one step", "[core][rig]") {
    Document doc = documentWith({blockOf(1, EffectKind::Cabinet)});
    const std::vector<ParameterValue> set{{core::CabinetParameter::kBlend, 40.0},
                                          {core::CabinetParameter::kLevel, -3.0}};
    runAsOneStep(doc, core::setRigBlockParameters(doc.song(), 0, 1, 1, set), "Change block");
    CHECK(valueOf(doc, 1, core::CabinetParameter::kBlend) == Approx(40.0));
    CHECK(valueOf(doc, 1, core::CabinetParameter::kLevel) == Approx(-3.0));

    // What is there already is no step; a value out of range is held to it,
    // as a chain effect's is (ADR-0464).
    CHECK(core::setRigBlockParameters(doc.song(), 0, 1, 1, set) == nullptr);
    const std::vector<ParameterValue> over{{core::CabinetParameter::kBlend, 10.0},
                                           {core::CabinetParameter::kLevel, 99.0}};
    runAsOneStep(doc, core::setRigBlockParameters(doc.song(), 0, 1, 1, over), "Change block");
    CHECK(valueOf(doc, 1, core::CabinetParameter::kBlend) == Approx(10.0));
    CHECK(valueOf(doc, 1, core::CabinetParameter::kLevel) == Approx(24.0));

    CHECK_THROWS_AS(
        core::setRigBlockParameters(doc.song(), 0, 1, 1, std::vector<ParameterValue>{{9, 0.0}}),
        std::out_of_range);
    CHECK_THROWS_AS(core::setRigBlockParameters(doc.song(), 0, 1, 7, set), std::out_of_range);
}

TEST_CASE("rig block values: a macro of a block sets what it moves, as one step", "[core][rig]") {
    Document doc = documentWith({blockOf(1, EffectKind::Octaver), blockOf(2, EffectKind::Mix),
                                 blockOf(3, EffectKind::Gate)});
    // A mix's level: the macro's ends are the parameter's range.
    const std::size_t level = core::findMacro(effectOf(doc, 2), "level-2").value();
    runAsOneStep(doc, core::setRigBlockMacro(doc.song(), 0, 1, 2, level, 1.0), "Change block");
    CHECK(valueOf(doc, 2, core::MixBlockParameter::level(1)) == Approx(12.0));
    doc.execute(core::setRigBlockMacro(doc.song(), 0, 1, 2, level, 0.0));
    CHECK(valueOf(doc, 2, core::MixBlockParameter::level(1)) == Approx(-60.0));
    CHECK(core::setRigBlockMacro(doc.song(), 0, 1, 2, level, 0.0) == nullptr);

    const std::size_t first = core::findMacro(effectOf(doc, 1), "first").value();
    runAsOneStep(doc, core::setRigBlockMacro(doc.song(), 0, 1, 1, first, 0.5), "Change block");
    CHECK(valueOf(doc, 1, core::OctaverParameter::kFirstLevel) == Approx(50.0));

    // The gate's threshold does not apply while the gate listens to notes.
    const auto threshold = core::effectMacros(EffectKind::Gate).begin();
    CHECK(core::setRigBlockMacro(doc.song(), 0, 1, 3, 0, 0.5) == nullptr);
    CHECK(threshold->name == "threshold");
    CHECK_THROWS_AS(core::setRigBlockMacro(doc.song(), 0, 1, 3, 9, 0.5), std::out_of_range);
}

TEST_CASE("rig block values: a preset of a block's kind is one step", "[core][rig]") {
    Document doc = documentWith({blockOf(1, EffectKind::Amp), blockOf(2, EffectKind::Cabinet)});
    const auto presets = core::effectPresets(EffectKind::Amp);
    REQUIRE_FALSE(presets.empty());
    runAsOneStep(doc, core::setRigBlockPreset(doc.song(), 0, 1, 1, 0), "Apply preset");
    for (const ParameterValue& value : presets[0].values) {
        CHECK(valueOf(doc, 1, value.parameter) == Approx(value.value));
    }
    CHECK(core::setRigBlockPreset(doc.song(), 0, 1, 1, 0) == nullptr);
    CHECK_THROWS_AS(core::setRigBlockPreset(doc.song(), 0, 1, 1, presets.size()),
                    std::out_of_range);
    CHECK_THROWS_AS(core::setRigBlockPreset(doc.song(), 0, 1, 2, 0), std::out_of_range);
}

TEST_CASE("rig block values: an amp is the circuit chosen until its voicing is another's",
          "[core][rig]") {
    Document doc = documentWith({blockOf(1, EffectKind::Amp), blockOf(2, EffectKind::Cabinet)});
    const auto circuit = [&doc](std::size_t block) {
        return doc.song().track(0).rigs().front().blocks[block].circuit;
    };
    const auto place = [](std::string_view name) {
        return *core::findPreset(EffectKind::Amp, name);
    };
    const auto set = [&doc](std::size_t parameter, double value) {
        doc.execute(core::setRigBlockParameter(doc.song(), 0, 1, 1, parameter, value));
    };
    // One that comes with none is what it is nearest to; no other kind has one.
    CHECK(circuit(0) == place("edge"));
    CHECK_FALSE(circuit(1).has_value());

    // Set to the very values of another of its voicing, it stays.
    for (const ParameterValue& value : core::effectPresets(EffectKind::Amp)[place("roar")].values) {
        if (const auto step =
                core::setRigBlockParameter(doc.song(), 0, 1, 1, value.parameter, value.value)) {
            doc.execute(
                core::setRigBlockParameter(doc.song(), 0, 1, 1, value.parameter, value.value));
        }
    }
    CHECK(circuit(0) == place("edge"));
    // The preset itself is one, though no value moves.
    runAsOneStep(doc, core::setRigBlockPreset(doc.song(), 0, 1, 1, place("roar")), "Apply preset");
    CHECK(circuit(0) == place("roar"));
    set(core::AmpParameter::kMiddle, 31.0);
    CHECK(circuit(0) == place("roar"));
    set(core::AmpParameter::kVoicing, static_cast<double>(core::AmpVoicing::Clean));
    CHECK(circuit(0) == place("sparkle"));
    doc.undo();
    CHECK(circuit(0) == place("roar"));
    CHECK(core::setRigBlockCircuit(doc.song(), 0, 1, 2, 0) == nullptr);
    CHECK_THROWS_AS(core::setRigBlockCircuit(doc.song(), 0, 1, 1, 99), std::out_of_range);
}

TEST_CASE("rig block values: a block put back to its defaults keeps what is not a value",
          "[core][rig]") {
    Document doc = documentWith({blockOf(1, EffectKind::Cabinet), blockOf(2, EffectKind::Cabinet)});
    CHECK(core::resetRigBlock(doc.song(), 0, 1, 1) == nullptr); // at its defaults already

    doc.execute(
        core::setRigBlockParameter(doc.song(), 0, 1, 1, core::CabinetParameter::kBlend, 30.0));
    doc.execute(
        core::setRigBlockParameter(doc.song(), 0, 1, 1, core::CabinetParameter::kLevel, 6.0));
    doc.execute(core::bypassRigBlock(doc.song(), 0, 1, 1, true));
    doc.execute(core::placeRigBlock(doc.song(), 0, 1, 1, core::BoardCell{.x = 2, .y = 3}));

    // One parameter, then the rest.
    const std::vector<std::size_t> blend{core::CabinetParameter::kBlend};
    runAsOneStep(doc, core::resetRigBlock(doc.song(), 0, 1, 1, blend), "Reset block");
    CHECK(valueOf(doc, 1, core::CabinetParameter::kBlend) == Approx(50.0));
    CHECK(valueOf(doc, 1, core::CabinetParameter::kLevel) == Approx(6.0));
    runAsOneStep(doc, core::resetRigBlock(doc.song(), 0, 1, 1), "Reset block");
    CHECK(valueOf(doc, 1, core::CabinetParameter::kLevel) == Approx(0.0));
    // Its switch, its place and its identifier stay.
    CHECK(effectOf(doc, 1).bypassed);
    CHECK(rigOf(doc).find(1)->at == core::BoardCell{.x = 2, .y = 3});
    CHECK(rigOf(doc).find(1)->id == 1);
    // The other block is as it was.
    CHECK(effectOf(doc, 2) == Effect::of(EffectKind::Cabinet));
    const std::vector<std::size_t> none{9};
    CHECK_THROWS_AS(core::resetRigBlock(doc.song(), 0, 1, 1, none), std::out_of_range);
}

TEST_CASE("rig block values: a block's kind changed in place", "[core][rig]") {
    Document doc = documentWith({blockOf(1, EffectKind::Utility),
                                 blockOf(2, EffectKind::Amp, {RigCable::ofBlock(1)}),
                                 blockOf(3, EffectKind::Cabinet)});
    // What names block 2: a macro's target, a snapshot's value and switch, a
    // followed lane and a change during the song.
    doc.execute(core::setRigMacro(doc.song(), 0, 1, 0, "Gain", 0.0));
    doc.execute(
        core::assignRigMacro(doc.song(), 0, 1, 0, 2, core::AmpParameter::kGain, 0.0, 100.0));
    doc.execute(
        core::assignRigMacro(doc.song(), 0, 1, 0, 1, core::UtilityParameter::kGain, -12.0, 0.0));
    doc.execute(core::storeRigSnapshot(doc.song(), 0, 1, 0, "Lead"));
    doc.execute(core::setRigSnapshotValue(doc.song(), 0, 1, 0, 2, core::AmpParameter::kBass, 80.0));
    doc.execute(core::setRigSnapshotSwitch(doc.song(), 0, 1, 0, 2, true));
    doc.execute(core::bypassRigBlock(doc.song(), 0, 1, 2, true));
    doc.execute(core::placeRigBlock(doc.song(), 0, 1, 2, core::BoardCell{.x = 1, .y = 1}));
    doc.execute(core::setRigBlockParameter(doc.song(), 0, 1, 2, core::AmpParameter::kTreble, 10.0));

    const RigBlock was = *rigOf(doc).find(2);
    runAsOneStep(doc, core::changeRigBlockKind(doc.song(), 0, 1, 2, EffectKind::Capture),
                 "Change block kind");
    const Rig& rig = rigOf(doc);
    const RigBlock& changed = *rig.find(2);
    CHECK(changed.effect.kind == EffectKind::Capture);
    // The values are those of a capture at its defaults, its switch, its
    // identifier, its place and its cable are the block's.
    CHECK(changed.effect.values == Effect::of(EffectKind::Capture).values);
    CHECK(changed.effect.bypassed);
    CHECK(changed.effect.id == was.effect.id);
    CHECK(changed.at == core::BoardCell{.x = 1, .y = 1});
    CHECK(core::cablesInto(rig, 1) == std::vector{RigCable::ofBlock(1)});
    CHECK(changed.follows.empty());
    CHECK(changed.files.empty());
    // What named an amp's parameters is gone; the other block's target stays,
    // and the snapshot's switch, which does not depend on the kind.
    REQUIRE(rig.macros.size() == 1);
    REQUIRE(rig.macros[0].targets.size() == 1);
    CHECK(rig.macros[0].targets[0].block == 1);
    REQUIRE(rig.snapshots.size() == 1);
    CHECK(rig.snapshots[0].values.empty());
    CHECK(rig.snapshots[0].switches.size() == 1);

    // The same kind changes nothing.
    CHECK(core::changeRigBlockKind(doc.song(), 0, 1, 2, EffectKind::Capture) == nullptr);
    CHECK_THROWS_AS(core::changeRigBlockKind(doc.song(), 0, 1, 9, EffectKind::Amp),
                    std::out_of_range);

    // With the file the new kind plays, in the same step.
    const auto cabinet = core::builtinCabinetAsset(0);
    runAsOneStep(doc, core::changeRigBlockKind(doc.song(), 0, 1, 2, EffectKind::Cabinet, cabinet),
                 "Change block kind");
    CHECK(rigOf(doc).find(2)->files == std::vector<core::AssetRef>{cabinet});
    CHECK_THROWS_AS(core::changeRigBlockKind(doc.song(), 0, 1, 2, EffectKind::Capture, cabinet),
                    std::invalid_argument);
}

TEST_CASE("rig block values: a kind no snapshot switches loses its switches", "[core][rig]") {
    Document doc = documentWith({blockOf(1, EffectKind::Saturation),
                                 blockOf(2, EffectKind::Utility, {RigCable::ofBlock(1)})});
    doc.execute(core::storeRigSnapshot(doc.song(), 0, 1, 0, "Lead"));
    doc.execute(core::setRigSnapshotSwitch(doc.song(), 0, 1, 0, 1, true));
    doc.execute(core::setRigSnapshotSwitch(doc.song(), 0, 1, 0, 2, true));
    for (const EffectKind kind : {EffectKind::Octaver, EffectKind::Whammy, EffectKind::Split}) {
        runAsOneStep(doc, core::changeRigBlockKind(doc.song(), 0, 1, 1, kind), "Change block kind");
        // The other block's switch stays.
        REQUIRE(rigOf(doc).snapshots.size() == 1);
        REQUIRE(rigOf(doc).snapshots[0].switches.size() == 1);
        CHECK(rigOf(doc).snapshots[0].switches[0].block == 2);
        doc.undo();
    }
}

TEST_CASE("rig block values: a kind that would break the rig is refused", "[core][rig]") {
    // A split whose second output feeds the mix: a block with one output
    // cannot take its place.
    Document doc = documentWith(
        {blockOf(1, EffectKind::Split), blockOf(2, EffectKind::Utility, {RigCable::ofBlock(1)}),
         blockOf(3, EffectKind::Mix,
                 {RigCable::ofBlock(2), RigCable{.from = 1, .fromPort = 1, .toPort = 1}})});
    refused(
        doc, [&] { (void)core::changeRigBlockKind(doc.song(), 0, 1, 1, EffectKind::Amp); },
        "has 1 output");
    // An octaver is made at the rig's input, so it cannot stand after a block.
    refused(
        doc, [&] { (void)core::changeRigBlockKind(doc.song(), 0, 1, 2, EffectKind::Octaver); },
        "stands at the rig's input");
}

TEST_CASE("rig block values: a snapshot's value given to the whole rig", "[core][rig]") {
    Document doc = documentWith({blockOf(1, EffectKind::Utility)});
    doc.execute(core::storeRigSnapshot(doc.song(), 0, 1, 0, "Lead"));
    doc.execute(core::storeRigSnapshot(doc.song(), 0, 1, 1, "Rhythm"));
    doc.execute(
        core::setRigSnapshotValue(doc.song(), 0, 1, 0, 1, core::UtilityParameter::kGain, -6.0));
    doc.execute(
        core::setRigSnapshotValue(doc.song(), 0, 1, 1, 1, core::UtilityParameter::kGain, 3.0));

    runAsOneStep(
        doc, core::giveRigSnapshotValueToRig(doc.song(), 0, 1, 0, 1, core::UtilityParameter::kGain),
        "Give to the whole rig");
    // The rig has the value; the snapshot no longer holds its own, and the
    // other snapshot keeps its own.
    CHECK(valueOf(doc, 1, core::UtilityParameter::kGain) == Approx(-6.0));
    CHECK(rigOf(doc).snapshot(0)->values.empty());
    REQUIRE(rigOf(doc).snapshot(1)->values.size() == 1);
    CHECK(rigOf(doc).snapshot(1)->values[0].value == Approx(3.0));
    // A snapshot with no value of it has nothing to give.
    CHECK(core::giveRigSnapshotValueToRig(doc.song(), 0, 1, 0, 1, core::UtilityParameter::kGain) ==
          nullptr);
    CHECK_THROWS_AS(
        core::giveRigSnapshotValueToRig(doc.song(), 0, 1, 5, 1, core::UtilityParameter::kGain),
        std::out_of_range);
    CHECK_THROWS_AS(
        core::giveRigSnapshotValueToRig(doc.song(), 0, 1, 0, 9, core::UtilityParameter::kGain),
        std::out_of_range);
}

TEST_CASE("rig block values: several values go into a snapshot as one step", "[core][rig]") {
    Document doc = documentWith({blockOf(1, EffectKind::Utility)});
    doc.execute(core::storeRigSnapshot(doc.song(), 0, 1, 0, "Lead"));
    const std::vector<ParameterValue> turned{
        {.parameter = core::UtilityParameter::kGain, .value = -6.0},
        {.parameter = core::UtilityParameter::kWidth, .value = 150.0}};
    runAsOneStep(doc, core::setRigSnapshotValues(doc.song(), 0, 1, 0, 1, turned),
                 "Change snapshot");
    // The snapshot holds both, the rig is as it was.
    CHECK(rigOf(doc).snapshot(0)->values.size() == 2);
    CHECK(valueOf(doc, 1, core::UtilityParameter::kGain) == Approx(0.0));
    // Turned again to the rig's own value, the snapshot holds none of it, as
    // it holds only what differs.
    const std::vector<ParameterValue> back{
        {.parameter = core::UtilityParameter::kGain, .value = 0.0}};
    runAsOneStep(doc, core::setRigSnapshotValues(doc.song(), 0, 1, 0, 1, back), "Change snapshot");
    REQUIRE(rigOf(doc).snapshot(0)->values.size() == 1);
    CHECK(rigOf(doc).snapshot(0)->values[0].parameter == core::UtilityParameter::kWidth);
    // Nothing to change: no step. An out-of-range value is held to its range.
    CHECK(core::setRigSnapshotValues(doc.song(), 0, 1, 0, 1, back) == nullptr);
    const std::vector<ParameterValue> loud{
        {.parameter = core::UtilityParameter::kGain, .value = 99.0}};
    doc.execute(core::setRigSnapshotValues(doc.song(), 0, 1, 0, 1, loud));
    CHECK(rigOf(doc).snapshot(0)->values.size() == 2);
    for (const core::SnapshotValue& held : rigOf(doc).snapshot(0)->values) {
        if (held.parameter == core::UtilityParameter::kGain) {
            CHECK(held.value == Approx(24.0));
        }
    }
    CHECK_THROWS_AS(core::setRigSnapshotValues(doc.song(), 0, 1, 3, 1, back), std::out_of_range);
    CHECK_THROWS_AS(core::setRigSnapshotValues(doc.song(), 0, 1, 0, 9, back), std::out_of_range);
    const std::vector<ParameterValue> nowhere{{.parameter = 99, .value = 1.0}};
    CHECK_THROWS_AS(core::setRigSnapshotValues(doc.song(), 0, 1, 0, 1, nowhere), std::out_of_range);
}

TEST_CASE("rig block values: what a snapshot cannot hold is written to the rig", "[core][rig]") {
    // A whammy pedal's level is the layer's: a snapshot holds its position only.
    Document doc = documentWith({blockOf(1, EffectKind::Whammy)});
    doc.execute(core::storeRigSnapshot(doc.song(), 0, 1, 0, "Lead"));
    REQUIRE_FALSE(core::rigParameterMoves(EffectKind::Whammy, core::WhammyParameter::kLevel));
    const std::vector<ParameterValue> level{
        {.parameter = core::WhammyParameter::kLevel, .value = 40.0}};
    runAsOneStep(doc, core::setRigSnapshotValues(doc.song(), 0, 1, 0, 1, level), "Change snapshot");
    CHECK(valueOf(doc, 1, core::WhammyParameter::kLevel) == Approx(40.0));
    CHECK(rigOf(doc).snapshot(0)->values.empty());
}

TEST_CASE("rig block values: a parameter a macro drives is not a snapshot's", "[core][rig]") {
    Document doc = documentWith({blockOf(1, EffectKind::Utility)});
    doc.execute(core::storeRigSnapshot(doc.song(), 0, 1, 0, "Lead"));
    doc.execute(core::setRigMacro(doc.song(), 0, 1, 0, "Level", 0.5));
    doc.execute(
        core::assignRigMacro(doc.song(), 0, 1, 0, 1, core::UtilityParameter::kGain, -12.0, 0.0));
    const std::vector<ParameterValue> driven{
        {.parameter = core::UtilityParameter::kGain, .value = -3.0}};
    refused(
        doc, [&] { (void)core::setRigSnapshotValues(doc.song(), 0, 1, 0, 1, driven); },
        "turn the macro");
}

TEST_CASE("rig block values: a snapshot stored over holds nothing of its own", "[core][rig]") {
    Document doc = documentWith({blockOf(1, EffectKind::Utility)});
    doc.execute(core::setRigMacro(doc.song(), 0, 1, 0, "Level", 0.5));
    doc.execute(core::storeRigSnapshot(doc.song(), 0, 1, 0, "Lead"));
    // Nothing of its own yet: nothing to do.
    CHECK(core::resetRigSnapshot(doc.song(), 0, 1, 0) == nullptr);
    doc.execute(
        core::setRigSnapshotValue(doc.song(), 0, 1, 0, 1, core::UtilityParameter::kGain, -6.0));
    doc.execute(core::setRigSnapshotMacro(doc.song(), 0, 1, 0, 0, 0.9));
    doc.execute(core::setRigSnapshotSwitch(doc.song(), 0, 1, 0, 1, true));
    // A change that plays it goes on playing it.
    doc.execute(core::changeRig(doc.song(), 0, 0, core::Fraction(0), 1, std::uint8_t{0}));
    runAsOneStep(doc, core::resetRigSnapshot(doc.song(), 0, 1, 0), "Store snapshot");
    const core::RigSnapshot* snapshot = rigOf(doc).snapshot(0);
    REQUIRE(snapshot != nullptr);
    CHECK(snapshot->name == "Lead");
    CHECK(snapshot->values.empty());
    CHECK(snapshot->macros.empty());
    CHECK(snapshot->switches.empty());
    REQUIRE(doc.song().track(0).rigChanges().size() == 1);
    CHECK(doc.song().track(0).rigChanges()[0].snapshot == std::optional<std::uint8_t>(0));
    CHECK_THROWS_AS(core::resetRigSnapshot(doc.song(), 0, 1, 4), std::out_of_range);
}
