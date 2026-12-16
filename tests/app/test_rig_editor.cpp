// SPDX-License-Identifier: AGPL-3.0-or-later
// A track's guitar rig as the Rig tab edits it (ADR-0441): the blocks as rows
// keyed by their identifiers, each edit one undo step of core's, the card of
// a block staying while another changes, a knob heard through the document
// while it turns and let go after its edit, a drag given up or a view that
// goes letting go too, an equaliser's bands written as values, and a rig
// chosen from the ones that come with the program.
#include <ghostnote/audio/rig_knob.hpp>
#include <ghostnote/core/builtin_rigs.hpp>
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/names.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>

#include "rig_editor.hpp"
#include "rig_strip.hpp"
#include "score_document.hpp"
#include "songs_to_edit.hpp"
#include <QCoreApplication>
#include <QModelIndex>
#include <QObject>
#include <QString>
#include <QVariant>
#include <QVariantList>
#include <QVariantMap>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <optional>
#include <vector>

namespace {

using Catch::Approx;
using ghostnote::app::RigEditor;
using ghostnote::app::ScoreDocument;
using ghostnote::app::StripSection;
using ghostnote::app::testing::SongToEdit;
using ghostnote::audio::RigKnob;
using ghostnote::core::Effect;
using ghostnote::core::EffectKind;
using ghostnote::core::Rig;
namespace core = ghostnote::core;

const Rig& rigOfTrack(const ScoreDocument& score, std::size_t track = 0) {
    return score.song()->track(track).rigs().front();
}

int idOfRow(const RigEditor& editor, int row) {
    return editor.data(editor.index(row), RigEditor::EffectIdRole).toInt();
}

QString kindOfRow(const RigEditor& editor, int row) {
    return editor.data(editor.index(row), RigEditor::KindRole).toString();
}

bool bypassedRow(const RigEditor& editor, int row) {
    return editor.data(editor.index(row), RigEditor::BypassedRole).toBool();
}

std::vector<core::RigBlockId> blockIds(const Rig& rig) {
    std::vector<core::RigBlockId> ids;
    for (const core::RigBlock& block : rig.blocks) {
        ids.push_back(block.id);
    }
    return ids;
}

std::vector<core::RigBlockId> rowIds(const RigEditor& editor) {
    std::vector<core::RigBlockId> ids;
    for (int row = 0; row < editor.count(); ++row) {
        ids.push_back(static_cast<core::RigBlockId>(idOfRow(editor, row)));
    }
    return ids;
}

// A track with the "crunch" rig, shown by an editor.
struct WithRig {
    SongToEdit song{"new"};
    RigEditor editor;
    int held = 0; // the rig's knobs held, as playback was told

    WithRig() {
        editor.setDocument(&song.score);
        QObject::connect(&song.score, &ScoreDocument::rigPreviewed, [this] {
            held = song.score.rigPreview().value ? 1 : 0;
        });
        REQUIRE(editor.ready());
        REQUIRE_FALSE(editor.hasRig());
        REQUIRE(editor.loadBuiltin(QStringLiteral("crunch")));
        REQUIRE(editor.hasRig());
    }
    ScoreDocument& score() { return song.score; }
};

} // namespace

TEST_CASE("rig editor: a track with no rig, then one from the program's own", "[app][rig]") {
    SongToEdit song("new");
    RigEditor editor;
    CHECK_FALSE(editor.ready());
    editor.setDocument(&song.score);
    CHECK(editor.ready());
    CHECK(editor.track() == 0);
    CHECK_FALSE(editor.hasRig());
    CHECK(editor.count() == 0);
    CHECK(editor.rigs().isEmpty());
    // The rigs offered: every one that comes with the program.
    CHECK(editor.builtins().size() == static_cast<qsizetype>(core::builtinRigs().size()));
    // Edits with no rig do nothing.
    editor.remove(0);
    editor.setBypassed(0, true);
    CHECK_FALSE(song.score.modified());

    CHECK_FALSE(editor.loadBuiltin(QStringLiteral("not a rig")));
    CHECK(editor.loadBuiltin(QStringLiteral("crunch")));
    CHECK(song.score.undoName() == ScoreDocument::tr("Load rig"));
    CHECK(editor.hasRig());
    CHECK(editor.rigName() == QStringLiteral("Crunch"));
    const Rig& rig = rigOfTrack(song.score);
    CHECK(editor.count() == static_cast<int>(rig.blocks.size()));
    CHECK(rowIds(editor) == blockIds(rig));
    CHECK(editor.rigs().size() == 1);
    CHECK(editor.rigId() == static_cast<int>(rig.id));

    // Undone, the track has none again; redone, the rig is back.
    song.score.undo();
    CHECK_FALSE(editor.hasRig());
    CHECK(editor.count() == 0);
    song.score.redo();
    CHECK(editor.hasRig());
    CHECK(editor.count() == static_cast<int>(rig.blocks.size()));
}

