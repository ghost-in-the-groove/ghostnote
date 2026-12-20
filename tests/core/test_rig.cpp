// SPDX-License-Identifier: AGPL-3.0-or-later
// The guitar rig in the model (ADR-0410): rigs and blocks by identifier,
// cables that only go forward, every block reaching the output, at most four
// paths side by side, and the edits of a track's rigs, each one undo step.
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/document.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/well_formed.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace core = ghostnote::core;
using Catch::Matchers::ContainsSubstring;
using core::Document;
using core::Effect;
using core::EffectKind;
using core::Rig;
using core::RigBlock;
using core::RigCable;
using core::Song;

namespace {

Song oneGuitar() {
    Song song;
    song.addTrack(core::Track::fromPreset(*core::findInstrumentPreset("electric-guitar")));
    song.appendMeasures(1);
    return song;
}

RigBlock block(core::RigBlockId id, std::vector<RigCable> from = {}) {
    return RigBlock{.id = id, .effect = Effect::of(EffectKind::Utility), .from = std::move(from)};
}

// A rig of the blocks given, named "Rig", its next identifier above theirs.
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

// The identifiers of `rig`'s blocks, in order.
std::vector<core::RigBlockId> ids(const Rig& rig) {
    std::vector<core::RigBlockId> out;
    for (const RigBlock& b : rig.blocks) {
        out.push_back(b.id);
    }
    return out;
}

const Rig& firstRig(const Document& doc) {
    return doc.song().track(0).rigs().front();
}

} // namespace

TEST_CASE("rig: a song without rigs holds one empty vector a track", "[core][rig]") {
    const Song song = oneGuitar();
    CHECK(song.track(0).rigs().empty());
    CHECK(song.track(0).rigs().capacity() == 0);
    // A rig's bytes are counted with the track's (ADR-0121).
    Song with = song;
    with.setRigs(0, {rigOf({block(1), block(2)})});
    CHECK(core::approximateBytes(with.track(0)) >
          core::approximateBytes(song.track(0)) + (2 * sizeof(RigBlock)));
}

TEST_CASE("rig: the list is the running order", "[core][rig]") {
    // In a row: no cable written, each block takes the one before it.
    const Rig row = rigOf({block(1), block(2), block(3)});
    CHECK(refusal(row).empty());
    CHECK(core::cablesInto(row, 0) == std::vector{RigCable::ofInput()});
    CHECK(core::cablesInto(row, 2) == std::vector{RigCable::ofBlock(2)});
    CHECK(core::rigPaths(row) == 1);
    CHECK(core::rigPaths(rigOf({})) == 0);

    // Two paths side by side, summed into the last block.
    const Rig parallel = rigOf({block(1), block(2, {RigCable::ofInput()}),
                                block(3, {RigCable::ofBlock(1), RigCable::ofBlock(2)})});
    CHECK(refusal(parallel).empty());
    CHECK(core::rigPaths(parallel) == 2);

    // A cable only goes forward.
    CHECK_THAT(
        refusal(rigOf({block(1, {RigCable::ofBlock(2)}), block(2)})),
        ContainsSubstring("a cable into block 1 comes from block 2, which is not before it"));
    CHECK_THAT(refusal(rigOf({block(1, {RigCable::ofBlock(1)})})),
               ContainsSubstring("not before it"));
    CHECK_THAT(refusal(rigOf({block(1), block(2, {RigCable::ofBlock(9)})})),
               ContainsSubstring("not before it"));
    // Every block reaches the output, the last block's.
    CHECK_THAT(refusal(rigOf({block(1), block(2), block(3, {RigCable::ofBlock(1)})})),
               ContainsSubstring("block 2 reaches no output"));
    // A cable written twice; a port a block does not have.
    CHECK_THAT(refusal(rigOf({block(1), block(2, {RigCable::ofBlock(1), RigCable::ofBlock(1)})})),
               ContainsSubstring("two cables from block 1 into block 2"));
    RigCable second = RigCable::ofInput();
    second.toPort = 1;
    CHECK_THAT(refusal(rigOf({block(1, {second})})),
               ContainsSubstring("a utility has 1 input, not a port 1"));
    RigCable fromSecond = RigCable::ofBlock(1);
    fromSecond.fromPort = 1;
    CHECK_THAT(refusal(rigOf({block(1), block(2, {fromSecond})})),
               ContainsSubstring("block 1 has 1 output, not a port 1"));

    // A split has two outputs and a mix four inputs (ADR-0410, section 2).
    CHECK(core::blockOutputs(EffectKind::Split) == 2);
    CHECK(core::blockInputs(EffectKind::Split) == 1);
    CHECK(core::blockInputs(EffectKind::Mix) == 4);
    CHECK(core::blockOutputs(EffectKind::Mix) == 1);
    CHECK(core::blockInputs(EffectKind::Utility) == 1);
    const auto of = [](core::RigBlockId id, EffectKind kind, std::vector<RigCable> from = {}) {
        RigBlock made = block(id, std::move(from));
        made.effect = Effect::of(kind);
        return made;
    };
    const auto port = [](core::RigBlockId from, std::uint8_t out, std::uint8_t into) {
        RigCable cable = RigCable::ofBlock(from);
        cable.fromPort = out;
        cable.toPort = into;
        return cable;
    };
    // A split's two outputs, each through a block, into a mix's two inputs.
    const Rig paths = rigOf({of(1, EffectKind::Split), block(2), block(3, {port(1, 1, 0)}),
                             of(4, EffectKind::Mix, {port(2, 0, 0), port(3, 0, 1)})});
    CHECK(refusal(paths).empty());
    CHECK(core::rigPaths(paths) == 2);
    CHECK_FALSE(core::inARow(paths));
    CHECK_THAT(refusal(rigOf({of(1, EffectKind::Split), block(2, {port(1, 2, 0)})})),
               ContainsSubstring("block 1 has 2 outputs, not a port 2"));
    CHECK_THAT(refusal(rigOf({block(1), of(2, EffectKind::Mix, {port(1, 0, 4)})})),
               ContainsSubstring("a mix has 4 inputs, not a port 4"));

    // At most four paths side by side.
    std::vector<RigBlock> five;
    std::vector<RigCable> all;
    for (core::RigBlockId id = 1; id <= 5; ++id) {
        five.push_back(block(id, {RigCable::ofInput()}));
        all.push_back(RigCable::ofBlock(id));
    }
    std::vector<RigBlock> four(five.begin(), five.begin() + 4);
    four.push_back(block(6, std::vector(all.begin(), all.begin() + 4)));
    CHECK(refusal(rigOf(four)).empty());
    five.push_back(block(6, all));
    CHECK_THAT(refusal(rigOf(five)), ContainsSubstring("runs 5 paths side by side, at most 4"));
}

