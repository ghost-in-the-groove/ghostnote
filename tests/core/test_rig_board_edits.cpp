// SPDX-License-Identifier: AGPL-3.0-or-later
// What a board of a rig does with a gesture (ADR-0441): a block dropped on a
// cable, a cable's ends moved, a path put beside blocks, a block put at a cell.
// Each is one undo step, undone and redone to exactly the rig it was, and one
// that would break the graph is refused, naming why, and leaves the song as it
// was.
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/document.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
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
using core::RigBlockId;
using core::RigCable;
using core::Song;

namespace {

RigBlock blockOf(RigBlockId id, EffectKind kind = EffectKind::Utility,
                 std::vector<RigCable> from = {}) {
    return RigBlock{.id = id, .effect = Effect::of(kind), .from = std::move(from)};
}

RigCable cableFrom(RigBlockId block, std::uint8_t fromPort = 0, std::uint8_t toPort = 0) {
    return RigCable{.from = block, .fromPort = fromPort, .toPort = toPort};
}

// A song of one guitar whose first rig holds `blocks`, as written.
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

// Three blocks in a row.
Document aRow() {
    return documentWith({blockOf(1), blockOf(2), blockOf(3)});
}

// A split (1) whose first output goes through an overdrive (2) and whose
// second through an equaliser (3), met by a mix (4) and followed by a
// utility (5).
Document twoPaths() {
    return documentWith(
        {blockOf(1, EffectKind::Split), blockOf(2, EffectKind::Overdrive, {cableFrom(1)}),
         blockOf(3, EffectKind::Equalizer, {cableFrom(1, 1)}),
         blockOf(4, EffectKind::Mix, {cableFrom(2), cableFrom(3, 0, 1)}), blockOf(5)});
}

const Rig& rigOf(const Document& doc) {
    return doc.song().track(0).rigs().front();
}

std::vector<RigBlockId> idsOf(const Rig& rig) {
    std::vector<RigBlockId> ids;
    for (const RigBlock& block : rig.blocks) {
        ids.push_back(block.id);
    }
    return ids;
}

// Runs `command`, which is to be one undo step named `name`: undone it gives
// the rig back as it was, redone as it came out.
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

// `edit` is refused with a message holding `reason`, and the song is as it was.
void refused(const Document& doc, const std::function<void()>& edit, std::string_view reason) {
    const std::vector<Rig> before = doc.song().track(0).rigs();
    CAPTURE(reason);
    CHECK_THROWS_WITH(edit(), ContainsSubstring(std::string(reason)));
    CHECK(doc.song().track(0).rigs() == before);
}

// `edit` is refused with a RigRefused that carries `code`.
void refusedWith(const std::function<void()>& edit, core::RigRefusal code) {
    try {
        edit();
        FAIL("the edit was not refused");
    } catch (const core::RigRefused& refusal) {
        CHECK(refusal.why() == code);
    }
}

} // namespace