TEST_CASE("rig editor: rows are the blocks, keyed by their identifiers", "[app][rig]") {
    WithRig held;
    RigEditor& editor = held.editor;
    const Rig& rig = rigOfTrack(held.score());
    for (int row = 0; row < editor.count(); ++row) {
        const core::RigBlock& block = rig.blocks[static_cast<std::size_t>(row)];
        CHECK(idOfRow(editor, row) == static_cast<int>(block.id));
        CHECK(kindOfRow(editor, row) == QString::fromUtf8(core::nameOf(block.effect.kind)));
        CHECK(editor.data(editor.index(row), RigEditor::RowRole).toInt() == row);
    }
    // The strip's sections read the same rows, in the order of the strip.
    int entries = 0;
    for (int part = 0; part < static_cast<int>(ghostnote::app::kStripSections); ++part) {
        REQUIRE(editor.section(part) != nullptr);
        entries += editor.section(part)->rowCount();
    }
    CHECK(entries == editor.count());
    CHECK(editor.section(-1) == nullptr);
    CHECK(editor.section(9) == nullptr);
    // The card chosen stays on its block, whatever is moved before it.
    editor.setCurrent(2);
    const int chosen = editor.currentId();
    editor.move(0, 1);
    CHECK(editor.currentId() == chosen);
}

TEST_CASE("rig editor: a block is turned off, moved, added and removed, one undo step each",
          "[app][rig]") {
    WithRig held;
    RigEditor& editor = held.editor;
    ScoreDocument& score = held.score();
    const auto before = blockIds(rigOfTrack(score));
    const int count = editor.count();

    editor.setBypassed(0, true);
    CHECK(score.undoName() == ScoreDocument::tr("Turn block off"));
    CHECK(rigOfTrack(score).blocks[0].effect.bypassed);
    CHECK(bypassedRow(editor, 0));
    editor.setBypassed(0, false);
    CHECK_FALSE(bypassedRow(editor, 0));
    score.undo();
    score.undo();

    // Moved: the block takes its new place, the others keep their order.
    editor.move(0, 2);
    CHECK(score.undoName() == ScoreDocument::tr("Move block"));
    auto moved = before;
    moved.erase(moved.begin());
    moved.insert(moved.begin() + 2, before[0]);
    CHECK(blockIds(rigOfTrack(score)) == moved);
    CHECK(rowIds(editor) == moved);
    score.undo();
    CHECK(rowIds(editor) == before);

    // Added to a section, it becomes the current block.
    CHECK(editor.add(QStringLiteral("delay"), static_cast<int>(StripSection::AfterAmp)));
    CHECK(score.undoName() == ScoreDocument::tr("Add block"));
    CHECK(editor.count() == count + 1);
    CHECK(editor.current() >= 0);
    CHECK(kindOfRow(editor, editor.current()) == QStringLiteral("delay"));
    CHECK(editor.currentId() == static_cast<int>(rigOfTrack(score).nextBlock) - 1);
    // Put at the end of the section: after the cabinet when it has one.
    const auto& blocks = rigOfTrack(score).blocks;
    CHECK(blocks.back().effect.kind == EffectKind::Delay);
    editor.remove(editor.current());
    CHECK(score.undoName() == ScoreDocument::tr("Remove block"));
    CHECK(editor.count() == count);
    CHECK(rowIds(editor) == before);

    // A kind that does not exist, or a section that does not, changes nothing.
    CHECK_FALSE(editor.add(QStringLiteral("nothing"), 0));
    CHECK_FALSE(editor.add(QStringLiteral("delay"), 17));
    CHECK(editor.count() == count);

    // Undone all, the rig is as it was loaded.
    score.undo();
    score.undo();
    CHECK(rowIds(editor) == before);
}

TEST_CASE("rig editor: a block moved to a place of the strip", "[app][rig]") {
    WithRig held;
    RigEditor& editor = held.editor;
    const Rig& rig = rigOfTrack(held.score());
    // The amp's card moved to the start of the pedals: before the first pedal.
    std::optional<int> amp;
    for (int row = 0; row < editor.count(); ++row) {
        if (rig.blocks[static_cast<std::size_t>(row)].effect.kind == EffectKind::Amp) {
            amp = row;
        }
    }
    REQUIRE(amp);
    const auto before = blockIds(rig);
    const int pedals = editor.section(static_cast<int>(StripSection::Pedals))->rowCount();
    if (pedals > 0) {
        editor.moveTo(*amp, static_cast<int>(StripSection::Pedals), 0);
        const auto after = blockIds(rigOfTrack(held.score()));
        CHECK(after != before);
        CHECK(after.size() == before.size());
        CHECK(held.score().undoName() == ScoreDocument::tr("Move block"));
        held.score().undo();
        CHECK(blockIds(rigOfTrack(held.score())) == before);
    }
}