TEST_CASE("rig: identifiers, names, sizes and values are checked", "[core][rig]") {
    CHECK_THAT(refusal(Rig{.id = 0, .name = "A"}), ContainsSubstring("identifier is from 1"));
    CHECK_THAT(refusal(Rig{.id = 1, .name = ""}), ContainsSubstring("rig 1 has no name"));
    CHECK_THAT(refusal(rigOf({block(1), block(1)})), ContainsSubstring("two blocks 1 in rig 1"));
    Rig stale = rigOf({block(4)});
    stale.nextBlock = 4;
    CHECK_THAT(refusal(stale), ContainsSubstring("below the next one, 4"));

    std::vector<RigBlock> many;
    for (core::RigBlockId id = 1; id <= core::kMaxRigBlocks + 1; ++id) {
        many.push_back(block(id));
    }
    CHECK_THAT(refusal(rigOf(many)), ContainsSubstring("a rig holds at most 24 blocks"));

    Rig loud = rigOf({block(1)});
    loud.blocks[0].effect.values[core::UtilityParameter::kGain] = 40.0;
    CHECK_THAT(refusal(loud), ContainsSubstring("utility's gain must be from -48 to 24"));
    Rig changing = rigOf({block(1)});
    // A parameter its kind lacks cannot change (ADR-0434 lets the others).
    changing.blocks[0].effect.changes.push_back({.measure = 0, .parameter = 99, .value = -6.0});
    CHECK_THAT(refusal(changing), ContainsSubstring("has no parameter 99"));
    Rig far = rigOf({block(1)});
    far.blocks[0].at = core::BoardCell{.x = 1001, .y = 0};
    CHECK_THAT(refusal(far), ContainsSubstring("a place on the board"));

    Song song = oneGuitar();
    std::vector<Rig> nine(core::kMaxRigs + 1, rigOf({}));
    for (std::size_t r = 0; r < nine.size(); ++r) {
        nine[r].id = static_cast<core::RigId>(r + 1);
    }
    CHECK_THROWS_WITH(song.setRigs(0, nine), ContainsSubstring("at most 8 rigs"));
    CHECK_THROWS_WITH(song.setRigs(0, {rigOf({}), rigOf({})}),
                      ContainsSubstring("two rigs 1 on one track"));
    CHECK_THROWS_AS(song.setRigs(1, {}), std::out_of_range);
    CHECK(song.track(0).rigs().empty());

    // What the readers hold a song to (ADR-0399).
    CHECK_FALSE(core::malformation(song).has_value());
    song.setRigs(0, {rigOf({block(1)})});
    CHECK_FALSE(core::malformation(song).has_value());
}

