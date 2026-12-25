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
#include "rig_board_drag.hpp"
#include "rig_board_geometry.hpp"
#include "rig_board_layout.hpp"
#include "rig_board_model.hpp"
#include "rig_cables_item.hpp"
#include "rig_editor.hpp"
#include "score_document.hpp"
#include "songs_to_edit.hpp"
#include <QModelIndex>
#include <QObject>
#include <QPointF>
#include <QRectF>
#include <QSGGeometry>
#include <QSGGeometryNode>
#include <QSGNode>
#include <QString>
#include <QVariant>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <set>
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

// A rig whose first `paths` blocks all take the rig's input, a mix (block
// `paths` + 1) that takes them, and a utility after the mix that also takes the
// rig's input when `extra` says so: parallel paths side by side.
core::Rig fanOf(int paths, bool extra) {
    core::Rig rig{.id = 1, .name = "Fan"};
    for (int p = 1; p <= paths; ++p) {
        rig.blocks.push_back(core::RigBlock{.id = static_cast<core::RigBlockId>(p),
                                            .effect = core::Effect::of(core::EffectKind::Utility),
                                            .from = {core::RigCable::ofInput()}});
    }
    core::RigBlock mix{.id = static_cast<core::RigBlockId>(paths + 1),
                       .effect = core::Effect::of(core::EffectKind::Mix)};
    for (int p = 1; p <= paths; ++p) {
        mix.from.push_back(core::RigCable{.from = static_cast<core::RigBlockId>(p),
                                          .fromPort = 0,
                                          .toPort = static_cast<std::uint8_t>(p - 1)});
    }
    rig.blocks.push_back(mix);
    core::RigBlock after{.id = static_cast<core::RigBlockId>(paths + 2),
                         .effect = core::Effect::of(core::EffectKind::Utility)};
    if (extra) {
        after.from = {core::RigCable::ofBlock(mix.id), core::RigCable::ofInput()};
    }
    rig.blocks.push_back(after);
    rig.nextBlock = static_cast<core::RigBlockId>(paths + 3);
    return rig;
}

// The same, as a track's rig, with a board over the editor.
struct Fan {
    SongToEdit song{"new"};
    RigEditor editor;
    RigBoardModel board;

    Fan(int paths, bool extra) {
        editor.setDocument(&song.score);
        REQUIRE(editor.chooseRig(fanOf(paths, extra)).has_value());
        sizeLikeTheTheme(board);
        board.setEditor(&editor);
    }
    app::ScoreDocument& score() { return song.score; }
    [[nodiscard]] const core::Rig& rig() const { return rigOf(song.score); }
};

// Where things are on a board, for the pointer to be put there.
app::BoardPoint centreOf(const RigBoardModel& board, std::size_t node) {
    const app::BoardRect rect = app::cardRect(board.board(), board.metrics(), node);
    return {.x = rect.x + (rect.width / 2), .y = rect.y + (rect.height / 2)};
}

// A point on cable `cable` of the board's cables, between its cards.
app::BoardPoint onCable(const RigBoardModel& board, std::size_t cable) {
    std::array<app::BoardPoint, app::kMaxRoutePoints> points{};
    const std::size_t n = app::routePoints(board.routes()[cable], points);
    if (n == 2) { // straight: the middle of the gap between two cards
        return {.x = (points[0].x + points[1].x) / 2, .y = (points[0].y + points[1].y) / 2};
    }
    return points[n / 2];
}

// Puts the pointer at `at`.
void pointAt(app::RigBoardDrag& drag, app::BoardPoint at, bool overBar = false) {
    drag.move(static_cast<qreal>(at.x), static_cast<qreal>(at.y), overBar);
}

// The edit of the song a gesture made is the one its command makes: the same
// song edited with `command` holds the same rig, the step is named as the
// command names it, and one undo takes it all back.
template <typename Gesture, typename Direct>
void sameAs(Gesture& gesture, Direct& direct, std::unique_ptr<core::Command> command,
            const char* name, const core::Rig& before) {
    REQUIRE(command != nullptr);
    CHECK(gesture.score().undoName() == app::ScoreDocument::tr(name));
    REQUIRE(direct.score().executeEdit(std::move(command)));
    CHECK(gesture.rig() == direct.rig());
    gesture.score().undo();
    CHECK(gesture.rig() == before);
}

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
        const auto mix =
            std::ranges::find(held.blocks, core::EffectKind::Mix,
                              [](const core::RigBlock& block) { return block.effect.kind; });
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

// ---- The pointer edits the board ----------------------------------------------------------

