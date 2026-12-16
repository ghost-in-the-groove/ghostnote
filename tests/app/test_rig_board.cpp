// SPDX-License-Identifier: AGPL-3.0-or-later
// The board of a rig on screen (ADR-0441, section 6): a row for each card
// keyed by the block it shows, the card of a block staying while others come,
// go, move or change, the keyboard's cursor kept through an edit, what the
// arrows, Enter, Space and Delete do, what a screen reader says, the cables'
// node made once and written over, and "Lay out again". The model is read from
// the rig's editor; it holds nothing of its own.
#include <ghostnote/core/asset.hpp>
#include <ghostnote/core/builtin_cabinets.hpp>
#include <ghostnote/core/builtin_rigs.hpp>
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>

#include "mix_lane.hpp"
#include "rig_board_geometry.hpp"
#include "rig_board_layout.hpp"
#include "rig_board_model.hpp"
#include "rig_cables_item.hpp"
#include "rig_editor.hpp"
#include "score_document.hpp"
#include "songs_to_edit.hpp"
#include <QModelIndex>
#include <QObject>
#include <QRectF>
#include <QSGGeometry>
#include <QSGGeometryNode>
#include <QSGNode>
#include <QString>
#include <QVariant>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace {

namespace app = ghostnote::app;
namespace core = ghostnote::core;
using app::RigBoardModel;
using app::RigEditor;
using app::testing::SongToEdit;

// The sizes the window gives the board, as Theme.qml does.
void sizeLikeTheTheme(RigBoardModel& board) {
    board.setCardWidth(136);
    board.setCardHeight(56);
    board.setColumnPitch(172);
    board.setRowPitch(72);
    board.setMargin(16);
    board.setPinRadius(8);
}

const core::Rig& rigOf(const app::ScoreDocument& score) {
    return score.song()->track(0).rigs().front();
}

// A track with Crunch (an amp, a cabinet, a reverb) and an editor that shows
// it, with a board over the editor.
struct Shown {
    SongToEdit song{"new"};
    RigEditor editor;
    RigBoardModel board;

    Shown() {
        editor.setDocument(&song.score);
        REQUIRE(editor.loadBuiltin(QStringLiteral("crunch")));
        sizeLikeTheTheme(board);
        board.setEditor(&editor);
    }
    app::ScoreDocument& score() { return song.score; }
    [[nodiscard]] const core::Rig& rig() const { return rigOf(song.score); }

    // The identifier of the block on row `row` (a block's row is its place + 1).
    [[nodiscard]] int idOf(int row) const {
        return board.data(board.index(row), RigBoardModel::IdRole).toInt();
    }
    [[nodiscard]] QString text(int row, int role) const {
        return board.data(board.index(row), role).toString();
    }
    [[nodiscard]] bool flag(int row, int role) const {
        return board.data(board.index(row), role).toBool();
    }
    [[nodiscard]] std::vector<int> ids() const {
        std::vector<int> found;
        for (int row = 0; row < board.rowCount(); ++row) {
            found.push_back(idOf(row));
        }
        return found;
    }
    // Wraps blocks `first` to `last` (their places in the list) in two paths.
    void addPath(std::size_t first, std::size_t last) {
        REQUIRE(score().executeEdit(core::addRigPath(
            *score().song(), 0, rig().id, rig().blocks[first].id, rig().blocks[last].id)));
    }
};

// Counts what the model tells its views.
struct Told {
    int inserted = 0;
    int removed = 0;
    int moved = 0;
    int reset = 0;
    std::vector<int> changed; // rows told as changed
    int cables = 0;

    void clear() {
        inserted = removed = moved = reset = cables = 0;
        changed.clear();
    }

    explicit Told(RigBoardModel& board) {
        QObject::connect(&board, &QAbstractItemModel::rowsInserted, [this] { ++inserted; });
        QObject::connect(&board, &QAbstractItemModel::rowsRemoved, [this] { ++removed; });
        QObject::connect(&board, &QAbstractItemModel::rowsMoved, [this] { ++moved; });
        QObject::connect(&board, &QAbstractItemModel::modelReset, [this] { ++reset; });
        QObject::connect(&board, &QAbstractItemModel::dataChanged,
                         [this](const QModelIndex& first, const QModelIndex& last) {
                             for (int row = first.row(); row <= last.row(); ++row) {
                                 changed.push_back(row);
                             }
                         });
        QObject::connect(&board, &RigBoardModel::cablesChanged, [this] { ++cables; });
    }
};

} // namespace