TEST_CASE("rig board: a block dropped on a cable goes into it", "[core][rig][board]") {
    Document row = aRow();
    // Into the cable from block 1 to block 2: the row grows by one, no cable
    // needs writing.
    runAsOneStep(
        row, core::insertRigBlockOnCable(row.song(), 0, 1, EffectKind::Compressor, 2, cableFrom(1)),
        "Add block");
    CHECK(idsOf(rigOf(row)) == std::vector<RigBlockId>{1, 4, 2, 3});
    CHECK(rigOf(row).blocks[1].effect.kind == EffectKind::Compressor);
    CHECK(core::inARow(rigOf(row)));
    CHECK(rigOf(row).nextBlock == 5);

    // Into the cable from the rig's input.
    Document first = aRow();
    runAsOneStep(first,
                 core::insertRigBlockOnCable(first.song(), 0, 1, EffectKind::Overdrive, 1,
                                             RigCable::ofInput()),
                 "Add block");
    CHECK(idsOf(rigOf(first)) == std::vector<RigBlockId>{4, 1, 2, 3});

    // Into one of two cables a mix takes, which keeps the input it enters.
    Document paths = twoPaths();
    runAsOneStep(
        paths,
        core::insertRigBlockOnCable(paths.song(), 0, 1, EffectKind::Reverb, 4, cableFrom(3, 0, 1)),
        "Add block");
    const Rig& rig = rigOf(paths);
    CHECK(idsOf(rig) == std::vector<RigBlockId>{1, 2, 3, 6, 4, 5});
    CHECK(rig.blocks[3].effect.kind == EffectKind::Reverb);
    CHECK(rig.blocks[3].from.empty()); // the equaliser before it, as none says
    CHECK(rig.blocks[4].from == std::vector{cableFrom(2), cableFrom(6, 0, 1)});
    CHECK(core::rigPaths(rig) == 2);

    // A cable the block does not take, a block it has not and a rig that is
    // full are refused.
    refused(
        row,
        [&] {
            (void)core::insertRigBlockOnCable(row.song(), 0, 1, EffectKind::Utility, 3,
                                              cableFrom(1));
        },
        "block 3 takes no cable from block 1");
    CHECK_THROWS_AS(
        core::insertRigBlockOnCable(row.song(), 0, 1, EffectKind::Utility, 9, RigCable::ofInput()),
        std::out_of_range);
}

TEST_CASE("rig board: a block put on a cable that does not fit is refused", "[core][rig][board]") {
    Document row = aRow();
    // An octaver is made from the notes and stands at the rig's input.
    refused(
        row,
        [&] {
            (void)core::insertRigBlockOnCable(row.song(), 0, 1, EffectKind::Octaver, 3,
                                              cableFrom(2));
        },
        "stands at the rig's input");
    // The rig holds 24 blocks.
    std::vector<RigBlock> full;
    for (RigBlockId id = 1; id <= core::kMaxRigBlocks; ++id) {
        full.push_back(blockOf(id));
    }
    Document crowded = documentWith(std::move(full));
    refused(
        crowded,
        [&] {
            (void)core::insertRigBlockOnCable(crowded.song(), 0, 1, EffectKind::Utility, 2,
                                              cableFrom(1));
        },
        "at most 24 blocks");
}

TEST_CASE("rig board: a block taken from the middle of a path joins the cables",
          "[core][rig][board]") {
    Document doc = twoPaths();
    runAsOneStep(doc, core::removeRigBlock(doc.song(), 0, 1, 3), "Remove block");
    const Rig& rig = rigOf(doc);
    CHECK(idsOf(rig) == std::vector<RigBlockId>{1, 2, 4, 5});
    // What the equaliser took, the split's second output, the mix takes now,
    // on the input it entered.
    CHECK(rig.blocks[2].from == std::vector{cableFrom(2), cableFrom(1, 1, 1)});
    CHECK(core::rigPaths(rig) == 2);
}

TEST_CASE("rig board: a path put beside blocks, and taken back by undo", "[core][rig][board]") {
    Document row = aRow();
    runAsOneStep(row, core::addRigPath(row.song(), 0, 1, 2, 2), "Add path");
    const Rig& rig = rigOf(row);
    // A split in front of block 2 and a mix behind it, block 3 taking the mix.
    CHECK(idsOf(rig) == std::vector<RigBlockId>{1, 4, 2, 5, 3});
    CHECK(rig.blocks[1].effect.kind == EffectKind::Split);
    CHECK(rig.blocks[3].effect.kind == EffectKind::Mix);
    CHECK(rig.blocks[1].from.empty());
    CHECK(rig.blocks[2].from.empty());
    CHECK(rig.blocks[3].from == std::vector{cableFrom(2), cableFrom(4, 1, 1)});
    CHECK(rig.blocks[4].from.empty());
    CHECK(core::rigPaths(rig) == 2);

    // Beside the whole rig, the split takes the rig's input.
    Document whole = aRow();
    runAsOneStep(whole, core::addRigPath(whole.song(), 0, 1, 1, 3), "Add path");
    CHECK(idsOf(rigOf(whole)) == std::vector<RigBlockId>{4, 1, 2, 3, 5});
    CHECK(rigOf(whole).blocks[0].from.empty());
    CHECK(rigOf(whole).blocks[4].from == std::vector{cableFrom(3), cableFrom(4, 1, 1)});

    // A block dropped on the new, empty path: the cable from the split's
    // second output into the mix.
    Document made = aRow();
    const Rig original = rigOf(made);
    made.execute(core::addRigPath(made.song(), 0, 1, 2, 2));
    runAsOneStep(
        made,
        core::insertRigBlockOnCable(made.song(), 0, 1, EffectKind::Delay, 5, cableFrom(4, 1, 1)),
        "Add block");
    CHECK(core::rigPaths(rigOf(made)) == 2);
    made.undo();
    made.undo();
    CHECK(rigOf(made) == original);
}