namespace {

// The identifier of the block at node `node` of the board.
core::RigBlockId idAt(const RigBoardModel& board, std::size_t node) {
    return board.board().nodes[node].id;
}

} // namespace

TEST_CASE("rig board: a block dragged in from the bar goes into the cable it is over",
          "[app][rig]") {
    Shown gesture;
    Shown direct;
    const core::Rig before = gesture.rig();
    app::RigBoardDrag drag;
    drag.setBoard(&gesture.board);
    CHECK_FALSE(drag.active());
    REQUIRE_FALSE(drag.beginBlock(QStringLiteral("no-such-kind")));
    REQUIRE(drag.beginBlock(QStringLiteral("delay")));
    CHECK(drag.active());
    CHECK(drag.what() == QStringLiteral("block"));
    // Nowhere in particular: nothing lit, nothing refused, and the words say what to do.
    CHECK(drag.lit() == -1);
    CHECK_FALSE(drag.allowed());
    CHECK_FALSE(drag.refused());
    CHECK_FALSE(drag.message().isEmpty());

    constexpr std::size_t cable = 1;
    pointAt(drag, onCable(gesture.board, cable));
    CHECK(drag.lit() == static_cast<int>(cable));
    CHECK(drag.allowed());
    CHECK_FALSE(drag.refused());
    CHECK(drag.message().contains(QStringLiteral("Delay")));

    Told told(gesture.board);
    int frames = 0;
    QObject::connect(&drag, &app::RigBoardDrag::moved, [&frames] { ++frames; });
    for (int i = 0; i < 5; ++i) {
        const app::BoardPoint at = onCable(gesture.board, cable);
        drag.move(static_cast<qreal>(at.x) + i, static_cast<qreal>(at.y), false);
    }
    CHECK(frames == 5);
    // The frames of a drag change nothing the views read.
    CHECK(told.inserted + told.removed + told.moved + told.reset == 0);
    CHECK(told.changed.empty());
    CHECK(told.cables == 0);
    CHECK(gesture.rig() == before);

    REQUIRE(drag.drop());
    CHECK_FALSE(drag.active());
    const app::BoardCable& wire = direct.board.board().cables[cable];
    sameAs(gesture, direct,
           core::insertRigBlockOnCable(*direct.score().song(), 0, direct.rig().id,
                                       core::EffectKind::Delay, idAt(direct.board, wire.to),
                                       wire.cable),
           "Add block", before);
}

TEST_CASE("rig board: a block dropped on a card goes after it, on the output last", "[app][rig]") {
    {
        Shown gesture;
        Shown direct;
        const core::Rig before = gesture.rig();
        app::RigBoardDrag drag;
        drag.setBoard(&gesture.board);
        REQUIRE(drag.beginBlock(QStringLiteral("overdrive")));
        pointAt(drag, centreOf(gesture.board, 1));
        CHECK(drag.allowed());
        CHECK(drag.lit() == 1); // the cable that leaves the first block
        REQUIRE(drag.drop());
        const app::BoardCable& wire = direct.board.board().cables[1];
        sameAs(gesture, direct,
               core::insertRigBlockOnCable(*direct.score().song(), 0, direct.rig().id,
                                           core::EffectKind::Overdrive, idAt(direct.board, wire.to),
                                           wire.cable),
               "Add block", before);
    }
    {
        Shown gesture;
        Shown direct;
        const core::Rig before = gesture.rig();
        app::RigBoardDrag drag;
        drag.setBoard(&gesture.board);
        REQUIRE(drag.beginBlock(QStringLiteral("overdrive")));
        // Dropped on the rig's output, or on the cable into it: last, which the
        // rig holds as no cable of any block.
        pointAt(drag, centreOf(gesture.board, gesture.board.board().output()));
        CHECK(drag.allowed());
        CHECK(drag.lit() == static_cast<int>(gesture.board.board().cables.size()) - 1);
        REQUIRE(drag.drop());
        CHECK(gesture.rig().blocks.back().effect.kind == core::EffectKind::Overdrive);
        sameAs(gesture, direct,
               core::appendRigBlock(*direct.score().song(), 0, direct.rig().id,
                                    core::EffectKind::Overdrive),
               "Add block", before);
    }
}

