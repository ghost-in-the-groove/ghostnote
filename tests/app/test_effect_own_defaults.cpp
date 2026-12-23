// SPDX-License-Identifier: AGPL-3.0-or-later
// The player's own default for a kind of effect (ADR-0457), in a chain as in
// a rig: kept from the presets popup, an effect of the kind added starts from
// it in the same "Add effect", and Reset goes back to it, for every value or
// a section, one "Reset effect" (a rig's block, "Reset block"). Also what
// each edit of an effect is on the undo stack: one step.
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/preset_file.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>

#include "effect_chain_editor.hpp"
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

#include <cstddef>
#include <filesystem>
#include <vector>

namespace {

using ghostnote::app::EffectChainEditor;
using ghostnote::app::EffectPresetStore;
using ghostnote::app::RigEditor;
using ghostnote::app::ScoreDocument;
using ghostnote::app::StripSection;
using ghostnote::app::testing::SongToEdit;
using ghostnote::core::ChainPlace;
using ghostnote::core::Effect;
using ghostnote::core::EffectKind;
using Comp = ghostnote::core::CompressorParameter;
namespace core = ghostnote::core;

constexpr int kThreshold = static_cast<int>(Comp::kThreshold);
constexpr int kRatio = static_cast<int>(Comp::kRatio);

const std::vector<Effect>& trackChain(const ScoreDocument& score) {
    return score.song()->effects(ChainPlace::ofTrack(0));
}

// A chain with a compressor open, its presets read from a folder of its own.
struct ChainFixture {
    QTemporaryDir folder;
    EffectPresetStore store{std::filesystem::path(folder.path().toStdString())};
    SongToEdit song{"new"};
    EffectChainEditor chain;

    ChainFixture() {
        chain.setPresetStore(&store);
        chain.setDocument(&song.score);
        REQUIRE(chain.add(QStringLiteral("compressor")));
        chain.setOpenId(chain.currentId());
        REQUIRE(chain.open() == 0);
    }
    ScoreDocument& score() { return song.score; }
    // The open effect's value `parameter`.
    double value(int parameter) const {
        return trackChain(song.score)[static_cast<std::size_t>(chain.open())]
            .values[static_cast<std::size_t>(parameter)];
    }
};

// The section of the open effect holding parameter `parameter`.
int sectionOf(const EffectChainEditor& chain, int parameter) {
    const QVariantList sections = chain.openSections();
    for (int s = 0; s < sections.size(); ++s) {
        for (const QVariant& each :
             sections[s].toMap().value(QStringLiteral("parameters")).toList()) {
            if (each.toMap().value(QStringLiteral("place")).toInt() == parameter) {
                return s;
            }
        }
    }
    return -1;
}

} // namespace

TEST_CASE("own defaults: a chain's effect has them in its header", "[app][effects][presets]") {
    ChainFixture f;
    CHECK(f.chain.defaultsOffered());
    CHECK_FALSE(f.chain.openHasDefault());
    CHECK_FALSE(f.chain.clearDefault());
    f.chain.commit(kThreshold, -33.0);
    CHECK(f.chain.saveDefault());
    CHECK(f.chain.openHasDefault());
    CHECK(f.store.defaultOf(EffectKind::Compressor).has_value());
    // The player's own default is a preset of theirs tagged "default": one file.
    CHECK(f.store.playerCount() == 1);
    f.chain.commit(kThreshold, -35.0);
    CHECK(f.chain.saveDefault());
    CHECK(f.store.playerCount() == 1);
    CHECK(f.chain.clearDefault());
    CHECK_FALSE(f.chain.openHasDefault());
    CHECK(f.store.playerCount() == 0);
}