TEST_CASE("rig board: a path is refused where the rig has no room for it", "[core][rig][board]") {
    Document row = aRow();
    refused(row, [&] { (void)core::addRigPath(row.song(), 0, 1, 3, 2); }, "stands after block 2");
    CHECK_THROWS_AS(core::addRigPath(row.song(), 0, 1, 2, 9), std::out_of_range);

    // Four paths side by side are the most: a fifth is refused.
    Document paths = aRow();
    paths.execute(core::addRigPath(paths.song(), 0, 1, 2, 2)); // 2 paths
    paths.execute(core::addRigPath(paths.song(), 0, 1, 2, 2)); // 3
    paths.execute(core::addRigPath(paths.song(), 0, 1, 2, 2)); // 4
    CHECK(core::rigPaths(rigOf(paths)) == 4);
    refused(paths, [&] { (void)core::addRigPath(paths.song(), 0, 1, 2, 2); }, "at most 4");

    // Two blocks of the 24 are needed.
    std::vector<RigBlock> nearlyFull;
    for (RigBlockId id = 1; id < core::kMaxRigBlocks; ++id) {
        nearlyFull.push_back(blockOf(id));
    }
    Document crowded = documentWith(std::move(nearlyFull));
    refused(
        crowded, [&] { (void)core::addRigPath(crowded.song(), 0, 1, 2, 2); }, "a split and a mix");
}

TEST_CASE("rig board: a cable connected forward, or backward with the blocks reordered",
          "[core][rig][board]") {
    // Forward: the first block also feeds the third.
    Document row = aRow();
    runAsOneStep(row, core::connectRigBlocks(row.song(), 0, 1, 3, cableFrom(1)), "Connect blocks");
    CHECK(idsOf(rigOf(row)) == std::vector<RigBlockId>{1, 2, 3});
    CHECK(rigOf(row).blocks[2].from == std::vector{cableFrom(2), cableFrom(1)});

    // Backward: two blocks side by side, the second also feeding the first,
    // which must now stand after it.
    Document sides = documentWith({blockOf(1, EffectKind::Utility, {RigCable::ofInput()}),
                                   blockOf(2, EffectKind::Utility, {RigCable::ofInput()}),
                                   blockOf(3, EffectKind::Utility, {cableFrom(1), cableFrom(2)})});
    runAsOneStep(sides, core::connectRigBlocks(sides.song(), 0, 1, 1, cableFrom(2)),
                 "Connect blocks");
    CHECK(idsOf(rigOf(sides)) == std::vector<RigBlockId>{2, 1, 3});
    CHECK(rigOf(sides).blocks[1].from == std::vector{RigCable::ofInput(), cableFrom(2)});
    CHECK(rigOf(sides).blocks[2].from == std::vector{cableFrom(1), cableFrom(2)});

    // Blocks the first feeds go with it.
    Document tail = documentWith({blockOf(1, EffectKind::Utility, {RigCable::ofInput()}),
                                  blockOf(2, EffectKind::Utility, {cableFrom(1)}),
                                  blockOf(3, EffectKind::Utility, {RigCable::ofInput()}),
                                  blockOf(4, EffectKind::Utility, {cableFrom(2), cableFrom(3)})});
    runAsOneStep(tail, core::connectRigBlocks(tail.song(), 0, 1, 1, cableFrom(3)),
                 "Connect blocks");
    CHECK(idsOf(rigOf(tail)) == std::vector<RigBlockId>{3, 1, 2, 4});
}