TEST_CASE("rig board: what the song would refuse is said before the drop", "[app][rig]") {
    Shown shown;
    const core::Rig before = shown.rig();
    const QString undo = shown.score().undoName();
    app::RigBoardDrag drag;
    drag.setBoard(&shown.board);
    // An octaver stands at the rig's input: anywhere else is refused with why,
    // and the drop does nothing, with no dialog.
    REQUIRE(drag.beginBlock(QStringLiteral("octaver")));
    pointAt(drag, onCable(shown.board, 1));
    CHECK(drag.refused());
    CHECK_FALSE(drag.allowed());
    CHECK(drag.message().contains(QStringLiteral("input")));
    CHECK_FALSE(drag.drop());
    CHECK(shown.rig() == before);
    CHECK(shown.score().undoName() == undo);
    // At the input it is fine.
    REQUIRE(drag.beginBlock(QStringLiteral("octaver")));
    pointAt(drag, onCable(shown.board, 0));
    CHECK(drag.allowed());
    CHECK_FALSE(drag.refused());
    drag.cancel();
}

TEST_CASE("rig board: a card dragged to a free cell keeps it, the sound unchanged", "[app][rig]") {
    Shown gesture;
    Shown direct;
    const core::Rig before = gesture.rig();
    app::RigBoardDrag drag;
    drag.setBoard(&gesture.board);
    constexpr std::size_t node = 2;
    const app::BoardPoint start = centreOf(gesture.board, node);
    REQUIRE(drag.begin(static_cast<qreal>(start.x), static_cast<qreal>(start.y)));
    CHECK(drag.what() == QStringLiteral("card"));
    CHECK(drag.node() == static_cast<int>(node));
    // The card is chosen by being taken.
    CHECK(gesture.editor.current() == static_cast<int>(node) - 1);
    // Over where it came from there is nothing to do.
    CHECK_FALSE(drag.allowed());
    CHECK_FALSE(drag.refused());

    const float down = 3.0f * gesture.board.metrics().rowPitch;
    const app::BoardPoint at = {.x = start.x, .y = start.y + down};
    pointAt(drag, at);
    CHECK(drag.allowed());
    CHECK(drag.cell().width() > 0.0);
    const app::BoardRect home = app::cardRect(gesture.board.board(), gesture.board.metrics(), node);
    CHECK(drag.cardPos().y() == Catch::Approx(static_cast<double>(home.y + down)));
    CHECK(drag.cardPos().x() == Catch::Approx(static_cast<double>(home.x)));
    CHECK(gesture.rig() == before);

    Told told(gesture.board);
    REQUIRE(drag.drop());
    const core::BoardCell was = direct.board.board().nodes[node].cell;
    const core::BoardCell cell{.x = was.x, .y = was.y + 3};
    CHECK(gesture.rig().blocks[node - 1].at == cell);
    // Only where it stands changed: the cards moved, none was made again.
    core::Rig plain = gesture.rig();
    plain.blocks[node - 1].at.reset();
    CHECK(plain == before);
    CHECK(told.inserted + told.removed + told.reset == 0);
    sameAs(gesture, direct,
           core::placeRigBlock(*direct.score().song(), 0, direct.rig().id, idAt(direct.board, node),
                               cell),
           "Place block", before);
}

TEST_CASE("rig board: a card taken is open before the drag is, but in the free view",
          "[app][rig]") {
    Shown shown;
    const bool freeView = GENERATE(false, true);
    shown.editor.setFreeView(freeView);
    shown.editor.setOpenId(shown.idOf(1));
    app::RigBoardDrag drag;
    drag.setBoard(&shown.board);
    // What gives a drag up: another block opened under it.
    int stepped = 0;
    QObject::connect(&shown.editor, &RigEditor::historyStepping, [&] {
        CHECK_FALSE(drag.active());
        ++stepped;
    });
    const app::BoardPoint start = centreOf(shown.board, 3);
    REQUIRE(drag.begin(static_cast<qreal>(start.x), static_cast<qreal>(start.y)));
    CHECK(shown.editor.openId() == shown.idOf(freeView ? 1 : 3));
    CHECK(stepped == (freeView ? 0 : 1));
    // As the view does a turn later.
    if (!freeView) {
        shown.editor.setOpenId(shown.editor.currentId());
    }
    CHECK(stepped == (freeView ? 0 : 1));
}

TEST_CASE("rig board: a cell that is taken is refused, and a drop there does nothing",
          "[app][rig]") {
    Shown shown;
    const core::Rig before = shown.rig();
    app::RigBoardDrag drag;
    drag.setBoard(&shown.board);
    const app::BoardPoint start = centreOf(shown.board, 1);
    REQUIRE(drag.begin(static_cast<qreal>(start.x), static_cast<qreal>(start.y)));
    // The gap on the right of the third card's cell, off its cable.
    const app::BoardRect third = app::cardRect(shown.board.board(), shown.board.metrics(), 3);
    pointAt(drag, {.x = third.x + third.width + 10.0f, .y = third.y + 4.0f});
    CHECK(drag.refused());
    CHECK_FALSE(drag.allowed());
    CHECK(drag.cell().width() > 0.0);
    CHECK_FALSE(drag.drop());
    CHECK(shown.rig() == before);
}

