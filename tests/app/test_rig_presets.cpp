// SPDX-License-Identifier: AGPL-3.0-or-later
// Presets, A/B and the player's own defaults for a rig's blocks (ADR-0441,
// slice 23; ADR-0457): the same store and header as a chain's effects, a
// block's values written as one step of the rig, A/B kept by the editor for
// the rig it is in, and a block made from the player's own default for its
// kind in one "Add block".
#include <ghostnote/core/effect_macros.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/preset_file.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>

#include "effect_preset_store.hpp"
#include "rig_editor.hpp"
#include "rig_strip.hpp"
#include "score_document.hpp"
#include "songs_to_edit.hpp"
#include <QObject>
#include <QString>
#include <QTemporaryDir>
#include <QVariant>
#include <QVariantList>
#include <QVariantMap>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace {

using ghostnote::app::EffectPresetStore;
using ghostnote::app::RigEditor;
using ghostnote::app::ScoreDocument;
using ghostnote::app::StripSection;
using ghostnote::app::testing::SongToEdit;
using ghostnote::core::Effect;
using ghostnote::core::EffectKind;
using Comp = ghostnote::core::CompressorParameter;
namespace core = ghostnote::core;

// The rig's block `id`.
const core::RigBlock& blockOf(const ScoreDocument& score, int id) {
    const core::Rig& rig = score.song()->track(0).rigs().front();
    const core::RigBlock* block = rig.find(static_cast<core::RigBlockId>(id));
    REQUIRE(block != nullptr);
    return *block;
}

int rowTitled(const QVariantList& rows, const QString& title) {
    for (const QVariant& row : rows) {
        if (row.toMap().value(QStringLiteral("title")).toString() == title) {
            return row.toMap().value(QStringLiteral("row")).toInt();
        }
    }
    return -1;
}

// A track with the "crunch" rig, its presets read from a folder of its own,
// and a block of `kind` added and open.
struct Fixture {
    QTemporaryDir folder;
    EffectPresetStore store{std::filesystem::path(folder.path().toStdString())};
    SongToEdit song{"new"};
    RigEditor editor;
    int block = 0;

    Fixture() {
        editor.setPresetStore(&store);
        editor.setDocument(&song.score);
        REQUIRE(editor.loadBuiltin(QStringLiteral("crunch")));
    }
    ScoreDocument& score() { return song.score; }
    // Adds a block of `kind` and opens it.
    int addBlock(const QString& kind) {
        REQUIRE(editor.add(kind, static_cast<int>(StripSection::Pedals)));
        block = editor.currentId();
        editor.setOpenId(block);
        REQUIRE(editor.openId() == block);
        return block;
    }
};

} // namespace

TEST_CASE("rig presets: a block's header offers presets, A/B and the own default",
          "[app][rig][presets]") {
    Fixture f;
    CHECK(f.editor.presetsOffered());
    CHECK(f.editor.defaultsOffered());
    f.addBlock(QStringLiteral("compressor"));
    // Ghostnote's presets of the kind, as a chain's effect has them.
    const QVariantList rows = f.editor.presetList();
    CHECK(rowTitled(rows, QStringLiteral("Gentle glue")) > 0);
    CHECK(f.editor.abSide() == QStringLiteral("A"));
    CHECK_FALSE(f.editor.openHasDefault());
}

TEST_CASE("rig presets: heard while moving, chosen as one step of the rig", "[app][rig][presets]") {
    Fixture f;
    const int id = f.addBlock(QStringLiteral("compressor"));
    const QString before = f.score().undoName();
    const QVariantList rows = f.editor.presetList();
    const int glue = rowTitled(rows, QStringLiteral("Gentle glue"));
    REQUIRE(glue >= 0);
    int held = 0;
    QObject::connect(&f.score(), &ScoreDocument::rigPreviewed,
                     [&] { held = f.score().rigPreview().value ? 1 : 0; });

    // Heard: the player holds values, the song and its history are untouched.
    CHECK(f.editor.previewPreset(glue));
    CHECK(held == 1);
    CHECK(f.score().undoName() == before);
    CHECK(blockOf(f.score(), id).effect.values == Effect::of(EffectKind::Compressor).values);
    // Left without choosing: every held value is let go.
    f.editor.endPresetPreview();
    CHECK(held == 0);

    // Chosen: one "Apply preset", every value as the file has it.
    f.editor.previewPreset(glue);
    CHECK(f.editor.choosePreset(glue));
    CHECK(held == 0);
    CHECK(f.score().undoName() == ScoreDocument::tr("Apply preset"));
    CHECK(blockOf(f.score(), id).effect.values != Effect::of(EffectKind::Compressor).values);
    CHECK(f.editor.openPreset() == QStringLiteral("Gentle glue"));
    CHECK_FALSE(f.editor.openPresetEdited());
    f.editor.commit(static_cast<int>(Comp::kRatio), 6.0);
    CHECK(f.editor.openPresetEdited());
    f.score().undo();
    f.score().undo();
    CHECK(blockOf(f.score(), id).effect.values == Effect::of(EffectKind::Compressor).values);
    CHECK(f.score().undoName() == before);
}