TEST_CASE("rig board: a cable that closes a loop, repeats or has no place is refused",
          "[core][rig][board]") {
    Document row = aRow();
    refused(
        row, [&] { (void)core::connectRigBlocks(row.song(), 0, 1, 1, cableFrom(3)); },
        "would be a loop: block 1 feeds block 3");
    refused(
        row, [&] { (void)core::connectRigBlocks(row.song(), 0, 1, 2, cableFrom(2)); },
        "into itself would be a loop");
    refused(
        row, [&] { (void)core::connectRigBlocks(row.song(), 0, 1, 3, cableFrom(2)); },
        "takes a cable from block 2 already");
    refused(
        row, [&] { (void)core::connectRigBlocks(row.song(), 0, 1, 3, cableFrom(1, 1)); },
        "has 1 output");
    refused(
        row, [&] { (void)core::connectRigBlocks(row.song(), 0, 1, 3, cableFrom(1, 0, 1)); },
        "has 1 input");
    CHECK_THROWS_AS(core::connectRigBlocks(row.song(), 0, 1, 3, cableFrom(9)), std::out_of_range);

    // A backward cable through the plain edit stays refused, as before.
    refused(
        row, [&] { (void)core::addRigCable(row.song(), 0, 1, 1, cableFrom(3)); }, "not before it");
}

TEST_CASE("rig board: a cable's start moved", "[core][rig][board]") {
    // The third block takes the first and the second, which are side by side.
    const auto sides = [] {
        return documentWith({blockOf(1, EffectKind::Utility, {RigCable::ofInput()}),
                             blockOf(2, EffectKind::Utility, {RigCable::ofInput()}),
                             blockOf(3, EffectKind::Utility, {cableFrom(1), cableFrom(2)})});
    };
    Document doc = sides();
    // The second block now takes the first: a row.
    runAsOneStep(doc,
                 core::moveRigCableSource(doc.song(), 0, 1, 2, RigCable::ofInput(), cableFrom(1)),
                 "Move cable");
    CHECK(rigOf(doc).blocks[1].from.empty()); // the first, the one before it
    CHECK(core::rigPaths(rigOf(doc)) == 2);

    // Where it already starts, nothing changes.
    CHECK(core::moveRigCableSource(doc.song(), 0, 1, 2, cableFrom(1), cableFrom(1)) == nullptr);

    // Moved from a block that stands later: the blocks are reordered.
    Document later = sides();
    runAsOneStep(later,
                 core::moveRigCableSource(later.song(), 0, 1, 1, RigCable::ofInput(), cableFrom(2)),
                 "Move cable");
    CHECK(idsOf(rigOf(later)) == std::vector<RigBlockId>{2, 1, 3});

    Document other = sides();
    // Block 1 would reach no output.
    refused(
        other,
        [&] {
            (void)core::moveRigCableSource(other.song(), 0, 1, 3, cableFrom(1),
                                           RigCable::ofInput());
        },
        "block 1 reaches no output");
    refused(
        other,
        [&] { (void)core::moveRigCableSource(other.song(), 0, 1, 3, cableFrom(1), cableFrom(2)); },
        "takes a cable from block 2 already");
    refused(
        other,
        [&] {
            (void)core::moveRigCableSource(other.song(), 0, 1, 3, cableFrom(7),
                                           RigCable::ofInput());
        },
        "takes no cable from block 7");
    // A loop: block 1 would take block 3, which it feeds.
    refused(
        other,
        [&] {
            (void)core::moveRigCableSource(other.song(), 0, 1, 1, RigCable::ofInput(),
                                           cableFrom(3));
        },
        "would be a loop");
}