TEST_CASE("rig board: a card dragged onto a cable is taken out and put there, onto the bar out",
          "[app][rig]") {
    {
        Shown gesture;
        Shown direct;
        const core::Rig before = gesture.rig();
        app::RigBoardDrag drag;
        drag.setBoard(&gesture.board);
        const app::BoardPoint start = centreOf(gesture.board, 1);
        REQUIRE(drag.begin(static_cast<qreal>(start.x), static_cast<qreal>(start.y)));
        constexpr std::size_t cable = 2;
        pointAt(drag, onCable(gesture.board, cable));
        CHECK(drag.allowed());
        CHECK(drag.lit() == static_cast<int>(cable));
        // Its own cables are where it is already.
        pointAt(drag, onCable(gesture.board, 0));
        CHECK_FALSE(drag.allowed());
        CHECK_FALSE(drag.refused());
        pointAt(drag, onCable(gesture.board, cable));
        REQUIRE(drag.drop());
        const app::BoardCable& wire = direct.board.board().cables[cable];
        sameAs(gesture, direct,
               core::moveRigBlockOntoCable(*direct.score().song(), 0, direct.rig().id,
                                           idAt(direct.board, 1), idAt(direct.board, wire.to),
                                           wire.cable),
               "Move block", before);
    }
    {
        Shown gesture;
        Shown direct;
        const core::Rig before = gesture.rig();
        app::RigBoardDrag drag;
        drag.setBoard(&gesture.board);
        const app::BoardPoint start = centreOf(gesture.board, 2);
        REQUIRE(drag.begin(static_cast<qreal>(start.x), static_cast<qreal>(start.y)));
        pointAt(drag, {.x = start.x, .y = start.y + 500.0f}, true);
        CHECK(drag.allowed());
        CHECK(drag.message().contains(QStringLiteral("remove")));
        REQUIRE(drag.drop());
        sameAs(
            gesture, direct,
            core::removeRigBlock(*direct.score().song(), 0, direct.rig().id, idAt(direct.board, 2)),
            "Remove block", before);
    }
}

TEST_CASE("rig board: Escape gives everything back", "[app][rig]") {
    Shown shown;
    const core::Rig before = shown.rig();
    const QString undo = shown.score().undoName();
    app::RigBoardDrag drag;
    drag.setBoard(&shown.board);
    const app::BoardPoint start = centreOf(shown.board, 1);
    REQUIRE(drag.begin(static_cast<qreal>(start.x), static_cast<qreal>(start.y)));
    pointAt(drag, onCable(shown.board, 2));
    REQUIRE(drag.allowed());
    drag.cancel();
    CHECK_FALSE(drag.active());
    CHECK(drag.lit() == -1);
    CHECK(drag.message().isEmpty());
    CHECK_FALSE(drag.drop());
    CHECK(shown.rig() == before);
    CHECK(shown.score().undoName() == undo);
    // The pointer let go after Escape does nothing either.
    pointAt(drag, onCable(shown.board, 2));
    CHECK_FALSE(drag.active());
}

TEST_CASE("rig board: an edit from elsewhere during a drag gives it up", "[app][rig]") {
    Shown shown;
    const std::size_t before = shown.rig().blocks.size();
    shown.editor.remove(2);
    app::RigBoardDrag drag;
    drag.setBoard(&shown.board);
    const app::BoardPoint start = centreOf(shown.board, 1);
    REQUIRE(drag.begin(static_cast<qreal>(start.x), static_cast<qreal>(start.y)));
    pointAt(drag, onCable(shown.board, 1));
    // Undo, or playback moving to another rig: the cards and cables are gone.
    shown.score().undo();
    CHECK(shown.rig().blocks.size() == before);
    CHECK_FALSE(drag.active());
    CHECK_FALSE(drag.drop());
    CHECK(shown.rig().blocks.size() == before);

    // A change that moves nothing (a switch) does not.
    REQUIRE(drag.begin(static_cast<qreal>(start.x), static_cast<qreal>(start.y)));
    shown.editor.setBypassed(0, true);
    CHECK(drag.active());
    drag.cancel();
}