TEST_CASE("own defaults: an effect added starts from them in the same step",
          "[app][effects][presets]") {
    ChainFixture f;
    f.chain.commit(kThreshold, -33.0);
    f.chain.commit(kRatio, 8.0);
    REQUIRE(f.chain.saveDefault());

    REQUIRE(f.chain.add(QStringLiteral("compressor")));
    CHECK(f.score().undoName() == ScoreDocument::tr("Add effect"));
    REQUIRE(trackChain(f.score()).size() == 2);
    CHECK(trackChain(f.score())[1].values[Comp::kThreshold] == -33.0);
    CHECK(trackChain(f.score())[1].values[Comp::kRatio] == 8.0);
    // One step: undone, the chain is as it was.
    f.score().undo();
    CHECK(trackChain(f.score()).size() == 1);

    // Another kind keeps its own values.
    REQUIRE(f.chain.add(QStringLiteral("limiter")));
    CHECK(trackChain(f.score()).back().values == Effect::of(EffectKind::Limiter).values);

    // Given up, the kind's own values again.
    f.chain.setOpenId(static_cast<int>(trackChain(f.score())[0].id));
    REQUIRE(f.chain.clearDefault());
    REQUIRE(f.chain.add(QStringLiteral("compressor")));
    CHECK(trackChain(f.score()).back().values == Effect::of(EffectKind::Compressor).values);
}

TEST_CASE("own defaults: Reset goes back to them, every value or a section, one step",
          "[app][effects][presets]") {
    ChainFixture f;
    f.chain.commit(kThreshold, -33.0);
    f.chain.commit(kRatio, 8.0);
    REQUIRE(f.chain.saveDefault());
    // At its own default, Reset has nothing to do.
    CHECK(f.chain.openAtDefaults());

    f.chain.commit(kThreshold, -10.0);
    f.chain.commit(kRatio, 2.0);
    CHECK_FALSE(f.chain.openAtDefaults());
    f.chain.resetOpen();
    CHECK(f.score().undoName() == ScoreDocument::tr("Reset effect"));
    CHECK(f.value(kThreshold) == -33.0);
    CHECK(f.value(kRatio) == 8.0);
    CHECK(f.chain.openAtDefaults());
    // One step: undone, the values before it are back.
    f.score().undo();
    CHECK(f.value(kThreshold) == -10.0);
    CHECK(f.value(kRatio) == 2.0);

    // A section: only its values go back.
    const int section = sectionOf(f.chain, kThreshold);
    REQUIRE(section >= 0);
    CHECK_FALSE(f.chain.sectionAtDefaults(section));
    f.chain.resetSection(section);
    CHECK(f.chain.sectionAtDefaults(section));
    CHECK(f.value(kThreshold) == -33.0);
    if (sectionOf(f.chain, kRatio) != section) {
        CHECK(f.value(kRatio) == 2.0);
    }

    // The default given up, Reset goes back to the kind's own values, and the
    // effect, which stood at the old default, is not at them.
    REQUIRE(f.chain.clearDefault());
    CHECK_FALSE(f.chain.openAtDefaults());
    f.chain.resetOpen();
    CHECK(trackChain(f.score())[0].values == Effect::of(EffectKind::Compressor).values);
    CHECK(f.chain.openAtDefaults());
}

TEST_CASE("own defaults: a default of another kind or another effect leaves a reset alone",
          "[app][effects][presets]") {
    ChainFixture f;
    REQUIRE(f.chain.add(QStringLiteral("limiter")));
    const int limiterId = static_cast<int>(trackChain(f.score())[1].id);
    f.chain.setOpenId(limiterId);
    REQUIRE(f.chain.open() == 1);
    REQUIRE(f.chain.saveDefault());
    // The compressor has none: its reset goes to the kind's own values.
    f.chain.setOpenId(static_cast<int>(trackChain(f.score())[0].id));
    CHECK_FALSE(f.chain.openHasDefault());
    f.chain.commit(kThreshold, -10.0);
    f.chain.resetOpen();
    CHECK(trackChain(f.score())[0].values == Effect::of(EffectKind::Compressor).values);
}