TEST_CASE("rig presets: A/B swaps a block's two settings as one step, kept for its rig",
          "[app][rig][presets]") {
    Fixture f;
    const int id = f.addBlock(QStringLiteral("compressor"));
    const auto threshold = [&] {
        return blockOf(f.score(), id).effect.values[Comp::kThreshold];
    };
    const QString before = f.score().undoName();

    f.editor.switchAB(); // the first keeps the values as both: no step
    CHECK(f.editor.abSide() == QStringLiteral("B"));
    CHECK(f.score().undoName() == before);
    f.editor.commit(static_cast<int>(Comp::kThreshold), -40.0); // B
    f.editor.switchAB();
    CHECK(f.editor.abSide() == QStringLiteral("A"));
    CHECK(threshold() == -18.0);
    CHECK(f.score().undoName() == ScoreDocument::tr("Change effect"));
    f.editor.switchAB();
    CHECK(threshold() == -40.0);

    // Copy B to A: switching moves nothing then.
    f.editor.copyAB();
    f.editor.switchAB();
    CHECK(threshold() == -40.0);

    // Another block has its own; another song forgets it all.
    const int other = f.addBlock(QStringLiteral("compressor"));
    CHECK(f.editor.abSide() == QStringLiteral("A"));
    f.editor.setOpenId(id);
    CHECK(f.editor.abSide() == QStringLiteral("A")); // after the copy and a switch, A again
    CHECK(other != id);
    f.score().newSong(QStringLiteral("electric-guitar"));
    REQUIRE(f.song.laidOut());
    REQUIRE(f.editor.loadBuiltin(QStringLiteral("crunch")));
    f.addBlock(QStringLiteral("compressor"));
    CHECK(f.editor.abSide() == QStringLiteral("A"));
    CHECK(f.editor.openPreset().isEmpty());
}

TEST_CASE("rig presets: a kind only a rig holds has presets of the player's too",
          "[app][rig][presets]") {
    Fixture f;
    const int id = f.addBlock(QStringLiteral("gate"));
    CHECK(f.editor.savePresetAs(QStringLiteral("Tight"), QStringLiteral("metal")));
    f.editor.commit(static_cast<int>(core::GateParameter::kThreshold), -50.0);
    const QVariantList rows = f.editor.presetList();
    const int tight = rowTitled(rows, QStringLiteral("Tight"));
    REQUIRE(tight >= 0);
    CHECK(f.editor.openPresetEdited());
    CHECK(f.editor.choosePreset(tight));
    CHECK_FALSE(f.editor.openPresetEdited());
    CHECK(blockOf(f.score(), id).effect.kind == EffectKind::Gate);
}