TEST_CASE("rig board: a cable drawn from an output to an input adds a path", "[app][rig]") {
    Shown gesture;
    Shown direct;
    const core::Rig before = gesture.rig();
    app::RigBoardDrag drag;
    drag.setBoard(&gesture.board);
    const app::RigBoard& board = gesture.board.board();
    const app::BoardMetrics& metrics = gesture.board.metrics();
    // From the first block's output to the third block's input: a cable beside
    // the one that goes through the second.
    REQUIRE(board.blocks() >= 3);
    const app::BoardPoint out = app::outputPin(board, metrics, 1, 0);
    REQUIRE(drag.begin(static_cast<qreal>(out.x), static_cast<qreal>(out.y)));
    CHECK(drag.what() == QStringLiteral("wire"));
    CHECK(drag.drawing());
    const app::BoardPoint in = app::inputPin(board, metrics, 3, 0);
    pointAt(drag, in);
    CHECK(drag.hasPin());
    CHECK(drag.allowed());
    CHECK(drag.route().has_value());
    REQUIRE(drag.drop());
    core::RigCable cable = core::RigCable::ofBlock(idAt(direct.board, 1));
    sameAs(gesture, direct,
           core::connectRigBlocks(*direct.score().song(), 0, direct.rig().id, idAt(direct.board, 3),
                                  cable),
           "Connect blocks", before);
}

TEST_CASE("rig board: a fifth path, a loop and a block left unreached are refused", "[app][rig]") {
    {
        // Four paths side by side: a fifth is refused, naming the reason.
        Fan fan(4, false);
        const core::Rig before = fan.rig();
        app::RigBoardDrag drag;
        drag.setBoard(&fan.board);
        const app::RigBoard& board = fan.board.board();
        const app::BoardMetrics& metrics = fan.board.metrics();
        const app::BoardPoint out = app::outputPin(board, metrics, app::RigBoard::input(), 0);
        REQUIRE(drag.begin(static_cast<qreal>(out.x), static_cast<qreal>(out.y)));
        pointAt(drag, app::inputPin(board, metrics, 6, 0));
        CHECK(drag.refused());
        CHECK_FALSE(drag.allowed());
        CHECK(drag.message().contains(QStringLiteral("paths")));
        CHECK_FALSE(drag.drop());
        CHECK(fan.rig() == before);
    }
    {
        // From the mix back to a block that feeds it: a loop.
        Fan fan(3, true);
        const core::Rig before = fan.rig();
        app::RigBoardDrag drag;
        drag.setBoard(&fan.board);
        const app::RigBoard& board = fan.board.board();
        const app::BoardMetrics& metrics = fan.board.metrics();
        const app::BoardPoint out = app::outputPin(board, metrics, 4, 0);
        REQUIRE(drag.begin(static_cast<qreal>(out.x), static_cast<qreal>(out.y)));
        pointAt(drag, app::inputPin(board, metrics, 1, 0));
        CHECK(drag.refused());
        CHECK(drag.message().contains(QStringLiteral("loop")));
        CHECK_FALSE(drag.drop());
        // To the rig's output: no cable of its own.
        REQUIRE(drag.begin(static_cast<qreal>(out.x), static_cast<qreal>(out.y)));
        pointAt(drag, centreOf(fan.board, board.output()));
        CHECK(drag.refused());
        CHECK_FALSE(drag.drop());
        CHECK(fan.rig() == before);
    }
}