TEST_CASE("own defaults: in a rig's block, Reset and adding go the same way",
          "[app][rig][effects][presets]") {
    QTemporaryDir folder;
    EffectPresetStore store{std::filesystem::path(folder.path().toStdString())};
    SongToEdit song("new");
    RigEditor editor;
    editor.setPresetStore(&store);
    editor.setDocument(&song.score);
    REQUIRE(editor.loadBuiltin(QStringLiteral("crunch")));
    REQUIRE(editor.add(QStringLiteral("compressor"), static_cast<int>(StripSection::Pedals)));
    const int first = editor.currentId();
    editor.setOpenId(first);
    const auto block = [&](int id) -> const core::Effect& {
        const core::Rig& rig = song.score.song()->track(0).rigs().front();
        const core::RigBlock* found = rig.find(static_cast<core::RigBlockId>(id));
        REQUIRE(found != nullptr);
        return found->effect;
    };

    editor.commit(kThreshold, -33.0);
    REQUIRE(editor.saveDefault());
    editor.commit(kThreshold, -10.0);
    CHECK_FALSE(editor.openAtDefaults());
    editor.resetOpen();
    CHECK(song.score.undoName() == ScoreDocument::tr("Reset block"));
    CHECK(block(first).values[Comp::kThreshold] == -33.0);
    CHECK(editor.openAtDefaults());

    REQUIRE(editor.add(QStringLiteral("compressor"), static_cast<int>(StripSection::Pedals)));
    CHECK(block(editor.currentId()).values[Comp::kThreshold] == -33.0);

    editor.setOpenId(first);
    REQUIRE(editor.clearDefault());
    editor.commit(kThreshold, -10.0);
    editor.resetOpen();
    CHECK(block(first).values == Effect::of(EffectKind::Compressor).values);
}

// Each edit of an effect is a step of its own, however alike they are: a
// value changed twice is two steps, taken back one at a time. (Only a chat's
// run of edits is joined, by ScoreDocument::EditRun.)
TEST_CASE("effect edits: each is its own undo step, the same name or not", "[app][effects][undo]") {
    ChainFixture f;
    f.chain.setValue(0, QStringLiteral("threshold"), -20.0);
    f.chain.setValue(0, QStringLiteral("threshold"), -30.0);
    f.chain.commit(kRatio, 6.0);
    f.chain.commit(kRatio, 7.0);
    REQUIRE(f.score().undoName() == ScoreDocument::tr("Change effect"));

    f.score().undo();
    CHECK(f.value(kRatio) == 6.0);
    CHECK(f.value(kThreshold) == -30.0);
    f.score().undo();
    CHECK(f.value(kRatio) != 6.0);
    CHECK(f.value(kThreshold) == -30.0);
    f.score().undo();
    CHECK(f.value(kThreshold) == -20.0);
    f.score().undo();
    CHECK(f.value(kThreshold) != -20.0);
    CHECK(trackChain(f.score()).size() == 1);
    CHECK(f.score().undoName() == ScoreDocument::tr("Add effect"));
}

// What looks like two edits sharing a step is an edit that changed nothing: a
// value set to the one it has, a reset of what stands at its defaults, makes no
// step, so the undo after it takes back the edit before.
TEST_CASE("effect edits: a value set to the one it has adds no step", "[app][effects][undo]") {
    ChainFixture f;
    f.chain.commit(kThreshold, -20.0);
    f.chain.commit(kRatio, 6.0);
    f.chain.commit(kRatio, 6.0); // the same again: nothing
    f.chain.setValue(0, QStringLiteral("ratio"), 6.0);
    f.chain.resetSection(sectionOf(f.chain, kRatio)); // not at its defaults: a step
    CHECK(f.score().undoName() == ScoreDocument::tr("Reset effect"));
    f.score().undo();
    CHECK(f.value(kRatio) == 6.0);
    // The two sets of 6 after the first left no step of their own.
    f.score().undo();
    CHECK(f.value(kRatio) != 6.0);
    CHECK(f.value(kThreshold) == -20.0);
    f.chain.resetOpen();
    f.chain.resetOpen(); // at its defaults now: nothing
    f.score().undo();
    CHECK(f.value(kThreshold) == -20.0);
}