TEST_CASE("rig board: every kind of block has a category", "[app][rig]") {
    using app::BoardCategory;
    using core::EffectKind;
    CHECK(app::boardCategoryOf(EffectKind::Overdrive) == BoardCategory::Drive);
    CHECK(app::boardCategoryOf(EffectKind::Saturation) == BoardCategory::Drive);
    CHECK(app::boardCategoryOf(EffectKind::Gate) == BoardCategory::Dynamics);
    CHECK(app::boardCategoryOf(EffectKind::Wah) == BoardCategory::Filter);
    CHECK(app::boardCategoryOf(EffectKind::Octaver) == BoardCategory::Pitch);
    CHECK(app::boardCategoryOf(EffectKind::Phaser) == BoardCategory::Modulation);
    CHECK(app::boardCategoryOf(EffectKind::Delay) == BoardCategory::Delay);
    CHECK(app::boardCategoryOf(EffectKind::Reverb) == BoardCategory::Reverb);
    CHECK(app::boardCategoryOf(EffectKind::Capture) == BoardCategory::Amp);
    CHECK(app::boardCategoryOf(EffectKind::Cabinet) == BoardCategory::Cabinet);
    CHECK(app::boardCategoryOf(EffectKind::Split) == BoardCategory::Utility);
    // Every kind lands in a group the theme has a colour and an icon for.
    for (std::size_t kind = 0; kind < core::EnumNames<EffectKind>::kNames.size(); ++kind) {
        CHECK(static_cast<std::size_t>(app::boardCategoryOf(static_cast<EffectKind>(kind))) <
              app::kBoardCategories);
    }
}

TEST_CASE("rig board: a row for the input, each block and the output, keyed by the block",
          "[app][rig]") {
    Shown shown;
    const core::Rig& rig = shown.rig();
    REQUIRE(shown.board.rowCount() == static_cast<int>(rig.blocks.size()) + 2);
    CHECK(shown.board.blocks() == static_cast<int>(rig.blocks.size()));
    CHECK(shown.text(0, RigBoardModel::TypeRole) == QStringLiteral("input"));
    CHECK(shown.text(shown.board.rowCount() - 1, RigBoardModel::TypeRole) ==
          QStringLiteral("output"));
    CHECK(shown.idOf(0) == 0);
    CHECK(shown.board.data(shown.board.index(0), RigBoardModel::RowRole).toInt() == -1);
    for (std::size_t block = 0; block < rig.blocks.size(); ++block) {
        const int row = static_cast<int>(block) + 1;
        CHECK(shown.idOf(row) == static_cast<int>(rig.blocks[block].id));
        CHECK(shown.board.data(shown.board.index(row), RigBoardModel::RowRole).toInt() ==
              static_cast<int>(block));
        CHECK(shown.text(row, RigBoardModel::TypeRole) == QStringLiteral("block"));
        CHECK(shown.text(row, RigBoardModel::NameRole) ==
              app::formatEffectName(rig.blocks[block].effect.kind));
        // Where it stands: left to right, the input first and the output last.
        CHECK(shown.board.data(shown.board.index(row), RigBoardModel::XRole).toDouble() >
              shown.board.data(shown.board.index(row - 1), RigBoardModel::XRole).toDouble());
    }
    CHECK(shown.board.contentWidth() > 0.0);
    CHECK(shown.board.contentHeight() > 0.0);
    // Without a rig, or without an editor, none.
    shown.score().undo();
    CHECK_FALSE(shown.editor.hasRig());
    CHECK(shown.board.rowCount() == 0);
    CHECK(shown.board.blocks() == 0);
    CHECK(shown.board.cursor() == -1);
    CHECK_FALSE(shown.board.select(0));
    CHECK_FALSE(shown.board.step(1));
}