TEST_CASE("rig board: a cable taken by its end moves, goes, or is refused", "[app][rig]") {
    {
        // A mix has a free input: the cable into its third moves to its fourth.
        Fan gesture(3, true);
        Fan direct(3, true);
        const core::Rig before = gesture.rig();
        app::RigBoardDrag drag;
        drag.setBoard(&gesture.board);
        const app::RigBoard& board = gesture.board.board();
        const app::BoardMetrics& metrics = gesture.board.metrics();
        const app::BoardPoint pin = app::inputPin(board, metrics, 4, 2);
        REQUIRE(drag.begin(static_cast<qreal>(pin.x), static_cast<qreal>(pin.y)));
        CHECK(drag.what() == QStringLiteral("cable"));
        // Dropped on nothing, the cable goes: block 3 would reach no output.
        pointAt(drag, {.x = pin.x + 40.0f, .y = pin.y + 300.0f});
        CHECK(drag.refused());
        CHECK_FALSE(drag.drop());
        REQUIRE(drag.begin(static_cast<qreal>(pin.x), static_cast<qreal>(pin.y)));
        pointAt(drag, app::inputPin(board, metrics, 4, 3));
        CHECK(drag.allowed());
        CHECK(drag.hasPin());
        REQUIRE(drag.drop());
        const core::RigCable cable{.from = 3, .fromPort = 0, .toPort = 2};
        sameAs(gesture, direct,
               core::moveRigCableTarget(*direct.score().song(), 0, direct.rig().id, 4, cable, 4, 3),
               "Move cable", before);
    }
    {
        // A cable that a block has another of goes when dropped on nothing.
        Fan gesture(3, true);
        Fan direct(3, true);
        const core::Rig before = gesture.rig();
        app::RigBoardDrag drag;
        drag.setBoard(&gesture.board);
        const app::RigBoard& board = gesture.board.board();
        const app::BoardMetrics& metrics = gesture.board.metrics();
        // The last block takes the mix and the rig's input at one pin: the
        // cable that was put there last is the one taken.
        const app::BoardPoint pin = app::inputPin(board, metrics, 5, 0);
        REQUIRE(drag.begin(static_cast<qreal>(pin.x), static_cast<qreal>(pin.y)));
        pointAt(drag, {.x = pin.x + 40.0f, .y = pin.y + 300.0f});
        CHECK(drag.allowed());
        CHECK(drag.message().contains(QStringLiteral("cable")));
        REQUIRE(drag.drop());
        CHECK(core::cablesInto(gesture.rig(), gesture.rig().blocks.size() - 1).size() == 1);
        sameAs(gesture, direct,
               core::removeRigCable(*direct.score().song(), 0, direct.rig().id, 5,
                                    core::RigCable::ofInput()),
               "Remove cable", before);
    }
    {
        // A block with one cable keeps it: refused, with what to do instead.
        Shown shown;
        const core::Rig before = shown.rig();
        app::RigBoardDrag drag;
        drag.setBoard(&shown.board);
        const app::BoardPoint pin = app::inputPin(shown.board.board(), shown.board.metrics(), 2, 0);
        REQUIRE(drag.begin(static_cast<qreal>(pin.x), static_cast<qreal>(pin.y)));
        pointAt(drag, {.x = pin.x, .y = pin.y + 300.0f});
        CHECK(drag.refused());
        CHECK(drag.message().contains(QStringLiteral("at least one cable")));
        CHECK(drag.message().contains(QStringLiteral("take the block out")));
        CHECK_FALSE(drag.drop());
        CHECK(shown.rig() == before);
    }
}

TEST_CASE("rig board: a cable drawn to an earlier block reorders the list when it may",
          "[app][rig]") {
    Fan gesture(3, true);
    Fan direct(3, true);
    const core::Rig before = gesture.rig();
    app::RigBoardDrag drag;
    drag.setBoard(&gesture.board);
    const app::RigBoard& board = gesture.board.board();
    const app::BoardMetrics& metrics = gesture.board.metrics();
    // From the third path's output into the first path's input: they do not
    // depend on each other, so the first goes behind the third.
    const app::BoardPoint out = app::outputPin(board, metrics, 3, 0);
    REQUIRE(drag.begin(static_cast<qreal>(out.x), static_cast<qreal>(out.y)));
    pointAt(drag, app::inputPin(board, metrics, 1, 0));
    CHECK(drag.allowed());
    REQUIRE(drag.drop());
    sameAs(gesture, direct,
           core::connectRigBlocks(*direct.score().song(), 0, direct.rig().id, 1,
                                  core::RigCable::ofBlock(3)),
           "Connect blocks", before);
}