TEST_CASE("rig: a block taken out joins the cables through it", "[core][rig]") {
    // In a row, the row closes up.
    Rig row = rigOf({block(1), block(2), block(3)});
    core::takeOutRigBlock(row, 1);
    CHECK(ids(row) == std::vector<core::RigBlockId>{1, 3});
    CHECK(row.blocks[1].from.empty());

    // A block fed by two paths: what fed it now feeds the blocks it fed.
    Rig split = rigOf({block(1), block(2, {RigCable::ofInput()}),
                       block(3, {RigCable::ofBlock(1), RigCable::ofBlock(2)}), block(4)});
    core::takeOutRigBlock(split, 2);
    REQUIRE(ids(split) == std::vector<core::RigBlockId>{1, 2, 4});
    CHECK(split.blocks[2].from == std::vector{RigCable::ofBlock(1), RigCable::ofBlock(2)});
    CHECK(refusal(split).empty());

    // The first block out: the next takes the rig's input, written as none.
    Rig first = rigOf({block(1), block(2)});
    core::takeOutRigBlock(first, 0);
    CHECK(first.blocks[0].from.empty());
}

TEST_CASE("rig: a block can be made from values of its own, in the same step", "[core][rig]") {
    Document doc(oneGuitar());
    doc.execute(core::addRig(doc.song(), 0, "Clean"));
    std::vector<double> start = Effect::of(EffectKind::Compressor).values;
    start[core::CompressorParameter::kThreshold] = -33.0;
    start[core::CompressorParameter::kAttack] = 1e9; // held in range, as a knob's value is
    auto made =
        core::addRigBlock(doc.song(), 0, 1, EffectKind::Compressor, std::nullopt, nullptr, start);
    REQUIRE(made != nullptr);
    CHECK(made->name() == "Add block");
    doc.execute(std::move(made));
    const core::Effect& effect = firstRig(doc).blocks.front().effect;
    CHECK(effect.values[core::CompressorParameter::kThreshold] == -33.0);
    CHECK(effect.values[core::CompressorParameter::kAttack] ==
          core::effectParameters(EffectKind::Compressor)[core::CompressorParameter::kAttack].max);
    doc.undo();
    CHECK(firstRig(doc).blocks.empty());
    // Not another kind's number of values.
    const std::vector<double> few{1.0};
    CHECK_THROWS_AS(
        core::addRigBlock(doc.song(), 0, 1, EffectKind::Compressor, std::nullopt, nullptr, few),
        std::invalid_argument);
}