TEST_CASE("rig board: a screen reader hears each block, its state, place and neighbours",
          "[app][rig]") {
    Shown shown;
    const core::Rig& rig = shown.rig();
    const QString amp = app::formatEffectName(rig.blocks[0].effect.kind);
    const QString cabinet = app::formatEffectName(rig.blocks[1].effect.kind);
    const QString reverb = app::formatEffectName(rig.blocks[2].effect.kind);
    CHECK(shown.text(1, RigBoardModel::SpeechRole) ==
          QStringLiteral("%1, on, 1 of 3, from the rig's input, to %2").arg(amp, cabinet));
    CHECK(shown.text(2, RigBoardModel::SpeechRole) ==
          QStringLiteral("%1, on, 2 of 3, from %2, to %3").arg(cabinet, amp, reverb));
    CHECK(shown.text(3, RigBoardModel::SpeechRole) ==
          QStringLiteral("%1, on, 3 of 3, from %2, to the rig's output").arg(reverb, cabinet));
    CHECK(shown.text(0, RigBoardModel::SpeechRole) == QStringLiteral("Input, to %1").arg(amp));
    CHECK(shown.text(4, RigBoardModel::SpeechRole) ==
          QStringLiteral("Output, from %1").arg(reverb));
    // Off says so.
    shown.editor.setBypassed(1, true);
    CHECK(shown.text(2, RigBoardModel::SpeechRole) ==
          QStringLiteral("%1, off, 2 of 3, from %2, to %3").arg(cabinet, amp, reverb));
    // A block that takes two paths in names both.
    shown.editor.setBypassed(1, false);
    shown.addPath(0, 1);
    bool found = false;
    for (int row = 1; row <= shown.board.blocks(); ++row) {
        const QString said = shown.text(row, RigBoardModel::SpeechRole);
        if (said.contains(QStringLiteral(" and "))) {
            found = true;
        }
    }
    CHECK(found);
}

TEST_CASE("rig board: the card of a block stays while others come, go, move or change",
          "[app][rig]") {
    Shown shown;
    Told told(shown.board);
    const std::vector<int> before = shown.ids();
    // A switch is a change of one row: no card is made again, the cables stay.
    shown.editor.setBypassed(1, true);
    CHECK(shown.ids() == before);
    CHECK(told.changed == std::vector<int>{2});
    CHECK(told.inserted + told.removed + told.moved + told.reset == 0);
    CHECK(told.cables == 0);
    CHECK(shown.flag(2, RigBoardModel::BypassedRole));

    // A block added: one row comes in, the others keep their rows' blocks.
    told.clear();
    REQUIRE(shown.editor.add(QStringLiteral("overdrive"), 1));
    CHECK(told.inserted == 1);
    CHECK(told.removed + told.reset == 0);
    CHECK(shown.board.rowCount() == static_cast<int>(before.size()) + 1);
    for (const int id : before) {
        if (id != 0) {
            CHECK(std::ranges::count(shown.ids(), id) == 1);
        }
    }
    CHECK(told.cables >= 1);

    // Moved earlier in the list: one card moves, none is made.
    told.clear();
    const int last = static_cast<int>(shown.rig().blocks.size()) - 1;
    shown.editor.move(last, 0);
    CHECK(told.inserted + told.removed + told.reset == 0);
    CHECK(shown.idOf(1) == static_cast<int>(shown.rig().blocks.front().id));

    // Taken out: one row goes.
    told.clear();
    shown.editor.remove(0);
    CHECK(told.removed == 1);
    CHECK(told.inserted + told.reset == 0);
    CHECK(shown.board.blocks() == static_cast<int>(shown.rig().blocks.size()));

    // Undone and redone, the same.
    told.clear();
    shown.score().undo();
    CHECK(told.inserted == 1);
    CHECK(told.reset == 0);
}