TEST_CASE("rig board: the commands of Sound > Rig make the edits the gestures make", "[app][rig]") {
    {
        // After the block chosen, last with none, after the input for the input.
        Shown shown;
        const core::Rig before = shown.rig();
        shown.editor.setCurrent(0);
        REQUIRE(shown.editor.addAfterCurrent(QStringLiteral("overdrive")));
        CHECK(shown.score().undoName() == app::ScoreDocument::tr("Add block"));
        CHECK(shown.rig().blocks[1].effect.kind == core::EffectKind::Overdrive);
        CHECK(shown.editor.current() == 1); // the block added is the current one
        shown.score().undo();
        CHECK(shown.rig() == before);
        shown.editor.setCurrent(-1);
        REQUIRE(shown.editor.addAfterCurrent(QStringLiteral("delay")));
        CHECK(shown.rig().blocks.back().effect.kind == core::EffectKind::Delay);
        shown.score().undo();
        REQUIRE(shown.editor.addAfter(QStringLiteral("overdrive"), -1));
        CHECK(shown.rig().blocks.front().effect.kind == core::EffectKind::Overdrive);
        shown.score().undo();
        CHECK_FALSE(shown.editor.addAfterCurrent(QStringLiteral("no-such-kind")));
        CHECK(shown.rig() == before);
    }
    {
        Fan fan(3, true);
        const core::Rig before = fan.rig();
        // The blocks the third path may feed: the first and second paths' blocks
        // (the order is reshuffled), the utility after the mix, which it does
        // not feed yet; not the mix it feeds already.
        fan.editor.setCurrent(2);
        const QVariantList targets = fan.editor.connectTargets();
        REQUIRE_FALSE(targets.isEmpty());
        for (const QVariant& target : targets) {
            CHECK(target.toMap().value(QStringLiteral("row")).toInt() != 2);
            CHECK_FALSE(target.toMap().value(QStringLiteral("name")).toString().isEmpty());
        }
        const auto rows = [&] {
            std::vector<int> found;
            for (const QVariant& target : fan.editor.connectTargets()) {
                found.push_back(target.toMap().value(QStringLiteral("row")).toInt());
            }
            return found;
        }();
        CHECK(std::ranges::find(rows, 2) == rows.end()); // not itself
        CHECK(std::ranges::find(rows, 4) != rows.end());
        REQUIRE(fan.editor.connectCurrentTo(4));
        CHECK(fan.score().undoName() == app::ScoreDocument::tr("Connect blocks"));
        fan.score().undo();
        CHECK(fan.rig() == before);
        fan.editor.setCurrent(-1);
        CHECK_FALSE(fan.editor.addPathAroundCurrent());
        CHECK(fan.editor.connectTargets().isEmpty());
    }
    {
        // A path beside the block chosen: a split before it and a mix after it.
        Shown shown;
        const core::Rig before = shown.rig();
        shown.editor.setCurrent(1);
        REQUIRE(shown.editor.addPathAroundCurrent());
        CHECK(shown.score().undoName() == app::ScoreDocument::tr("Add path"));
        CHECK(shown.rig().blocks.size() == before.blocks.size() + 2);
        shown.score().undo();
        CHECK(shown.rig() == before);
    }
}

TEST_CASE("rig board: the bar offers every kind a rig can be given, by category", "[app][rig]") {
    const QVariantList kinds = RigBoardModel::blockKinds();
    CHECK(kinds.size() >= 20);
    int previous = -1;
    for (const QVariant& entry : kinds) {
        const QVariantMap kind = entry.toMap();
        const QString name = kind.value(QStringLiteral("kind")).toString();
        // A split and a mix come with a path, as a whole.
        CHECK(name != QStringLiteral("split"));
        CHECK(name != QStringLiteral("mix"));
        CHECK_FALSE(kind.value(QStringLiteral("name")).toString().isEmpty());
        const int category = kind.value(QStringLiteral("category")).toInt();
        CHECK(category >= previous);
        previous = category;
    }
    CHECK(RigBoardModel::categoryNames().size() == static_cast<qsizetype>(app::kBoardCategories));
    CHECK(RigEditor::blockCategories().size() == static_cast<qsizetype>(app::kBoardCategories));

    // Enter on the bar adds after the card the cursor is on.
    Shown shown;
    REQUIRE(shown.board.select(1));
    REQUIRE(shown.board.addAfterCursor(QStringLiteral("overdrive")));
    CHECK(shown.rig().blocks[1].effect.kind == core::EffectKind::Overdrive);
    CHECK(shown.board.cursor() == 2);
}

TEST_CASE("rig board: the cables in a drag's hand are written over the same node", "[app][rig]") {
    Fan fan(3, true);
    app::RigBoardDrag drag;
    drag.setBoard(&fan.board);
    DrawnCables cables;
    cables.setBoard(&fan.board);
    cables.setDrag(&drag);
    std::unique_ptr<QSGNode> node(cables.draw());
    REQUIRE(node != nullptr);
    const int count = verticesOf(node.get());
    const app::RigBoard& board = fan.board.board();
    const app::BoardMetrics& metrics = fan.board.metrics();
    const app::BoardPoint out = app::outputPin(board, metrics, 1, 0);
    REQUIRE(drag.begin(static_cast<qreal>(out.x), static_cast<qreal>(out.y)));
    pointAt(drag, {.x = out.x + 30.0f, .y = out.y + 40.0f});
    CHECK(cables.draw(node.get()) == node.get());
    // The cable in the hand adds its vertices; written again as it moves, the
    // geometry is not allocated again.
    CHECK(verticesOf(node.get()) > count);
    const void* data = static_cast<const QSGGeometryNode*>(node.get())->geometry()->vertexData();
    const int writes = cables.vertexWrites();
    const int allocations = cables.allocations();
    // Moves that change how many vertices the cable in the hand takes (near and
    // far, up and down) write into the room the node has: nothing is allocated.
    std::set<int> counts;
    for (int i = 0; i < 24; ++i) {
        const float far = static_cast<float>((i % 6) * 40);
        const float up = (i % 2 == 0) ? 40.0f : -60.0f - static_cast<float>(i);
        pointAt(drag, {.x = out.x + 10.0f + far, .y = out.y + up});
        CHECK(cables.draw(node.get()) == node.get());
        counts.insert(verticesOf(node.get()));
    }
    CHECK(counts.size() > 1);
    CHECK(cables.nodesMade() == 1);
    CHECK(cables.vertexWrites() == writes + 24);
    CHECK(cables.allocations() == allocations);
    CHECK(static_cast<const QSGGeometryNode*>(node.get())->geometry()->vertexData() == data);
    drag.cancel();
    CHECK(cables.draw(node.get()) == node.get());
    CHECK(verticesOf(node.get()) == count);
}