TEST_CASE("rig: each edit of a track's rigs is one undo step that says what it did",
          "[core][rig]") {
    Document doc(oneGuitar());
    auto added = core::addRig(doc.song(), 0, "Clean");
    REQUIRE(added != nullptr);
    CHECK(added->name() == "Add rig");
    CHECK_FALSE(added->changes().notation);
    CHECK(added->changes().sound);
    CHECK(added->heldBytes() > 0);
    doc.execute(std::move(added));
    REQUIRE(doc.song().track(0).rigs().size() == 1);
    CHECK(firstRig(doc).id == 1);
    CHECK(firstRig(doc).name == "Clean");

    doc.execute(core::addRigBlock(doc.song(), 0, 1, EffectKind::Compressor));
    doc.execute(core::addRigBlock(doc.song(), 0, 1, EffectKind::Equalizer));
    // In front of block 1: it takes the rig's input, block 1 takes it.
    auto before = core::addRigBlock(doc.song(), 0, 1, EffectKind::Utility, 1);
    REQUIRE(before != nullptr);
    CHECK(before->name() == "Add block");
    doc.execute(std::move(before));
    CHECK(ids(firstRig(doc)) == std::vector<core::RigBlockId>{3, 1, 2});
    CHECK(firstRig(doc).nextBlock == 4);

    // Values and the bypass, by identifier.
    auto set = core::setRigBlockParameter(doc.song(), 0, 1, 3, core::UtilityParameter::kGain, -6.0);
    REQUIRE(set != nullptr);
    CHECK(set->name() == "Change block");
    doc.execute(std::move(set));
    CHECK(core::setRigBlockParameter(doc.song(), 0, 1, 3, core::UtilityParameter::kGain, -6.0) ==
          nullptr);
    CHECK_THROWS_AS(core::setRigBlockParameter(doc.song(), 0, 1, 3, 99, 0.0), std::out_of_range);
    CHECK_THROWS_WITH(
        core::setRigBlockParameter(doc.song(), 0, 1, 3, core::UtilityParameter::kGain, 99.0),
        ContainsSubstring("utility's gain must be from -48 to 24"));
    auto bypassed = core::bypassRigBlock(doc.song(), 0, 1, 2, true);
    REQUIRE(bypassed != nullptr);
    CHECK(bypassed->name() == "Bypass block");
    doc.execute(std::move(bypassed));
    CHECK(core::bypassRigBlock(doc.song(), 0, 1, 2, true) == nullptr);
    CHECK(core::bypassRigBlock(doc.song(), 0, 1, 2, false)->name() == "Turn block on");

    // A cable from the rig's input into the eq, beside the compressor: two
    // paths summed.
    auto cable = core::addRigCable(doc.song(), 0, 1, 2, RigCable::ofInput());
    REQUIRE(cable != nullptr);
    CHECK(cable->name() == "Add cable");
    doc.execute(std::move(cable));
    CHECK(firstRig(doc).blocks[2].from == std::vector{RigCable::ofBlock(1), RigCable::ofInput()});
    CHECK(core::rigPaths(firstRig(doc)) == 2);
    CHECK(core::addRigCable(doc.song(), 0, 1, 2, RigCable::ofInput()) == nullptr);
    // Backwards, refused.
    CHECK_THROWS_WITH(core::addRigCable(doc.song(), 0, 1, 3, RigCable::ofBlock(2)),
                      ContainsSubstring("not before it"));
    CHECK_THROWS_AS(core::addRigCable(doc.song(), 0, 1, 3, RigCable::ofBlock(9)),
                    std::out_of_range);
    // The cable from the block before taken away: the compressor reaches no
    // output; the input's taken away, the row again, written as none.
    CHECK_THROWS_WITH(core::removeRigCable(doc.song(), 0, 1, 2, RigCable::ofBlock(1)),
                      ContainsSubstring("block 1 reaches no output"));
    auto unplugged = core::removeRigCable(doc.song(), 0, 1, 2, RigCable::ofInput());
    REQUIRE(unplugged != nullptr);
    CHECK(unplugged->name() == "Remove cable");
    doc.execute(std::move(unplugged));
    CHECK(firstRig(doc).blocks[2].from.empty());
    CHECK_THROWS_WITH(core::removeRigCable(doc.song(), 0, 1, 2, RigCable::ofBlock(1)),
                      ContainsSubstring("takes nothing else"));
    CHECK_THROWS_WITH(core::removeRigCable(doc.song(), 0, 1, 2, RigCable::ofInput()),
                      ContainsSubstring("block 2 takes no cable from the rig's input"));

    // Moved: last, then in front of block 3.
    auto moved = core::moveRigBlock(doc.song(), 0, 1, 3, std::nullopt);
    REQUIRE(moved != nullptr);
    CHECK(moved->name() == "Move block");
    doc.execute(std::move(moved));
    CHECK(ids(firstRig(doc)) == std::vector<core::RigBlockId>{1, 2, 3});
    CHECK(core::moveRigBlock(doc.song(), 0, 1, 3, std::nullopt) == nullptr);
    CHECK(core::moveRigBlock(doc.song(), 0, 1, 2, 3) == nullptr);
    CHECK(core::moveRigBlock(doc.song(), 0, 1, 3, 3) == nullptr);
    doc.execute(core::moveRigBlock(doc.song(), 0, 1, 3, 1));
    CHECK(ids(firstRig(doc)) == std::vector<core::RigBlockId>{3, 1, 2});

    // Copied and renamed rigs; an identifier is never given twice.
    auto copied = core::copyRig(doc.song(), 0, 1, "Lead");
    REQUIRE(copied != nullptr);
    CHECK(copied->name() == "Copy rig");
    doc.execute(std::move(copied));
    REQUIRE(doc.song().track(0).rigs().size() == 2);
    CHECK(doc.song().track(0).rigs()[1].id == 2);
    CHECK(ids(doc.song().track(0).rigs()[1]) == std::vector<core::RigBlockId>{3, 1, 2});
    CHECK(core::renameRig(doc.song(), 0, 2, "Lead") == nullptr);
    auto renamed = core::renameRig(doc.song(), 0, 2, "Solo");
    REQUIRE(renamed != nullptr);
    CHECK(renamed->name() == "Rename rig");
    doc.execute(std::move(renamed));
    CHECK_THROWS_WITH(core::renameRig(doc.song(), 0, 2, ""), ContainsSubstring("has no name"));

    // The player's trim of the level into a rig, in dB, within 24 either way.
    CHECK(doc.song().track(0).rigs()[1].trim == 0.0);
    CHECK(core::trimRig(doc.song(), 0, 2, 0.0) == nullptr);
    auto trimmed = core::trimRig(doc.song(), 0, 2, -4.5);
    REQUIRE(trimmed != nullptr);
    CHECK(trimmed->name() == "Trim rig");
    doc.execute(std::move(trimmed));
    CHECK(doc.song().track(0).rigs()[1].trim == -4.5);
    CHECK(doc.song().track(0).rigs()[0].trim == 0.0);
    doc.undo();
    CHECK(doc.song().track(0).rigs()[1].trim == 0.0);
    CHECK_THROWS_WITH(core::trimRig(doc.song(), 0, 2, 24.5), ContainsSubstring("a trim is from"));
    CHECK_THROWS_WITH(core::trimRig(doc.song(), 0, 2, std::nan("")),
                      ContainsSubstring("a trim is from"));

    auto out = core::removeRigBlock(doc.song(), 0, 2, 2);
    REQUIRE(out != nullptr);
    CHECK(out->name() == "Remove block");
    doc.execute(std::move(out));
    doc.execute(core::addRigBlock(doc.song(), 0, 2, EffectKind::Delay));
    CHECK(ids(doc.song().track(0).rigs()[1]) == std::vector<core::RigBlockId>{3, 1, 4});

    auto gone = core::removeRig(doc.song(), 0, 1);
    REQUIRE(gone != nullptr);
    CHECK(gone->name() == "Remove rig");
    doc.execute(std::move(gone));
    CHECK(doc.song().track(0).rigs().front().id == 2);
    CHECK(core::addRig(doc.song(), 0, "Clean")->name() == "Add rig");

    CHECK_THROWS_AS(core::removeRig(doc.song(), 0, 1), std::out_of_range);
    CHECK_THROWS_AS(core::removeRigBlock(doc.song(), 0, 2, 2), std::out_of_range);
    CHECK_THROWS_AS(core::addRig(doc.song(), 3, "X"), std::out_of_range);

    // Undone one step at a time, back to a track with no rig.
    while (doc.canUndo()) {
        doc.undo();
    }
    CHECK(doc.song() == oneGuitar());
}