TEST_CASE("rig board: an edit elsewhere in the song leaves the board alone", "[app][rig]") {
    Shown shown;
    Told told(shown.board);
    const int routed = shown.board.routed();
    REQUIRE(shown.score().executeEdit(
        core::insertMeasures(*shown.score().song(), shown.score().song()->measureCount(), 1)));
    CHECK(told.changed.empty());
    CHECK(told.inserted + told.removed + told.moved + told.reset == 0);
    CHECK(told.cables == 0);
    CHECK(shown.board.routed() == routed);
}

TEST_CASE("rig board: the cursor stays on its block through an edit", "[app][rig]") {
    Shown shown;
    CHECK(shown.board.cursor() == -1);
    // A card chosen is the editor's current block, the one Sound > Rig acts on.
    REQUIRE(shown.board.select(2));
    CHECK(shown.board.cursor() == 2);
    CHECK(shown.board.cursorOnBlock());
    CHECK(shown.editor.current() == 1);
    const int chosen = shown.idOf(2);
    CHECK(shown.editor.currentId() == chosen);

    // Another block added in front of it: its row moves, the cursor with it.
    REQUIRE(shown.editor.add(QStringLiteral("overdrive"), 1));
    // The block added becomes the editor's current one, as in the strip.
    CHECK(shown.board.cursor() == shown.editor.current() + 1);
    // Back to the block that was chosen.
    for (std::size_t block = 0; block < shown.rig().blocks.size(); ++block) {
        if (static_cast<int>(shown.rig().blocks[block].id) == chosen) {
            shown.editor.setCurrent(static_cast<int>(block));
        }
    }
    REQUIRE(shown.idOf(shown.board.cursor()) == chosen);
    shown.editor.setBypassed(0, true);
    CHECK(shown.idOf(shown.board.cursor()) == chosen);
    shown.editor.move(0, 3);
    CHECK(shown.idOf(shown.board.cursor()) == chosen);
    CHECK(shown.board.cursorRect().width() > 0.0);

    // An end is a place for the keyboard too, and no block is current there.
    REQUIRE(shown.board.select(0));
    CHECK(shown.board.cursor() == 0);
    CHECK_FALSE(shown.board.cursorOnBlock());
    CHECK(shown.editor.current() == -1);
    shown.editor.setBypassed(1, false);
    CHECK(shown.board.cursor() == 0);

    // The cursor's block taken out: the cursor goes to the block that took its place.
    REQUIRE(shown.board.select(2));
    const int row = shown.board.data(shown.board.index(2), RigBoardModel::RowRole).toInt();
    shown.editor.remove(row);
    CHECK(shown.board.cursor() >= 1);
    CHECK(shown.board.cursorOnBlock());
    CHECK(shown.idOf(shown.board.cursor()) == shown.editor.currentId());
}

TEST_CASE("rig board: the editor's current block is the cursor", "[app][rig]") {
    Shown shown;
    shown.editor.setCurrent(2);
    CHECK(shown.board.cursor() == 3);
    CHECK(shown.idOf(3) == shown.editor.currentId());
    shown.editor.setCurrent(0);
    CHECK(shown.board.cursor() == 1);
}