TEST_CASE("rig board: the cable into the rig's output is taken by its end, and goes nowhere else",
          "[app][rig]") {
    Shown shown;
    const core::Rig before = shown.rig();
    app::RigBoardDrag drag;
    drag.setBoard(&shown.board);
    const app::RigBoard& board = shown.board.board();
    const app::BoardMetrics& metrics = shown.board.metrics();
    const app::BoardPoint pin = app::inputPin(board, metrics, board.output(), 0);
    REQUIRE(drag.begin(static_cast<qreal>(pin.x), static_cast<qreal>(pin.y)));
    CHECK(drag.what() == QStringLiteral("cable"));
    CHECK(drag.drawing());
    // On the first block's input: every block feeds the last, so it would be a loop.
    pointAt(drag, app::inputPin(board, metrics, 1, 0));
    CHECK(drag.refused());
    CHECK(drag.message().contains(QStringLiteral("loop")));
    // On nothing: the output keeps a cable, and says why.
    pointAt(drag, {.x = pin.x + 40.0f, .y = pin.y + 300.0f});
    CHECK(drag.refused());
    CHECK(drag.message().contains(QStringLiteral("output must take a cable")));
    CHECK_FALSE(drag.drop());
    CHECK(shown.rig() == before);
    // Back on the output where it was: nothing to do, nothing refused.
    REQUIRE(drag.begin(static_cast<qreal>(pin.x), static_cast<qreal>(pin.y)));
    pointAt(drag, {.x = pin.x - 1.0f, .y = pin.y});
    CHECK_FALSE(drag.refused());
    CHECK_FALSE(drag.drop());
}

TEST_CASE("rig board: several blocks chosen together get a path around them", "[app][rig]") {
    Shown shown;
    const core::Rig before = shown.rig();
    REQUIRE(before.blocks.size() >= 3);
    // Shift+click and Shift+arrows keep where the choice was.
    REQUIRE(shown.board.select(1));
    CHECK(shown.editor.rangeFrom() == -1);
    REQUIRE(shown.board.extend(3));
    CHECK(shown.editor.rangeFrom() == 0);
    CHECK(shown.editor.rangeTo() == 2);
    CHECK_FALSE(shown.flag(0, RigBoardModel::InRangeRole));
    CHECK(shown.flag(1, RigBoardModel::InRangeRole));
    CHECK(shown.flag(2, RigBoardModel::InRangeRole));
    CHECK(shown.flag(3, RigBoardModel::InRangeRole));
    CHECK_FALSE(shown.flag(4, RigBoardModel::InRangeRole));
    // An end is no block: it does not join.
    CHECK_FALSE(shown.board.extend(0));
    // Plain choosing gives the range up; extending by arrow takes it up again.
    REQUIRE(shown.board.select(2));
    CHECK(shown.editor.rangeFrom() == -1);
    CHECK_FALSE(shown.flag(1, RigBoardModel::InRangeRole));
    REQUIRE(shown.board.select(1));
    REQUIRE(shown.board.extendStep(1));
    CHECK(shown.editor.rangeFrom() == 0);
    CHECK(shown.editor.rangeTo() == 1);
    REQUIRE(shown.board.extendStep(1));
    CHECK(shown.editor.rangeTo() == 2);
    // The path goes around all three, as one step that one undo takes back.
    REQUIRE(shown.editor.addPathAroundCurrent());
    CHECK(shown.score().undoName() == app::ScoreDocument::tr("Add path"));
    CHECK(shown.rig().blocks.size() == before.blocks.size() + 2);
    CHECK(core::rigPaths(shown.rig()) == 2);
    CHECK(shown.editor.rangeFrom() == -1);
    shown.score().undo();
    CHECK(shown.rig() == before);
}