TEST_CASE("rig board: a cable's end moved", "[core][rig][board]") {
    const auto sides = [] {
        return documentWith({blockOf(1, EffectKind::Utility, {RigCable::ofInput()}),
                             blockOf(2, EffectKind::Utility, {RigCable::ofInput()}),
                             blockOf(3, EffectKind::Utility, {cableFrom(1), cableFrom(2)})});
    };
    // What the first feeds in the third, the second takes instead: a row.
    Document doc = sides();
    runAsOneStep(doc, core::moveRigCableTarget(doc.song(), 0, 1, 3, cableFrom(1), 2, 0),
                 "Move cable");
    CHECK(rigOf(doc).blocks[1].from == std::vector{RigCable::ofInput(), cableFrom(1)});
    CHECK(rigOf(doc).blocks[2].from.empty());

    // Into another input of the same block.
    Document mix = documentWith({blockOf(1, EffectKind::Split),
                                 blockOf(2, EffectKind::Utility, {cableFrom(1)}),
                                 blockOf(3, EffectKind::Mix, {cableFrom(2), cableFrom(1, 1, 1)})});
    runAsOneStep(mix, core::moveRigCableTarget(mix.song(), 0, 1, 3, cableFrom(1, 1, 1), 3, 2),
                 "Move cable");
    CHECK(rigOf(mix).blocks[2].from == std::vector{cableFrom(2), cableFrom(1, 1, 2)});
    CHECK(core::moveRigCableTarget(mix.song(), 0, 1, 3, cableFrom(1, 1, 2), 3, 2) == nullptr);

    // Where it would leave a block taking nothing, it is refused.
    Document other = sides();
    refused(
        other,
        [&] { (void)core::moveRigCableTarget(other.song(), 0, 1, 1, RigCable::ofInput(), 2, 0); },
        "takes nothing else");
    // Moved into a block that stands before its source, the blocks are reordered.
    Document later = sides();
    runAsOneStep(later, core::moveRigCableTarget(later.song(), 0, 1, 3, cableFrom(2), 1, 0),
                 "Move cable");
    CHECK(idsOf(rigOf(later)) == std::vector<RigBlockId>{2, 1, 3});
    // Into a block that feeds its source: a loop.
    Document chain =
        documentWith({blockOf(1, EffectKind::Utility, {RigCable::ofInput()}),
                      blockOf(2, EffectKind::Utility, {cableFrom(1)}),
                      blockOf(3, EffectKind::Utility, {cableFrom(2), RigCable::ofInput()})});
    refused(
        chain, [&] { (void)core::moveRigCableTarget(chain.song(), 0, 1, 3, cableFrom(2), 1, 0); },
        "would be a loop");
}

TEST_CASE("rig board: a block put at a cell, and the board laid out again", "[core][rig][board]") {
    Document doc = aRow();
    const core::BoardCell cell{.x = 3, .y = -2};
    runAsOneStep(doc, core::placeRigBlock(doc.song(), 0, 1, 2, cell), "Place block");
    CHECK(rigOf(doc).blocks[1].at == cell);
    CHECK_FALSE(rigOf(doc).blocks[0].at.has_value());
    CHECK(core::placeRigBlock(doc.song(), 0, 1, 2, cell) == nullptr);

    // The sound does not change: what a cell leaves out of a rig is the rig.
    Rig plain = rigOf(doc);
    plain.blocks[1].at.reset();
    Document unplaced = aRow();
    CHECK(plain == rigOf(unplaced));

    refused(
        doc,
        [&] {
            (void)core::placeRigBlock(doc.song(), 0, 1, 2,
                                      core::BoardCell{.x = core::kMaxBoardCell + 1, .y = 0});
        },
        "a place on the board is from -1000 to 1000");
    CHECK_THROWS_AS(core::placeRigBlock(doc.song(), 0, 1, 9, cell), std::out_of_range);

    // Every cell forgotten, in one step; none to forget, nothing to do.
    doc.execute(core::placeRigBlock(doc.song(), 0, 1, 3, core::BoardCell{.x = 1, .y = 1}));
    runAsOneStep(doc, core::layOutRig(doc.song(), 0, 1), "Lay out rig");
    CHECK(std::ranges::none_of(rigOf(doc).blocks,
                               [](const RigBlock& block) { return block.at.has_value(); }));
    CHECK(core::layOutRig(doc.song(), 0, 1) == nullptr);
    CHECK(core::placeRigBlock(doc.song(), 0, 1, 2, std::nullopt) == nullptr);
}