TEST_CASE("rig board: the arrows follow the cables and change path", "[app][rig]") {
    Shown shown;
    shown.addPath(0, 1); // a split, two paths, a mix, over the amp and the cabinet
    // A block on the path that went straight through.
    {
        const core::Rig& held = shown.rig();
        const auto mix = std::ranges::find(held.blocks, core::EffectKind::Mix,
                                           [](const core::RigBlock& block) {
                                               return block.effect.kind;
                                           });
        REQUIRE(mix != held.blocks.end());
        const auto bare = std::ranges::find_if(mix->from, [](const core::RigCable& cable) {
            return cable.fromPort == 1 && cable.from.has_value();
        });
        REQUIRE(bare != mix->from.end());
        REQUIRE(shown.score().executeEdit(core::insertRigBlockOnCable(
            *shown.score().song(), 0, held.id, core::EffectKind::Delay, mix->id, *bare)));
    }
    const core::Rig& rig = shown.rig();
    const app::RigBoard laid = app::rigBoardLayout(rig, false);
    REQUIRE(laid.nodes.size() == rig.blocks.size() + 2);

    // With none, the first key lands on the first block.
    REQUIRE(shown.board.step(1));
    CHECK(shown.board.cursor() == 1);
    // Left follows the cable back to the input, Right goes on: the arrows go
    // wherever the layout's neighbours say.
    std::size_t node = 1;
    for (int pressed = 0; pressed < 40; ++pressed) {
        const std::optional<std::size_t> to = laid.neighbours[node].right;
        if (!to) {
            CHECK_FALSE(shown.board.step(1));
            break;
        }
        REQUIRE(shown.board.step(1));
        node = *to;
        CHECK(shown.board.cursor() == static_cast<int>(node));
    }
    CHECK(shown.board.cursor() == static_cast<int>(laid.output()));
    CHECK_FALSE(shown.board.cursorOnBlock());
    CHECK(shown.editor.current() == -1);
    REQUIRE(shown.board.step(0));
    CHECK(shown.board.cursorOnBlock());
    // Up and Down reach the other path where there is one.
    bool changedPath = false;
    for (std::size_t from = 1; from + 1 < laid.nodes.size(); ++from) {
        if (!laid.neighbours[from].down) {
            continue;
        }
        REQUIRE(shown.board.select(static_cast<int>(from)));
        REQUIRE(shown.board.step(3));
        CHECK(shown.board.cursor() == static_cast<int>(*laid.neighbours[from].down));
        CHECK(shown.board.cursor() != static_cast<int>(from));
        REQUIRE(shown.board.step(2));
        CHECK(shown.board.cursorOnBlock());
        changedPath = true;
        break;
    }
    CHECK(changedPath);
    // The input has nothing to its left.
    REQUIRE(shown.board.select(0));
    CHECK_FALSE(shown.board.step(0));
}

TEST_CASE("rig board: Enter opens the block, Space switches it, Delete takes it out",
          "[app][rig]") {
    Shown shown;
    // Nothing to do on an end or with the cursor nowhere.
    CHECK_FALSE(shown.board.openCursor());
    CHECK_FALSE(shown.board.toggleCursor());
    CHECK_FALSE(shown.board.removeCursor());
    REQUIRE(shown.board.select(0));
    CHECK_FALSE(shown.board.openCursor());
    CHECK_FALSE(shown.board.toggleCursor());
    CHECK_FALSE(shown.board.removeCursor());

    REQUIRE(shown.board.select(2));
    const int chosen = shown.idOf(2);
    REQUIRE(shown.board.openCursor());
    CHECK(shown.editor.openId() == chosen);
    CHECK(shown.editor.open() == 1);

    // Space: one undo step, written as the strip's switch writes it.
    REQUIRE(shown.board.toggleCursor());
    CHECK(shown.flag(2, RigBoardModel::BypassedRole));
    CHECK(shown.score().undoName() == app::ScoreDocument::tr("Turn block off"));
    REQUIRE(shown.board.toggleCursor());
    CHECK_FALSE(shown.flag(2, RigBoardModel::BypassedRole));
    CHECK(shown.score().undoName() == app::ScoreDocument::tr("Turn block on"));

    // Delete: the strip's remove, and the view of the block goes with it.
    const std::size_t blocks = shown.rig().blocks.size();
    REQUIRE(shown.board.removeCursor());
    CHECK(shown.rig().blocks.size() == blocks - 1);
    CHECK(shown.score().undoName() == app::ScoreDocument::tr("Remove block"));
    CHECK(shown.editor.open() == -1);
    shown.score().undo();
    CHECK(shown.rig().blocks.size() == blocks);
}

TEST_CASE("rig board: a click lands on the card under it", "[app][rig]") {
    Shown shown;
    const QRectF second = [&] {
        REQUIRE(shown.board.select(2));
        return shown.board.cursorRect();
    }();
    shown.editor.setCurrent(-1);
    CHECK(shown.board.nodeAt(second.center().x(), second.center().y()) == 2);
    CHECK(shown.board.nodeAt(-50, -50) == -1);
    CHECK(shown.board.nodeAt(shown.board.contentWidth() + 100, 4) == -1);
}