TEST_CASE("rig presets: a block of a kind starts from the player's own default",
          "[app][rig][presets]") {
    Fixture f;
    const int first = f.addBlock(QStringLiteral("compressor"));
    f.editor.commit(static_cast<int>(Comp::kThreshold), -33.0);
    // Made the default: a file tagged "default", listed among the player's.
    CHECK(f.editor.saveDefault());
    CHECK(f.editor.openHasDefault());
    CHECK(f.store.defaultOf(EffectKind::Compressor).has_value());
    CHECK(f.store.playerCount() == 1);
    // Written over, not twice.
    f.editor.commit(static_cast<int>(Comp::kThreshold), -35.0);
    CHECK(f.editor.saveDefault());
    CHECK(f.store.playerCount() == 1);

    // A new block of the kind is made from it, in one step.
    const std::size_t blocks = f.score().song()->track(0).rigs().front().blocks.size();
    const int second = f.addBlock(QStringLiteral("compressor"));
    CHECK(f.score().undoName() == ScoreDocument::tr("Add block"));
    CHECK(blockOf(f.score(), second).effect.values[Comp::kThreshold] == -35.0);
    f.score().undo();
    CHECK(f.score().song()->track(0).rigs().front().blocks.size() == blocks);
    CHECK(blockOf(f.score(), first).effect.values[Comp::kThreshold] == -35.0);
    // Another kind keeps its own.
    f.editor.add(QStringLiteral("gate"), static_cast<int>(StripSection::Pedals));
    CHECK(blockOf(f.score(), f.editor.currentId()).effect.values ==
          Effect::of(EffectKind::Gate).values);

    // Given up: a new block is made from the kind's own values again.
    f.editor.setOpenId(first);
    CHECK(f.editor.clearDefault());
    CHECK_FALSE(f.editor.openHasDefault());
    CHECK_FALSE(f.editor.clearDefault());
    CHECK(f.store.playerCount() == 0);
    const int third = f.addBlock(QStringLiteral("compressor"));
    CHECK(blockOf(f.score(), third).effect.values == Effect::of(EffectKind::Compressor).values);
}

TEST_CASE("rig presets: A/B takes the macros that move the block with it", "[app][rig][presets]") {
    Fixture f;
    const int amp = f.editor.surfaceTarget(QStringLiteral("amp"));
    REQUIRE(amp > 0);
    // As the rig has it, then in a snapshot, which holds macros of its own.
    if (GENERATE(false, true)) {
        const core::Rig& rig = f.score().song()->track(0).rigs().front();
        REQUIRE_FALSE(rig.snapshots.empty());
        f.editor.pickSnapshot(rig.snapshots.front().slot);
    }
    f.editor.setOpenId(amp);
    REQUIRE(f.editor.openId() == amp);
    const core::Rig before = f.score().song()->track(0).rigs().front();
    const auto rig = [&]() -> const core::Rig& {
        return f.score().song()->track(0).rigs().front();
    };
    const auto moves = std::ranges::find_if(before.macros, [amp](const core::RigMacro& macro) {
        return std::ranges::contains(macro.targets, static_cast<core::RigBlockId>(amp),
                                     &core::MacroTarget::block);
    });
    REQUIRE(moves != before.macros.end());
    const QVariantList asA = f.editor.openValues();

    f.editor.switchAB(); // B, as A until something moves
    f.editor.commitRigKnob(QStringLiteral("macro"), moves->slot, 0.93);
    const QVariantList asB = f.editor.openValues();
    REQUIRE(asB != asA);
    const core::Rig turned = rig();

    f.editor.switchAB();
    CHECK(f.editor.abSide() == QStringLiteral("A"));
    CHECK(f.editor.openValues() == asA);
    CHECK(f.score().undoName() == ScoreDocument::tr("Change effect"));
    f.editor.switchAB();
    CHECK(f.editor.openValues() == asB);

    // One step each, the setting in force with it.
    f.score().undo();
    CHECK(f.editor.abSide() == QStringLiteral("A"));
    CHECK(f.editor.openValues() == asA);
    f.score().undo();
    CHECK(f.editor.abSide() == QStringLiteral("B"));
    CHECK(rig() == turned);
}

TEST_CASE("rig presets: another rig starts with settings of its own", "[app][rig][presets]") {
    Fixture f;
    const int amp = f.editor.surfaceTarget(QStringLiteral("amp"));
    f.editor.setOpenId(amp);
    f.editor.switchAB();
    REQUIRE(f.editor.isOnB(amp));
    // The rig that takes its place has an amp of the same number.
    core::Rig next = f.score().song()->track(0).rigs().front();
    next.name = "Next";
    REQUIRE(f.editor.chooseRig(std::move(next)).has_value());
    REQUIRE(f.editor.surfaceTarget(QStringLiteral("amp")) == amp);
    CHECK_FALSE(f.editor.isOnB(amp));
    f.editor.setOpenId(amp);
    CHECK(f.editor.abSide() == QStringLiteral("A"));
}