TEST_CASE("rig editor: a knob is heard through the document and let go after its edit",
          "[app][rig]") {
    WithRig held;
    RigEditor& editor = held.editor;
    ScoreDocument& score = held.score();
    const int row = [&] {
        for (int at = 0; at < editor.count(); ++at) {
            if (kindOfRow(editor, at) == QStringLiteral("amp")) {
                return at;
            }
        }
        return 0;
    }();
    const core::RigBlockId block = static_cast<core::RigBlockId>(idOfRow(editor, row));
    editor.setCurrent(row);
    editor.setOpenId(static_cast<int>(block));
    REQUIRE(editor.open() == row);
    const std::size_t parameter = 0;
    const Effect& amp = rigOfTrack(score).blocks[static_cast<std::size_t>(row)].effect;
    const double initial = amp.values[parameter];
    const auto song = score.song();
    const bool wasModified = score.modified();
    const double wanted = editor.valueAt(static_cast<int>(parameter),
                                         editor.share(static_cast<int>(parameter), initial) > 0.5
                                             ? 0.25
                                             : 0.75);

    // Turned: heard at once; the song, the history and the file are not touched.
    CHECK(editor.preview(static_cast<int>(parameter), wanted));
    CHECK(held.held == 1);
    const auto& heard = score.rigPreview();
    CHECK(heard.knob == RigKnob::ofBlock(0, rigOfTrack(score).id, block, parameter));
    REQUIRE(heard.value.has_value());
    CHECK(*heard.value == Approx(wanted));
    CHECK(score.song() == song);
    CHECK(score.modified() == wasModified);

    // Let go: the edit is made first, then the knob is let go.
    int order = 0;
    int editedAt = 0;
    int letGoAt = 0;
    QObject::connect(&score, &ScoreDocument::songChanged, [&] { editedAt = ++order; });
    QObject::connect(&score, &ScoreDocument::rigPreviewed, [&] {
        if (!score.rigPreview().value) {
            letGoAt = ++order;
        }
    });
    editor.commit(static_cast<int>(parameter), wanted);
    CHECK(score.undoName() == ScoreDocument::tr("Change block"));
    CHECK(rigOfTrack(score).blocks[static_cast<std::size_t>(row)].effect.values[parameter] ==
          Approx(wanted));
    CHECK_FALSE(score.rigPreview().value.has_value());
    CHECK(held.held == 0);
    CHECK(editedAt > 0);
    CHECK(letGoAt > editedAt);
    score.undo();
    CHECK(rigOfTrack(score).blocks[static_cast<std::size_t>(row)].effect.values[parameter] ==
          Approx(initial));
}

TEST_CASE("rig editor: a drag given up, a view closed and a rig changed let the knob go",
          "[app][rig]") {
    WithRig held;
    RigEditor& editor = held.editor;
    ScoreDocument& score = held.score();
    editor.setCurrent(0);
    editor.setOpenId(editor.currentId());
    const double value = rigOfTrack(score).blocks[0].effect.values[0];

    // Escape: only the let-go; nothing written.
    CHECK(editor.preview(0, value + 0.1));
    CHECK(score.rigPreview().value.has_value());
    editor.endPreview(0);
    CHECK_FALSE(score.rigPreview().value.has_value());
    CHECK_FALSE((score.canUndo() && score.undoName() == ScoreDocument::tr("Change block")));

    // The view closes mid-drag.
    CHECK(editor.preview(0, value + 0.1));
    editor.setOpenId(0);
    CHECK_FALSE(score.rigPreview().value.has_value());

    // The editor goes mid-drag.
    {
        RigEditor other;
        other.setDocument(&score);
        other.setCurrent(0);
        other.setOpenId(other.currentId());
        CHECK(other.preview(0, value + 0.1));
        CHECK(score.rigPreview().value.has_value());
    }
    CHECK_FALSE(score.rigPreview().value.has_value());

    // A value that is the song's: nothing is written, and it is let go.
    editor.setOpenId(editor.currentId());
    CHECK(editor.preview(0, value + 0.1));
    editor.commit(0, value);
    CHECK_FALSE(score.rigPreview().value.has_value());
    CHECK_FALSE((score.canUndo() && score.undoName() == ScoreDocument::tr("Change block")));
}