TEST_CASE("rig board: lay out again forgets the cells the player put", "[app][rig]") {
    Shown shown;
    CHECK_FALSE(shown.editor.canLayOut());
    CHECK_FALSE(shown.editor.layOut());
    const double was = shown.board.data(shown.board.index(2), RigBoardModel::YRole).toDouble();
    const core::RigBlockId block = shown.rig().blocks[1].id;
    REQUIRE(shown.score().executeEdit(core::placeRigBlock(*shown.score().song(), 0, shown.rig().id,
                                                          block, core::BoardCell{.x = 2, .y = 2})));
    CHECK(shown.editor.canLayOut());
    CHECK(shown.board.data(shown.board.index(2), RigBoardModel::YRole).toDouble() != was);

    Told told(shown.board);
    REQUIRE(shown.editor.layOut());
    CHECK(shown.score().undoName() == app::ScoreDocument::tr("Lay out rig"));
    CHECK_FALSE(shown.editor.canLayOut());
    CHECK(shown.board.data(shown.board.index(2), RigBoardModel::YRole).toDouble() == was);
    // The card moved; it was not made again.
    CHECK(told.inserted + told.removed + told.reset == 0);
    CHECK(told.cables >= 1);
    CHECK_FALSE(shown.editor.layOut());
}

TEST_CASE("rig board: the face shown is kept with the view, and is no edit", "[app][rig]") {
    Shown shown;
    int changes = 0;
    QObject::connect(&shown.editor, &RigEditor::viewChanged, [&changes] { ++changes; });
    CHECK_FALSE(shown.editor.board());
    CHECK(shown.editor.view().isEmpty());
    shown.editor.setBoard(true);
    CHECK(shown.editor.board());
    CHECK(shown.editor.view() == QStringLiteral("board:0"));
    CHECK(changes == 1);
    shown.editor.setOpenId(static_cast<int>(shown.rig().blocks[1].id));
    CHECK(shown.editor.view() ==
          QStringLiteral("board:%1").arg(static_cast<int>(shown.rig().blocks[1].id)));
    // Kept and put back as a run begins.
    const QString kept = shown.editor.view();
    shown.editor.setBoard(false);
    CHECK(shown.editor.view() == QStringLiteral("quick:%1").arg(shown.editor.openId()));
    shown.editor.setOpenId(0);
    shown.editor.setView(kept);
    CHECK(shown.editor.board());
    CHECK(shown.editor.open() == 1);
    shown.editor.setView(
        QStringLiteral("quick:%1").arg(static_cast<int>(shown.rig().blocks[2].id)));
    CHECK_FALSE(shown.editor.board());
    CHECK(shown.editor.open() == 2);
    shown.editor.setView({});
    CHECK_FALSE(shown.editor.board());
    CHECK(shown.editor.open() == -1);
    // Switching face changed no rig.
    CHECK(shown.score().undoName() == app::ScoreDocument::tr("Load rig"));
}

TEST_CASE("rig board: a block that misses its file says so", "[app][rig]") {
    Shown shown;
    CHECK_FALSE(shown.flag(2, RigBoardModel::MissingRole)); // Crunch's cabinet has its file
    // A cabinet whose file is not here, as a file left out of an archive reads.
    const std::shared_ptr<const core::Asset> file = core::builtinCabinetAsset(0);
    core::Rig held{.id = 1, .name = "Cabinet"};
    held.nextBlock = 2;
    held.blocks.push_back(
        core::RigBlock{.id = 1, .effect = core::Effect::of(core::EffectKind::Cabinet)});
    held.blocks[0].files = {core::Asset::withoutBytes(file->hash(), file->about())};
    REQUIRE(shown.editor.addRig(held));
    REQUIRE(shown.board.blocks() == 1);
    CHECK(shown.flag(1, RigBoardModel::MissingRole));
    CHECK(shown.text(1, RigBoardModel::SpeechRole).endsWith(QStringLiteral(", a file is missing")));
}

namespace {

// The cables' item with its node made as the render thread makes it.
struct DrawnCables : app::RigCablesItem {
    QSGNode* draw(QSGNode* old = nullptr) { return updatePaintNode(old, nullptr); }
};

int verticesOf(const QSGNode* node) {
    return static_cast<const QSGGeometryNode*>(node)->geometry()->vertexCount();
}

} // namespace