TEST_CASE("rig board: a block dropped on the cable into the output goes last",
          "[core][rig][board]") {
    Document row = aRow();
    runAsOneStep(row, core::appendRigBlock(row.song(), 0, 1, EffectKind::Delay), "Add block");
    CHECK(idsOf(rigOf(row)) == std::vector<RigBlockId>{1, 2, 3, 4});
    CHECK(rigOf(row).blocks[3].effect.kind == EffectKind::Delay);
    CHECK(rigOf(row).blocks[3].from.empty()); // it takes the block before it
    CHECK(rigOf(row).nextBlock == 5);

    // After a mix, the end of two paths.
    Document paths = twoPaths();
    runAsOneStep(paths, core::appendRigBlock(paths.song(), 0, 1, EffectKind::Reverb), "Add block");
    CHECK(idsOf(rigOf(paths)) == std::vector<RigBlockId>{1, 2, 3, 4, 5, 6});
    CHECK(core::rigPaths(rigOf(paths)) == 2);

    // A rig with no block: it takes the rig's input.
    Document empty = documentWith({});
    runAsOneStep(empty, core::appendRigBlock(empty.song(), 0, 1, EffectKind::Overdrive),
                 "Add block");
    CHECK(idsOf(rigOf(empty)) == std::vector<RigBlockId>{1});

    // A block made at the source is not moved to the input behind the player's
    // back: it is refused where it is not.
    refused(
        row, [&] { (void)core::appendRigBlock(row.song(), 0, 1, EffectKind::Octaver); },
        "stands at the rig's input");
    std::vector<RigBlock> full;
    for (RigBlockId id = 1; id <= core::kMaxRigBlocks; ++id) {
        full.push_back(blockOf(id));
    }
    Document crowded = documentWith(std::move(full));
    refused(
        crowded, [&] { (void)core::appendRigBlock(crowded.song(), 0, 1, EffectKind::Utility); },
        "at most 24 blocks");
}

TEST_CASE("rig board: a block dragged onto a cable is taken out and put there",
          "[core][rig][board]") {
    // 1 2 3: block 1 onto the cable from 2 to 3 -> 2 1 3, with its values.
    Document row = aRow();
    Rig tuned = rigOf(row);
    tuned.blocks[0].effect.values[0] = tuned.blocks[0].effect.values[0] + 1.0;
    tuned.blocks[0].at = core::BoardCell{.x = 4, .y = 1};
    row.execute(core::replaceRig(row.song(), 0, 1, tuned));
    const core::Effect kept = rigOf(row).blocks[0].effect;
    runAsOneStep(row, core::moveRigBlockOntoCable(row.song(), 0, 1, 1, 3, cableFrom(2)),
                 "Move block");
    CHECK(idsOf(rigOf(row)) == std::vector<RigBlockId>{2, 1, 3});
    CHECK(rigOf(row).blocks[1].effect == kept);
    CHECK_FALSE(rigOf(row).blocks[1].at.has_value());
    CHECK(core::inARow(rigOf(row)));

    // Onto the cable from the rig's input: the last goes first.
    Document last = aRow();
    runAsOneStep(last, core::moveRigBlockOntoCable(last.song(), 0, 1, 3, 1, RigCable::ofInput()),
                 "Move block");
    CHECK(idsOf(rigOf(last)) == std::vector<RigBlockId>{3, 1, 2});

    // Where it stands already (its own cables), nothing to do.
    Document same = aRow();
    CHECK(core::moveRigBlockOntoCable(same.song(), 0, 1, 2, 2, cableFrom(1)) == nullptr);
    CHECK(core::moveRigBlockOntoCable(same.song(), 0, 1, 2, 3, cableFrom(2)) == nullptr);

    // Onto a cable of the second path: block 5 (after the mix) goes into the
    // cable the equaliser takes from the split, which now runs through it.
    Document paths = twoPaths();
    runAsOneStep(paths, core::moveRigBlockOntoCable(paths.song(), 0, 1, 5, 3, cableFrom(1, 1)),
                 "Move block");
    const Rig& rig = rigOf(paths);
    CHECK(idsOf(rig) == std::vector<RigBlockId>{1, 2, 5, 3, 4});
    CHECK(rig.blocks[2].from == std::vector{cableFrom(1, 1)});
    CHECK(rig.blocks[3].from.empty()); // the block before it, as none says
    CHECK(core::rigPaths(rig) == 2);

    // Refused: no such cable, a block taken out of its path that holds the
    // paths together (a split alone), the rig as it was.
    Document plain = aRow();
    refused(
        plain, [&] { (void)core::moveRigBlockOntoCable(plain.song(), 0, 1, 1, 3, cableFrom(1)); },
        "takes no cable from");
    refused(
        paths, [&] { (void)core::moveRigBlockOntoCable(paths.song(), 0, 1, 1, 5, cableFrom(4)); },
        "");
    CHECK_THROWS_AS(core::moveRigBlockOntoCable(plain.song(), 0, 1, 9, 3, cableFrom(2)),
                    std::out_of_range);
}