TEST_CASE("rig editor: an equaliser's bands in a rig are written as values", "[app][rig]") {
    WithRig held;
    RigEditor& editor = held.editor;
    ScoreDocument& score = held.score();
    REQUIRE(editor.add(QString::fromUtf8(core::nameOf(EffectKind::Equalizer)),
                       static_cast<int>(StripSection::AfterAmp)));
    const int row = editor.current();
    editor.setOpenId(editor.currentId());
    REQUIRE(editor.open() == row);
    const auto bandsOf = [&] {
        return rigOfTrack(score).blocks[static_cast<std::size_t>(row)].effect.values;
    };
    const auto before = bandsOf();

    // Add a band: one "Add band", the first free band takes it.
    const std::optional<std::size_t> spare = core::firstFreeEqBand(before);
    REQUIRE(spare.has_value());
    const std::size_t at = *spare;
    const core::EqBand band{.shape = core::EqShape::Bell, .frequency = 800.0, .gain = 4.0, .q = 1.0};
    CHECK(editor.editBand({.kind = RigEditor::BandEdit::Kind::Add, .value = band}));
    CHECK(score.undoName() == ScoreDocument::tr("Add band"));
    CHECK(core::eqBand(bandsOf(), at).shape == core::EqShape::Bell);
    CHECK(core::eqBand(bandsOf(), at).frequency == Approx(800.0));

    // Change it: one "Change band".
    auto moved = band;
    moved.gain = -3.0;
    CHECK(editor.editBand({.kind = RigEditor::BandEdit::Kind::Change, .band = at, .value = moved}));
    CHECK(score.undoName() == ScoreDocument::tr("Change band"));
    CHECK(core::eqBand(bandsOf(), at).gain == Approx(-3.0));
    // The same again changes nothing.
    CHECK_FALSE(
        editor.editBand({.kind = RigEditor::BandEdit::Kind::Change, .band = at, .value = moved}));

    // Remove it: one "Remove band"; a band that is free is refused, saying so.
    CHECK(editor.editBand({.kind = RigEditor::BandEdit::Kind::Remove, .band = at}));
    CHECK(score.undoName() == ScoreDocument::tr("Remove band"));
    CHECK(core::eqBand(bandsOf(), at).shape == core::EqShape::None);
    CHECK_FALSE(editor.editBand({.kind = RigEditor::BandEdit::Kind::Remove, .band = at}));
    CHECK_FALSE(
        editor.editBand({.kind = RigEditor::BandEdit::Kind::Change, .band = 40, .value = band}));

    // Undone, the equaliser is as it was.
    score.undo();
    score.undo();
    score.undo();
    CHECK(bandsOf() == before);
    // The values were all that changed: the block, and its place, are the same.
    CHECK(editor.open() == row);
}

TEST_CASE("rig editor: a rig of two and the one shown", "[app][rig]") {
    WithRig held;
    RigEditor& editor = held.editor;
    ScoreDocument& score = held.score();
    const core::RigId first = rigOfTrack(score).id;
    REQUIRE(editor.loadBuiltin(QStringLiteral("metal")));
    // The one loaded last is shown; both are listed.
    CHECK(editor.rigs().size() == 2);
    CHECK(editor.rigName() == QStringLiteral("Metal"));
    editor.showRig(static_cast<int>(first));
    CHECK(editor.rigId() == static_cast<int>(first));
    CHECK(editor.rigName() == QStringLiteral("Crunch"));
    CHECK(editor.count() == static_cast<int>(rigOfTrack(score).blocks.size()));
    // An identifier the track lacks changes nothing.
    editor.showRig(999);
    CHECK(editor.rigId() == static_cast<int>(first));
    // An edit goes to the rig shown.
    editor.setBypassed(0, true);
    CHECK(rigOfTrack(score).blocks[0].effect.bypassed);
}

TEST_CASE("rig editor: a rig holds 24 blocks, and says so", "[app][rig]") {
    WithRig held;
    RigEditor& editor = held.editor;
    int failures = 0;
    QObject::connect(&held.score(), &ScoreDocument::editFailed,
                     [&failures](const QString&) { ++failures; });
    int guard = 0;
    while (!editor.full() && guard++ < 40) {
        REQUIRE(editor.add(QStringLiteral("utility"), static_cast<int>(StripSection::AfterAmp)));
    }
    CHECK(editor.full());
    CHECK(editor.count() == RigEditor::most());
    CHECK_FALSE(editor.add(QStringLiteral("utility"), static_cast<int>(StripSection::AfterAmp)));
    CHECK(failures == 1);
}

TEST_CASE("rig editor: the open block is kept as a view", "[app][rig]") {
    WithRig held;
    RigEditor& editor = held.editor;
    CHECK(editor.view().isEmpty());
    editor.setCurrent(1);
    editor.setOpenId(editor.currentId());
    CHECK(editor.view() == QStringLiteral("quick:%1").arg(editor.currentId()));
    const QString view = editor.view();
    editor.setOpenId(0);
    CHECK(editor.view().isEmpty());
    editor.setView(view);
    CHECK(editor.open() == 1);
    editor.setView(QStringLiteral("not a view"));
    CHECK(editor.open() == -1);
}