TEST_CASE("rig board: the cables are one node, made once and written over", "[app][rig]") {
    Shown shown;
    DrawnCables cables;
    cables.setBoard(&shown.board);
    CHECK(cables.nodesMade() == 0);
    std::unique_ptr<QSGNode> node(cables.draw());
    REQUIRE(node != nullptr);
    CHECK(cables.nodesMade() == 1);
    CHECK(cables.vertexWrites() == 1);
    CHECK(verticesOf(node.get()) > 0);
    CHECK(static_cast<const QSGGeometryNode*>(node.get())->geometry()->drawingMode() ==
          QSGGeometry::DrawTriangleStrip);
    CHECK(node->childCount() == 0);

    // Playing, a switch turned, a name or a state changed: no cable moved, so
    // nothing is written; the node stays.
    shown.editor.setBypassed(1, true);
    CHECK(cables.draw(node.get()) == node.get());
    CHECK(cables.vertexWrites() == 1);

    // A block added: the cables change, the vertices are written over the same
    // node and its geometry grows.
    const int count = verticesOf(node.get());
    REQUIRE(shown.editor.add(QStringLiteral("overdrive"), 1));
    CHECK(cables.draw(node.get()) == node.get());
    CHECK(cables.nodesMade() == 1);
    CHECK(cables.vertexWrites() == 2);
    CHECK(verticesOf(node.get()) > count);

    // The same count of vertices written again does not allocate again: the
    // geometry's data stays where it is.
    const void* data = static_cast<const QSGGeometryNode*>(node.get())->geometry()->vertexData();
    cables.setLitCable(1);
    CHECK(cables.draw(node.get()) == node.get());
    CHECK(static_cast<const QSGGeometryNode*>(node.get())->geometry()->vertexData() == data);

    // With the board gone, nothing is drawn but the node stays.
    cables.setBoard(nullptr);
    CHECK(cables.draw(node.get()) == node.get());
    CHECK(verticesOf(node.get()) == 0);
}

TEST_CASE("rig board: a cable that sums two sides carries a mark", "[app][rig]") {
    namespace geo = app;
    // Two cables into a mix, from a stereo block: one is summed.
    std::vector<geo::CableRoute> routes(2);
    routes[0] = {.from = {.x = 0.0f, .y = 10.0f},
                 .to = {.x = 100.0f, .y = 10.0f},
                 .runY = 10.0f,
                 .curveEnd = 20.0f,
                 .curveStart = 80.0f,
                 .handle = 10.0f,
                 .stereo = true,
                 .summed = false};
    routes[1] = routes[0];
    routes[1].summed = true;
    const geo::CableLook look{.mono = {.r = 1, .g = 2, .b = 3, .a = 255},
                              .stereo = {.r = 10, .g = 20, .b = 30, .a = 255},
                              .lit = {.r = 250, .g = 250, .b = 0, .a = 255},
                              .thickness = 2.0f,
                              .feather = 1.0f,
                              .stereoGap = 4.0f,
                              .taper = 10.0f};
    std::vector<geo::BoardVertex> vertices;
    const std::size_t lines = geo::writeCableVertices(vertices, routes, look);
    const std::size_t all = geo::appendCableMarks(vertices, routes, look);
    // One mark (a bar of four vertices, joined to what came before by two).
    CHECK(all == lines + 6);
    CHECK(all <= geo::cableVertexBound(routes));
    // The bar stands across the two lines, ten pixels before the cable ends.
    const geo::BoardVertex& corner = vertices[lines + 2];
    CHECK(corner.x < 91.0f);
    CHECK(corner.x > 88.0f);
    CHECK(corner.y < 10.0f);
    // Nothing is added for cables that sum nothing.
    std::vector<geo::BoardVertex> plain;
    geo::writeCableVertices(plain, std::span(routes).first(1), look);
    const std::size_t one = plain.size();
    CHECK(geo::appendCableMarks(plain, std::span(routes).first(1), look) == one);
}