TEST_CASE("rig board: each refusal says why by a code a window can translate",
          "[core][rig][board]") {
    using core::RigRefusal;
    Document row = aRow();
    refusedWith(
        [&] {
            (void)core::insertRigBlockOnCable(row.song(), 0, 1, EffectKind::Utility, 3,
                                              cableFrom(1));
        },
        RigRefusal::NoSuchCable);
    refusedWith(
        [&] {
            (void)core::insertRigBlockOnCable(row.song(), 0, 1, EffectKind::Octaver, 3,
                                              cableFrom(2));
        },
        RigRefusal::MadeAtSource);
    refusedWith([&] { (void)core::addRigPath(row.song(), 0, 1, 3, 2); }, RigRefusal::PathOrder);
    refusedWith([&] { (void)core::connectRigBlocks(row.song(), 0, 1, 1, cableFrom(3)); },
                RigRefusal::Loop);
    refusedWith([&] { (void)core::connectRigBlocks(row.song(), 0, 1, 2, cableFrom(2)); },
                RigRefusal::Loop);
    refusedWith([&] { (void)core::connectRigBlocks(row.song(), 0, 1, 3, cableFrom(2)); },
                RigRefusal::CableTaken);
    refusedWith([&] { (void)core::connectRigBlocks(row.song(), 0, 1, 3, cableFrom(1, 1)); },
                RigRefusal::NoOutputPort);
    refusedWith([&] { (void)core::connectRigBlocks(row.song(), 0, 1, 3, cableFrom(1, 0, 1)); },
                RigRefusal::NoInputPort);

    Document paths = aRow();
    for (int i = 0; i < 3; ++i) {
        paths.execute(core::addRigPath(paths.song(), 0, 1, 2, 2));
    }
    refusedWith([&] { (void)core::addRigPath(paths.song(), 0, 1, 2, 2); },
                RigRefusal::TooManyPaths);

    std::vector<RigBlock> full;
    for (RigBlockId id = 1; id <= core::kMaxRigBlocks; ++id) {
        full.push_back(blockOf(id));
    }
    Document crowded = documentWith(std::move(full));
    refusedWith(
        [&] {
            (void)core::insertRigBlockOnCable(crowded.song(), 0, 1, EffectKind::Utility, 2,
                                              cableFrom(1));
        },
        RigRefusal::TooManyBlocks);
    // The refusal is still an invalid argument with core's sentence.
    CHECK_THROWS_AS(core::addRigPath(crowded.song(), 0, 1, 2, 2), std::invalid_argument);
}