TEST_CASE("rig: a track holds at most eight rigs and a rig 24 blocks", "[core][rig]") {
    Song song = oneGuitar();
    for (int r = 0; r < 8; ++r) {
        core::addRig(song, 0, "Rig")->apply(song);
    }
    CHECK_THROWS_WITH(core::addRig(song, 0, "Rig"), ContainsSubstring("at most 8 rigs"));
    CHECK_THROWS_WITH(core::copyRig(song, 0, 1, "Rig"), ContainsSubstring("at most 8 rigs"));
    for (std::size_t b = 0; b < core::kMaxRigBlocks; ++b) {
        core::addRigBlock(song, 0, 1, EffectKind::Utility)->apply(song);
    }
    CHECK_THROWS_WITH(core::addRigBlock(song, 0, 1, EffectKind::Utility),
                      ContainsSubstring("at most 24 blocks"));
}

TEST_CASE("rig: a rig in a row takes the block before it alone", "[core][rig]") {
    CHECK(core::inARow(rigOf({})));
    CHECK(core::inARow(rigOf({block(1), block(2), block(3)})));
    // Written out, the same row.
    CHECK(core::inARow(rigOf({block(1, {RigCable::ofInput()}), block(2, {RigCable::ofBlock(1)}),
                              block(3, {RigCable::ofBlock(2)})})));
    // A block on the input beside the first, both into the last.
    const Rig paths = rigOf({block(1), block(2, {RigCable::ofInput()}),
                             block(3, {RigCable::ofBlock(1), RigCable::ofBlock(2)})});
    core::checkRig(paths);
    CHECK_FALSE(core::inARow(paths));
    CHECK(core::rigPaths(paths) == 2);
}
