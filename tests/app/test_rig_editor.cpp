// SPDX-License-Identifier: AGPL-3.0-or-later
// A track's guitar rig as the Rig tab edits it (ADR-0441): the blocks as rows
// keyed by their identifiers, each edit one undo step of core's, the card of
// a block staying while another changes, a knob heard through the document
// while it turns and let go after its edit, a drag given up or a view that
// goes letting go too, an equaliser's bands written as values, and a rig
// chosen from the ones that come with the program; and the macros and
// snapshots on screen (ADR-0441, section 5): the snapshot shown, a knob or a
// macro turned with one shown written into it, the marks of what moves a value,
// a snapshot picked and heard in place of the song's, stored, renamed and
// cleared, and the let-go of every held knob in each exit.
#include <ghostnote/audio/rig_knob.hpp>
#include <ghostnote/core/builtin_rigs.hpp>
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/effect_macros.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/names.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>

#include "audio_controller.hpp"
#include "rig_editor.hpp"
#include "rig_strip.hpp"
#include "score_document.hpp"
#include "songs_to_edit.hpp"
#include <QAbstractItemModel>
#include <QCoreApplication>
#include <QModelIndex>
#include <QObject>
#include <QString>
#include <QTranslator>
#include <QVariant>
#include <QVariantList>
#include <QVariantMap>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>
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
        QObject::connect(&song.score, &ScoreDocument::rigPreviewed,
                         [this] { held = song.score.rigPreview().value ? 1 : 0; });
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
    // The amp's gain is the Gain macro's; its middle is its own.
    const std::size_t parameter = core::AmpParameter::kMiddle;
    const Effect& amp = rigOfTrack(score).blocks[static_cast<std::size_t>(row)].effect;
    const double initial = amp.values[parameter];
    const auto song = score.song();
    const bool wasModified = score.modified();
    const double wanted =
        editor.valueAt(static_cast<int>(parameter),
                       editor.share(static_cast<int>(parameter), initial) > 0.5 ? 0.25 : 0.75);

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
    // The amp's gain is the Gain macro's; its middle is its own.
    constexpr int kOwn = static_cast<int>(core::AmpParameter::kMiddle);
    editor.setCurrent(0);
    editor.setOpenId(editor.currentId());
    const double value = rigOfTrack(score).blocks[0].effect.values[kOwn];

    // Escape: only the let-go; nothing written.
    CHECK(editor.preview(kOwn, value + 0.1));
    CHECK(score.rigPreview().value.has_value());
    editor.endPreview(kOwn);
    CHECK_FALSE(score.rigPreview().value.has_value());
    CHECK_FALSE((score.canUndo() && score.undoName() == ScoreDocument::tr("Change block")));

    // The view closes mid-drag.
    CHECK(editor.preview(kOwn, value + 0.1));
    editor.setOpenId(0);
    CHECK_FALSE(score.rigPreview().value.has_value());

    // The editor goes mid-drag.
    {
        RigEditor other;
        other.setDocument(&score);
        other.setCurrent(0);
        other.setOpenId(other.currentId());
        CHECK(other.preview(kOwn, value + 0.1));
        CHECK(score.rigPreview().value.has_value());
    }
    CHECK_FALSE(score.rigPreview().value.has_value());

    // A value that is the song's: nothing is written, and it is let go.
    editor.setOpenId(editor.currentId());
    CHECK(editor.preview(kOwn, value + 0.1));
    editor.commit(kOwn, value);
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
    const core::EqBand band{
        .shape = core::EqShape::Bell, .frequency = 800.0, .gain = 4.0, .q = 1.0};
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

// ---- Macros and snapshots on screen (ADR-0441, section 5) ------------------------------

namespace {

constexpr std::size_t kMiddle = core::AmpParameter::kMiddle;
constexpr std::size_t kGain = core::AmpParameter::kGain;
constexpr std::size_t kMaster = core::AmpParameter::kMaster;

// Opens the amp's view; its block's identifier.
core::RigBlockId openAmp(RigEditor& editor) {
    for (int at = 0; at < editor.count(); ++at) {
        if (kindOfRow(editor, at) == QStringLiteral("amp")) {
            editor.setCurrent(at);
            editor.setOpenId(editor.currentId());
            REQUIRE(editor.open() == at);
            return static_cast<core::RigBlockId>(editor.currentId());
        }
    }
    REQUIRE(editor.count() < 0); // the rig has no amp
    return 0;
}

// The song plays snapshot `slot` of the rig (the rig as it stands for none)
// from measure `measure` of the track.
void playSnapshot(ScoreDocument& score, std::optional<std::uint8_t> slot, std::size_t measure = 0) {
    REQUIRE(score.executeEdit(
        core::changeRig(*score.song(), 0, measure, core::Fraction(0), rigOfTrack(score).id, slot)));
}

const core::RigSnapshot& snapshotOf(const ScoreDocument& score, std::uint8_t slot) {
    const core::RigSnapshot* held = rigOfTrack(score).snapshot(slot);
    REQUIRE(held != nullptr);
    return *held;
}

QVariantMap markOf(const RigEditor& editor, std::size_t parameter) {
    return editor.openMarks().value(static_cast<qsizetype>(parameter)).toMap();
}

double valueShown(const RigEditor& editor, std::size_t parameter) {
    return editor.openValues().value(static_cast<qsizetype>(parameter)).toDouble();
}

const core::SnapshotValue* heldValue(const core::RigSnapshot& snapshot, core::RigBlockId block,
                                     std::size_t parameter) {
    for (const core::SnapshotValue& value : snapshot.values) {
        if (value.block == block && value.parameter == parameter) {
            return &value;
        }
    }
    return nullptr;
}

} // namespace

TEST_CASE("rig editor: the row of snapshots, and the caret choosing the one shown", "[app][rig]") {
    WithRig held;
    RigEditor& editor = held.editor;
    ScoreDocument& score = held.score();
    // Crunch holds two snapshots; the song names none: the rig as it stands.
    REQUIRE(editor.snapshots().size() == 2);
    CHECK(editor.snapshot() == -1);
    CHECK(editor.snapshotName().isEmpty());
    CHECK(editor.heardInstead().isEmpty());
    CHECK(editor.snapshots().at(0).toMap().value(QStringLiteral("name")).toString() ==
          QStringLiteral("Edge of breakup"));
    CHECK_FALSE(editor.snapshots().at(0).toMap().value(QStringLiteral("shown")).toBool());

    // A change at the start that plays the second one: it is shown, and it is
    // what the song plays.
    playSnapshot(score, 1);
    CHECK(editor.snapshot() == 1);
    CHECK(editor.snapshotName() == QStringLiteral("Rhythm"));
    CHECK(editor.snapshots().at(1).toMap().value(QStringLiteral("shown")).toBool());
    CHECK(editor.snapshots().at(1).toMap().value(QStringLiteral("playing")).toBool());
    CHECK(editor.heardInstead().isEmpty());

    // Further on, another change plays the first: the caret moves, the row
    // follows it.
    REQUIRE(
        score.executeEdit(core::insertMeasures(*score.song(), score.song()->measureCount(), 3)));
    REQUIRE(held.song.laidOut());
    playSnapshot(score, 0, 2);
    score.caretToMeasure(3);
    CHECK(editor.snapshot() == 0);
    score.caretToMeasure(1);
    CHECK(editor.snapshot() == 1);
    // A track with no rig shows none.
    score.undo();
    score.undo();
    score.undo();
    CHECK(editor.snapshot() == -1);
}

TEST_CASE("rig editor: a rig's macros are knobs, as the snapshot shown has them", "[app][rig]") {
    WithRig held;
    RigEditor& editor = held.editor;
    ScoreDocument& score = held.score();
    REQUIRE(editor.macros().size() == 4);
    const auto macro = [&](int slot) {
        return editor.macros().at(slot).toMap();
    };
    CHECK(macro(0).value(QStringLiteral("name")).toString() == QStringLiteral("Gain"));
    CHECK(macro(3).value(QStringLiteral("name")).toString() == QStringLiteral("Level"));
    CHECK(macro(0).value(QStringLiteral("position")).toDouble() == Approx(0.5));
    CHECK(editor.rigKnobText(QStringLiteral("macro"), 0, 0.5) == QStringLiteral("50%"));
    CHECK(editor.trimKnob().value(QStringLiteral("name")).toString() == ScoreDocument::tr("Trim"));

    // The snapshot shown says its own: Rhythm holds the gain and the tone.
    playSnapshot(score, 1);
    CHECK(macro(0).value(QStringLiteral("position")).toDouble() == Approx(0.7));
    CHECK(macro(1).value(QStringLiteral("position")).toDouble() == Approx(0.4));
    CHECK(macro(2).value(QStringLiteral("position")).toDouble() == Approx(0.5));
    CHECK(
        macro(0).value(QStringLiteral("mark")).toMap().value(QStringLiteral("snapshot")).toBool());
    CHECK_FALSE(
        macro(2).value(QStringLiteral("mark")).toMap().value(QStringLiteral("snapshot")).toBool());
    // The trim is the rig's whatever shows, and says so.
    CHECK(editor.trimKnob()
              .value(QStringLiteral("mark"))
              .toMap()
              .value(QStringLiteral("whole"))
              .toBool());
}

TEST_CASE("rig editor: a macro turned is heard, then written where it is shown", "[app][rig]") {
    WithRig held;
    RigEditor& editor = held.editor;
    ScoreDocument& score = held.score();
    const core::RigId rig = rigOfTrack(score).id;

    // With no snapshot shown: the rig's own, "Set macro".
    CHECK(editor.previewRigKnob(QStringLiteral("macro"), 2, 0.8));
    CHECK(held.held == 1);
    CHECK(score.rigPreview().knob == RigKnob::ofMacro(0, rig, 2));
    REQUIRE(score.rigPreview().value.has_value());
    CHECK(*score.rigPreview().value == Approx(0.8));
    editor.commitRigKnob(QStringLiteral("macro"), 2, 0.8);
    CHECK(held.held == 0);
    CHECK(rigOfTrack(score).macro(2)->value == Approx(0.8));
    const std::string setName(score.undoName().toStdString());
    CHECK_FALSE(setName.empty());
    score.undo();
    CHECK(rigOfTrack(score).macro(2)->value == Approx(0.5));

    // With one shown: into the snapshot, and nowhere else.
    playSnapshot(score, 1);
    const core::Rig before = rigOfTrack(score);
    CHECK(editor.previewRigKnob(QStringLiteral("macro"), 2, 0.8));
    CHECK(held.held == 1);
    editor.commitRigKnob(QStringLiteral("macro"), 2, 0.8);
    CHECK(held.held == 0);
    CHECK(score.undoName() == ScoreDocument::tr("Change snapshot"));
    CHECK(rigOfTrack(score).macro(2)->value == Approx(0.5));
    const auto& macros = snapshotOf(score, 1).macros;
    REQUIRE(std::ranges::any_of(macros, [](const core::SnapshotMacro& each) {
        return each.macro == 2 && each.value == Approx(0.8);
    }));
    CHECK(snapshotOf(score, 0) == before.snapshots[0]);
    CHECK(editor.macros().at(2).toMap().value(QStringLiteral("position")).toDouble() ==
          Approx(0.8));
    CHECK(editor.macros()
              .at(2)
              .toMap()
              .value(QStringLiteral("mark"))
              .toMap()
              .value(QStringLiteral("snapshot"))
              .toBool());
    // Back to the rig's own value: the snapshot holds only what differs.
    editor.commitRigKnob(QStringLiteral("macro"), 2, 0.5);
    CHECK(snapshotOf(score, 1).macros.size() == before.snapshots[1].macros.size());
    score.undo();
    score.undo();
    CHECK(rigOfTrack(score).snapshots == before.snapshots);

    // A drag given up writes nothing and lets go.
    CHECK(editor.previewRigKnob(QStringLiteral("macro"), 1, 0.9));
    CHECK(held.held == 1);
    editor.endRigKnob(QStringLiteral("macro"), 1);
    CHECK(held.held == 0);
    CHECK(rigOfTrack(score) == before);
    // A value that is the song's: nothing is written, and it is let go.
    CHECK(editor.previewRigKnob(QStringLiteral("macro"), 1, 0.9));
    editor.commitRigKnob(QStringLiteral("macro"), 1, 0.4);
    CHECK(held.held == 0);
    CHECK(rigOfTrack(score) == before);
    // A macro the rig lacks is not heard.
    CHECK_FALSE(editor.previewRigKnob(QStringLiteral("macro"), 7, 0.5));
}

TEST_CASE("rig editor: the trim is a knob that is always the whole rig's", "[app][rig]") {
    WithRig held;
    RigEditor& editor = held.editor;
    ScoreDocument& score = held.score();
    playSnapshot(score, 0);
    const core::RigId rig = rigOfTrack(score).id;
    CHECK(editor.previewRigKnob(QStringLiteral("trim"), 0, 3.0));
    CHECK(score.rigPreview().knob == RigKnob::ofTrim(0, rig));
    CHECK(held.held == 1);
    editor.commitRigKnob(QStringLiteral("trim"), 0, 3.0);
    CHECK(held.held == 0);
    CHECK(rigOfTrack(score).trim == Approx(3.0));
    CHECK(editor.trim() == Approx(3.0));
    CHECK(editor.trimKnob().value(QStringLiteral("position")).toDouble() == Approx(3.0));
    CHECK(editor.rigKnobText(QStringLiteral("trim"), 0, 3.0) == QStringLiteral("3.0 dB"));
    // No snapshot holds it.
    CHECK(snapshotOf(score, 0).values.empty());
    CHECK(score.undoName() == ScoreDocument::tr("Trim rig"));
    // Out of its range, it is held to it.
    editor.commitRigKnob(QStringLiteral("trim"), 0, 99.0);
    CHECK(rigOfTrack(score).trim == Approx(core::kMaxRigTrim));
}

TEST_CASE("rig editor: a knob turned with a snapshot shown is written into it and nowhere else",
          "[app][rig]") {
    WithRig held;
    RigEditor& editor = held.editor;
    ScoreDocument& score = held.score();
    playSnapshot(score, 0);
    const core::RigBlockId amp = openAmp(editor);
    const core::Rig before = rigOfTrack(score);
    const double own = before.find(amp)->effect.values[kMiddle];

    CHECK(editor.preview(static_cast<int>(kMiddle), own + 10.0));
    CHECK(held.held == 1);
    editor.commit(static_cast<int>(kMiddle), own + 10.0);
    CHECK(held.held == 0);
    CHECK(score.undoName() == ScoreDocument::tr("Change snapshot"));
    // The rig's own value and the other snapshot are as they were.
    CHECK(rigOfTrack(score).find(amp)->effect.values[kMiddle] == Approx(own));
    CHECK(rigOfTrack(score).blocks.size() == before.blocks.size());
    CHECK(snapshotOf(score, 1) == before.snapshots[1]);
    const core::SnapshotValue* written = heldValue(snapshotOf(score, 0), amp, kMiddle);
    REQUIRE(written != nullptr);
    CHECK(written->value == Approx(own + 10.0));
    // Shown, with the filled dot and the words for it.
    CHECK(valueShown(editor, kMiddle) == Approx(own + 10.0));
    const QVariantMap mark = markOf(editor, kMiddle);
    CHECK(mark.value(QStringLiteral("snapshot")).toBool());
    CHECK(
        mark.value(QStringLiteral("text")).toString().contains(QStringLiteral("Edge of breakup")));
    CHECK(markOf(editor, kMaster).isEmpty());

    // Undone, the song is what it was.
    score.undo();
    CHECK(rigOfTrack(score) == before);
    CHECK(valueShown(editor, kMiddle) == Approx(own));
    CHECK(markOf(editor, kMiddle).isEmpty());

    // The menu's two doors, and the palette's commands, which act on the knob
    // touched last.
    editor.commit(static_cast<int>(kMiddle), own + 10.0);
    CHECK_FALSE(editor.touchedHeld());
    editor.touchKnob(QString(), static_cast<int>(kMiddle));
    CHECK(editor.touchedHeld());
    CHECK(editor.touchedGives());
    editor.takeBackTouched();
    CHECK(heldValue(snapshotOf(score, 0), amp, kMiddle) == nullptr);
    CHECK(rigOfTrack(score).find(amp)->effect.values[kMiddle] == Approx(own));
    CHECK_FALSE(editor.touchedHeld());
    editor.commit(static_cast<int>(kMiddle), own + 10.0);
    editor.giveTouchedToRig();
    CHECK(score.undoName() == ScoreDocument::tr("Give to the whole rig"));
    CHECK(rigOfTrack(score).find(amp)->effect.values[kMiddle] == Approx(own + 10.0));
    CHECK(heldValue(snapshotOf(score, 0), amp, kMiddle) == nullptr);
    CHECK(valueShown(editor, kMiddle) == Approx(own + 10.0));

    // A card's switch is the snapshot's own.
    const int row = editor.open();
    const bool was = rigOfTrack(score).find(amp)->effect.bypassed;
    editor.setBypassed(row, !was);
    CHECK(rigOfTrack(score).find(amp)->effect.bypassed == was);
    CHECK(snapshotOf(score, 0).switches.size() == 1);
    CHECK(editor.currentBypassed() == !was);
    editor.setBypassed(row, was);
    CHECK(snapshotOf(score, 0).switches.empty());
}

TEST_CASE("rig editor: what a snapshot cannot hold changes the rig and says so", "[app][rig]") {
    WithRig held;
    RigEditor& editor = held.editor;
    ScoreDocument& score = held.score();
    // A whammy pedal's level is the layer's: a snapshot holds its position only.
    REQUIRE(editor.add(QStringLiteral("whammy"), static_cast<int>(StripSection::Input)));
    const int block = editor.currentId();
    editor.setOpenId(block);
    constexpr auto kLevel = static_cast<int>(core::WhammyParameter::kLevel);
    CHECK_FALSE(
        markOf(editor, static_cast<std::size_t>(kLevel)).value(QStringLiteral("whole")).toBool());
    playSnapshot(score, 0);
    const QVariantMap mark = markOf(editor, static_cast<std::size_t>(kLevel));
    CHECK(mark.value(QStringLiteral("whole")).toBool());
    CHECK(mark.value(QStringLiteral("text")).toString() == ScoreDocument::tr("for the whole rig"));
    CHECK_FALSE(mark.value(QStringLiteral("snapshot")).toBool());

    editor.commit(kLevel, 40.0);
    CHECK(rigOfTrack(score).find(static_cast<core::RigBlockId>(block))->effect.values[kLevel] ==
          Approx(40.0));
    CHECK(snapshotOf(score, 0).values.empty());
    CHECK(valueShown(editor, static_cast<std::size_t>(kLevel)) == Approx(40.0));
}

TEST_CASE("rig editor: the marks say what moves a value", "[app][rig]") {
    WithRig held;
    RigEditor& editor = held.editor;
    ScoreDocument& score = held.score();
    const core::RigBlockId amp = openAmp(editor);
    const core::RigId rig = rigOfTrack(score).id;
    REQUIRE(editor.openMarks().size() ==
            static_cast<qsizetype>(core::effectParameters(core::EffectKind::Amp).size()));

    // A macro drives the gain: its number, its name and its range as shares of
    // the knob's travel.
    const QVariantMap driven = markOf(editor, kGain);
    CHECK(driven.value(QStringLiteral("macro")).toInt() == 1);
    CHECK(driven.value(QStringLiteral("macroName")).toString() == QStringLiteral("Gain"));
    CHECK(driven.value(QStringLiteral("from")).toDouble() <
          driven.value(QStringLiteral("to")).toDouble());
    CHECK(driven.value(QStringLiteral("text")).toString().contains(QStringLiteral("Gain")));
    CHECK(markOf(editor, kMiddle).isEmpty());
    // Turning it turns nothing: it is not heard, and the edit is refused with the
    // macro's name.
    QString said;
    QObject::connect(&score, &ScoreDocument::editFailed,
                     [&said](const QString& message) { said = message; });
    const double gain = rigOfTrack(score).find(amp)->effect.values[kGain];
    CHECK_FALSE(editor.preview(static_cast<int>(kGain), gain + 5.0));
    CHECK(held.held == 0);
    editor.commit(static_cast<int>(kGain), gain + 5.0);
    CHECK(said.contains(QStringLiteral("1")));
    CHECK(rigOfTrack(score).find(amp)->effect.values[kGain] == Approx(gain));
    CHECK(score.undoName() == ScoreDocument::tr("Load rig"));
    // The macro under the pointer lights what it moves in the open view.
    editor.lightRigMacro(0);
    CHECK(editor.lit().contains(static_cast<int>(kGain)));
    editor.lightRigMacro(-1);
    CHECK(editor.lit().isEmpty());

    // A lane, and a lane of the score followed.
    REQUIRE(score.executeEdit(
        core::changeRigBlock(*score.song(), 0, rig, amp, kMiddle, 0, core::Fraction(0), 40.0)));
    CHECK(markOf(editor, kMiddle).value(QStringLiteral("lane")).toBool());
    CHECK(markOf(editor, kMiddle).value(QStringLiteral("text")).toString() ==
          ScoreDocument::tr("changes during the song"));
    REQUIRE(score.executeEdit(
        core::followRigBlockLane(*score.song(), 0, rig, amp, kMaster, core::LaneSource::Notes)));
    CHECK(markOf(editor, kMaster).value(QStringLiteral("follows")).toString() ==
          QStringLiteral("notes"));
    CHECK(markOf(editor, kMaster).value(QStringLiteral("text")).toString() ==
          ScoreDocument::tr("follows the notes"));
    REQUIRE(score.executeEdit(
        core::followRigBlockLane(*score.song(), 0, rig, amp, kMaster, core::LaneSource::Wah)));
    CHECK(markOf(editor, kMaster).value(QStringLiteral("follows")).toString() ==
          QStringLiteral("wah"));

    // Closed, there are none.
    editor.setOpenId(0);
    CHECK(editor.openMarks().isEmpty());
}

TEST_CASE("rig editor: a snapshot picked is heard in place of the song's, then used or given up",
          "[app][rig]") {
    WithRig held;
    RigEditor& editor = held.editor;
    ScoreDocument& score = held.score();
    AudioController audio;
    audio.setDocument(&score);
    editor.setAudio(&audio);
    playSnapshot(score, 0);
    const core::RigId rig = rigOfTrack(score).id;
    REQUIRE(editor.snapshot() == 0);
    const QString undoable = score.undoName();

    // The one the song plays asks for nothing.
    editor.pickSnapshot(0);
    CHECK_FALSE(audio.auditioning());
    CHECK(editor.heardInstead().isEmpty());

    // Another is shown and asked of the audition, with the rig and the slot;
    // the song, its history and its file are not touched.
    editor.pickSnapshot(1);
    CHECK(editor.snapshot() == 1);
    CHECK(editor.heardInstead() ==
          ScoreDocument::tr("Heard instead of %1").arg(QStringLiteral("Edge of breakup")));
    REQUIRE(audio.auditionAsked().has_value());
    CHECK(audio.auditionAsked()->track == 0);
    CHECK(audio.auditionAsked()->snapshot == std::optional<std::uint8_t>(1));
    CHECK(audio.auditionAsked()->rig == rigOfTrack(score));
    CHECK(score.undoName() == undoable);
    CHECK(editor.macros().at(0).toMap().value(QStringLiteral("position")).toDouble() ==
          Approx(0.7));

    // The rig as it stands is a pick too.
    editor.pickSnapshot(-1);
    CHECK(editor.snapshot() == -1);
    CHECK(audio.auditionAsked()->snapshot == std::nullopt);

    // Back: the audition ends and the song's own is shown.
    editor.pickSnapshot(1);
    editor.back();
    CHECK_FALSE(audio.auditioning());
    CHECK(editor.snapshot() == 0);
    CHECK(editor.heardInstead().isEmpty());

    // Use it from here: the change at the caret plays it, one step.
    editor.pickSnapshot(1);
    CHECK(editor.useFromHere());
    CHECK(score.undoName() == ScoreDocument::tr("Change rig changes"));
    REQUIRE(score.song()->track(0).rigChanges().size() == 1);
    CHECK(score.song()->track(0).rigChanges()[0].snapshot == std::optional<std::uint8_t>(1));
    CHECK(score.song()->track(0).rigChanges()[0].rig == rig);
    CHECK(editor.snapshot() == 1);
    CHECK(editor.heardInstead().isEmpty());
    CHECK_FALSE(audio.auditioning());
    score.undo();
    CHECK(editor.snapshot() == 0);

    // Nothing picked: nothing to use.
    CHECK_FALSE(editor.useFromHere());
    // A slot the rig lacks picks nothing.
    editor.pickSnapshot(5);
    CHECK(editor.snapshot() == 0);
    CHECK_FALSE(audio.auditioning());
}

TEST_CASE("rig editor: a knob turned while a snapshot is heard in place is heard there",
          "[app][rig]") {
    WithRig held;
    RigEditor& editor = held.editor;
    ScoreDocument& score = held.score();
    AudioController audio;
    audio.setDocument(&score);
    editor.setAudio(&audio);
    editor.pickSnapshot(1);
    const core::RigBlockId amp = openAmp(editor);
    const core::Rig before = rigOfTrack(score);
    const double own = before.find(amp)->effect.values[kMiddle];

    // The knob is held where playback has the audition's rig, as on the
    // song's own: moving it asks nothing of the audition, and the rig it was
    // asked with stands.
    REQUIRE(audio.auditionAsked().has_value());
    const core::Rig asked = audio.auditionAsked()->rig;
    CHECK(audio.auditionAsked()->snapshot == std::optional<std::uint8_t>(1));
    CHECK(editor.preview(static_cast<int>(kMiddle), own + 10.0));
    CHECK(held.held == 1);
    CHECK(editor.preview(static_cast<int>(kMiddle), own + 20.0));
    CHECK(editor.preview(static_cast<int>(kMiddle), own + 5.0));
    CHECK(audio.auditionAsked()->rig == asked);
    CHECK(audio.auditionAsked()->snapshot == std::optional<std::uint8_t>(1));
    CHECK(rigOfTrack(score) == before); // the song is not touched

    // Given up: the audition is asked for once, with the rig as the song holds
    // it, and the hand lets go.
    editor.endPreview(static_cast<int>(kMiddle));
    CHECK(held.held == 0);
    CHECK(audio.auditionAsked()->rig == before);
    CHECK(audio.auditioning());

    // Let go: written into the snapshot picked, and the audition asked for is
    // the rig as it is now.
    CHECK(editor.preview(static_cast<int>(kMiddle), own + 10.0));
    CHECK(held.held == 1);
    editor.commit(static_cast<int>(kMiddle), own + 10.0);
    CHECK(score.undoName() == ScoreDocument::tr("Change snapshot"));
    CHECK(heldValue(snapshotOf(score, 1), amp, kMiddle) != nullptr);
    CHECK(audio.auditionAsked()->rig == rigOfTrack(score));
    CHECK(audio.auditionAsked()->snapshot == std::optional<std::uint8_t>(1));
    CHECK(editor.snapshot() == 1);
    CHECK(held.held == 0);

    // A macro the same way.
    const core::Rig now = audio.auditionAsked()->rig;
    CHECK(editor.previewRigKnob(QStringLiteral("macro"), 2, 0.9));
    CHECK(held.held == 1);
    CHECK(audio.auditionAsked()->rig == now);
    editor.commitRigKnob(QStringLiteral("macro"), 2, 0.9);
    CHECK(audio.auditionAsked()->rig == rigOfTrack(score));
    CHECK(held.held == 0);
    // The trim is the rig's: held, then given up.
    const core::Rig then = audio.auditionAsked()->rig;
    CHECK(editor.previewRigKnob(QStringLiteral("trim"), 0, 2.0));
    CHECK(editor.previewRigKnob(QStringLiteral("trim"), 0, 3.0));
    CHECK(held.held == 1);
    CHECK(audio.auditionAsked()->rig == then);
    editor.endRigKnob(QStringLiteral("trim"), 0);
    CHECK(held.held == 0);
    CHECK(audio.auditionAsked()->rig.trim == Approx(0.0));
}

TEST_CASE("rig editor: the rig picked goes with its track, not with the track in its place",
          "[app][rig]") {
    // Two tracks with the same rigs.
    WithRig held;
    RigEditor& editor = held.editor;
    ScoreDocument& score = held.score();
    REQUIRE(editor.loadBuiltin(QStringLiteral("metal")));
    score.addTrack(QStringLiteral("electric-guitar"));
    score.setCaretTrack(1);
    REQUIRE(editor.loadBuiltin(QStringLiteral("crunch")));
    REQUIRE(editor.loadBuiltin(QStringLiteral("metal")));
    const auto metal = static_cast<int>(score.song()->track(1).rigs().back().id);
    REQUIRE(metal == static_cast<int>(score.song()->track(0).rigs().back().id));

    // Picked on the second track, it stays as the first one goes.
    editor.showRig(metal);
    score.removeTrack(0);
    REQUIRE(score.caretTrack() == 0);
    CHECK(editor.rigId() == metal);

    // Picked on a track that goes, the one that takes its place shows its own.
    score.undo();
    score.setCaretTrack(0);
    editor.showRig(metal);
    REQUIRE(editor.rigId() == metal);
    score.removeTrack(0);
    REQUIRE(score.caretTrack() == 0);
    CHECK(editor.rigId() == static_cast<int>(rigOfTrack(score).id));
}

TEST_CASE("rig editor: the strip's cards are told when other blocks take their places",
          "[app][rig]") {
    WithRig held;
    RigEditor& editor = held.editor;
    const auto rigOf = [](std::vector<core::RigBlockId> ids, const std::vector<EffectKind>& kinds) {
        Rig rig{.id = 1, .name = "Same shape"};
        for (std::size_t b = 0; b < ids.size(); ++b) {
            rig.blocks.push_back(core::RigBlock{.id = ids[b], .effect = Effect::of(kinds[b])});
        }
        rig.nextBlock = 9;
        return rig;
    };
    int resets = 0;
    int changes = 0;
    const auto watch = [&](StripSection part) {
        const auto* cards = editor.section(static_cast<int>(part));
        QObject::connect(cards, &QAbstractItemModel::modelReset, [&resets] { ++resets; });
        QObject::connect(cards, &QAbstractItemModel::dataChanged, [&changes] { ++changes; });
        return cards;
    };

    SECTION("another rig of the track, of the same shape") {
        REQUIRE(editor.chooseRig(rigOf({1, 2}, {EffectKind::Compressor, EffectKind::Delay}))
                    .has_value());
        const int first = editor.rigId();
        REQUIRE(editor.loadBuiltin(QStringLiteral("metal")));
        REQUIRE(
            editor.chooseRig(rigOf({1, 2}, {EffectKind::Phaser, EffectKind::Reverb})).has_value());
        REQUIRE(editor.rigId() != first);
        const auto* cards = watch(StripSection::Pedals);
        REQUIRE(cards->rowCount() == 2);
        editor.showRig(first);
        REQUIRE(editor.rigId() == first);
        CHECK(cards->rowCount() == 2);
        CHECK(resets == 1);
        // An edit that leaves the blocks where they are keeps the cards.
        editor.setBypassed(0, true);
        CHECK(resets == 1);
        CHECK(changes > 0);
    }
    SECTION("the rig shown replaced by one of the same shape") {
        REQUIRE(editor.chooseRig(rigOf({3, 2}, {EffectKind::Compressor, EffectKind::Delay}))
                    .has_value());
        const auto* cards = watch(StripSection::Pedals);
        REQUIRE(cards->rowCount() == 2);
        REQUIRE(
            editor.chooseRig(rigOf({1, 2}, {EffectKind::Phaser, EffectKind::Reverb})).has_value());
        CHECK(cards->rowCount() == 2);
        CHECK(resets == 1);
    }
    SECTION("an amp put in before the amp") {
        REQUIRE(editor.chooseRig(rigOf({1}, {EffectKind::Capture})).has_value());
        const auto* cards = watch(StripSection::Amp);
        REQUIRE(cards->rowCount() == 1);
        REQUIRE(
            editor.chooseRig(rigOf({2, 1}, {EffectKind::Amp, EffectKind::Capture})).has_value());
        CHECK(cards->rowCount() == 1);
        CHECK(resets + changes > 0);
    }
}

TEST_CASE("rig editor: nothing picked or opened in one song is in the next", "[app][rig]") {
    // Two songs with the same rigs at the same places.
    WithRig first;
    WithRig second;
    RigEditor& editor = first.editor;
    REQUIRE(second.editor.loadBuiltin(QStringLiteral("metal")));
    REQUIRE(editor.loadBuiltin(QStringLiteral("metal"))); // shown, though it plays nowhere
    REQUIRE(editor.rigName() == QStringLiteral("Metal"));
    editor.setCurrent(0);
    editor.setOpenId(editor.currentId());
    REQUIRE(editor.open() == 0);
    editor.browse(false);
    REQUIRE(editor.browsing());
    // By which a track is told from another song's at the same place.
    CHECK(first.score().trackNumbers().of(0) != second.score().trackNumbers().of(0));

    editor.setDocument(&second.score());
    CHECK(editor.rigName() == QStringLiteral("Crunch"));
    CHECK(editor.open() == -1);
    CHECK_FALSE(editor.browsing());
}

TEST_CASE("rig editor: what is heard in place ends with the tab, the song and the rig",
          "[app][rig]") {
    WithRig held;
    RigEditor& editor = held.editor;
    ScoreDocument& score = held.score();
    AudioController audio;
    audio.setDocument(&score);
    editor.setAudio(&audio);

    // The tab goes (the row of snapshots is taken away).
    editor.pickSnapshot(1);
    REQUIRE(audio.auditioning());
    editor.back();
    CHECK_FALSE(audio.auditioning());
    CHECK(editor.snapshot() == -1);

    // The snapshot picked is cleared: nothing is left to hear.
    editor.pickSnapshot(1);
    REQUIRE(audio.auditioning());
    editor.clearSnapshot(1);
    CHECK_FALSE(audio.auditioning());
    CHECK(editor.heardInstead().isEmpty());
    CHECK(editor.snapshots().size() == 1);
    score.undo();
    CHECK(editor.snapshots().size() == 2);
    CHECK(editor.snapshot() == -1);

    // The rig is undone away.
    editor.pickSnapshot(0);
    REQUIRE(audio.auditioning());
    score.undo();
    CHECK_FALSE(audio.auditioning());
    CHECK(editor.heardInstead().isEmpty());
    score.redo();
    CHECK(editor.snapshot() == -1);

    // Another song.
    editor.pickSnapshot(1);
    REQUIRE(audio.auditioning());
    score.newSong(QStringLiteral("electric-guitar"));
    CHECK_FALSE(audio.auditioning());
    CHECK(editor.heardInstead().isEmpty());
    CHECK_FALSE(editor.hasRig());

    // The editor goes: it takes its audition with it.
    REQUIRE(editor.loadBuiltin(QStringLiteral("crunch")));
    {
        RigEditor other;
        other.setDocument(&score);
        other.setAudio(&audio);
        other.pickSnapshot(1);
        REQUIRE(audio.auditioning());
    }
    CHECK_FALSE(audio.auditioning());
    // Another audition asked for by someone else is not ours to end.
    ghostnote::core::Rig other = rigOfTrack(score);
    audio.auditionRig(0, other, std::nullopt);
    editor.back();
    CHECK(audio.auditioning());
    audio.endAudition();
}

TEST_CASE(
    "rig editor: snapshots are stored in the first free slot, renamed, stored over and cleared",
    "[app][rig]") {
    WithRig held;
    RigEditor& editor = held.editor;
    ScoreDocument& score = held.score();
    AudioController audio;
    audio.setDocument(&score);
    editor.setAudio(&audio);
    CHECK(editor.canStore());
    CHECK(editor.storeReason().isEmpty());

    // "+" stores the rig as it stands, shows it, and hears it.
    REQUIRE(editor.storeSnapshot());
    CHECK(editor.snapshots().size() == 3);
    CHECK(rigOfTrack(score).snapshot(2) != nullptr);
    CHECK(rigOfTrack(score).snapshot(2)->values.empty());
    CHECK(editor.snapshot() == 2);
    CHECK(audio.auditioning());
    CHECK(audio.auditionAsked()->snapshot == std::optional<std::uint8_t>(2));
    // A hole is filled before a new slot is taken.
    editor.clearSnapshot(0);
    REQUIRE(editor.storeSnapshot());
    CHECK(rigOfTrack(score).snapshot(0) != nullptr);
    CHECK(editor.snapshot() == 0);
    CHECK(editor.snapshots().size() == 3);

    // Rename, and store the rig over a snapshot that holds its own.
    const core::RigBlockId amp = openAmp(editor);
    editor.commit(static_cast<int>(kMiddle), 10.0);
    CHECK(heldValue(snapshotOf(score, 0), amp, kMiddle) != nullptr);
    editor.renameSnapshot(0, QStringLiteral("  Solo  "));
    CHECK(snapshotOf(score, 0).name == "Solo");
    editor.renameSnapshot(0, QStringLiteral("   "));
    CHECK(snapshotOf(score, 0).name == "Solo");
    CHECK(editor.snapshotName() == QStringLiteral("Solo"));
    editor.storeOver(0);
    CHECK(score.undoName() == ScoreDocument::tr("Store snapshot"));
    CHECK(snapshotOf(score, 0).values.empty());
    CHECK(snapshotOf(score, 0).name == "Solo");

    // The slots full, "+" is greyed with its reason.
    while (editor.canStore()) {
        REQUIRE(editor.storeSnapshot());
    }
    CHECK(editor.snapshots().size() == static_cast<qsizetype>(core::kMaxSnapshots));
    CHECK_FALSE(editor.canStore());
    CHECK_FALSE(editor.storeReason().isEmpty());
    const QString undoable = score.undoName();
    CHECK_FALSE(editor.storeSnapshot());
    CHECK(score.undoName() == undoable);
    // One cleared makes room.
    editor.clearSnapshot(3);
    CHECK(editor.canStore());
}

TEST_CASE("rig editor: a held macro is let go in each exit", "[app][rig]") {
    WithRig held;
    RigEditor& editor = held.editor;
    ScoreDocument& score = held.score();
    playSnapshot(score, 1);
    // Escape.
    CHECK(editor.previewRigKnob(QStringLiteral("macro"), 0, 0.2));
    REQUIRE(held.held == 1);
    editor.endRigKnob(QStringLiteral("macro"), 0);
    CHECK(held.held == 0);
    // A view opened (or closed) while a macro is held.
    CHECK(editor.previewRigKnob(QStringLiteral("macro"), 0, 0.2));
    openAmp(editor);
    CHECK(held.held == 0);
    // The rig shown changes.
    CHECK(editor.previewRigKnob(QStringLiteral("trim"), 0, 1.0));
    REQUIRE(held.held == 1);
    REQUIRE(editor.loadBuiltin(QStringLiteral("metal")));
    CHECK(held.held == 0);
    // A snapshot picked.
    editor.showRig(static_cast<int>(rigOfTrack(score).id));
    CHECK(editor.previewRigKnob(QStringLiteral("macro"), 0, 0.2));
    REQUIRE(held.held == 1);
    editor.pickSnapshot(0);
    CHECK(held.held == 0);
    // The editor goes.
    {
        RigEditor other;
        other.setDocument(&score);
        CHECK(other.previewRigKnob(QStringLiteral("trim"), 0, 1.0));
        CHECK(score.rigPreview().value.has_value());
    }
    CHECK_FALSE(score.rigPreview().value.has_value());
}

TEST_CASE("rig editor: a knob not kept yet is kept on the rig it was turned on", "[app][rig]") {
    WithRig held;
    RigEditor& editor = held.editor;
    ScoreDocument& score = held.score();
    score.addTrack(QStringLiteral("electric-guitar"));
    score.setCaretTrack(1);
    REQUIRE(editor.loadBuiltin(QStringLiteral("crunch")));
    const double before = rigOfTrack(score, 1).trim;
    REQUIRE(before != 3.0);
    // As a knob does with what the wheel turned and has not rested.
    bool waits = false;
    QObject::connect(&editor, &RigEditor::historyStepping, &editor, [&] {
        if (std::exchange(waits, false)) {
            editor.commitRigKnob(QStringLiteral("trim"), 0, 3.0);
        }
    });

    score.setCaretTrack(0);
    CHECK(editor.previewRigKnob(QStringLiteral("trim"), 0, 3.0));
    waits = true;
    score.setCaretTrack(1);
    CHECK_FALSE(waits);
    CHECK(rigOfTrack(score, 0).trim == 3.0);
    CHECK(rigOfTrack(score, 1).trim == before);
    CHECK(editor.trim() == before);
    CHECK(held.held == 0);

    // With its track gone there is nowhere to keep it.
    score.undo();
    score.setCaretTrack(0);
    waits = true;
    score.removeTrack(0);
    CHECK_FALSE(waits);
    REQUIRE(score.song()->trackCount() == 1);
    CHECK(rigOfTrack(score, 0).trim == before);
}

TEST_CASE("rig editor: a knob not kept yet is kept in the snapshot it was turned in",
          "[app][rig]") {
    WithRig held;
    RigEditor& editor = held.editor;
    ScoreDocument& score = held.score();
    playSnapshot(score, 1);
    const core::Rig before = rigOfTrack(score);
    int refused = 0;
    QObject::connect(&score, &ScoreDocument::editFailed, &editor, [&] { ++refused; });
    // As a knob does with what the wheel turned and has not rested.
    bool waits = false;
    QObject::connect(&editor, &RigEditor::historyStepping, &editor, [&] {
        if (std::exchange(waits, false)) {
            editor.commitRigKnob(QStringLiteral("macro"), 2, 0.8);
        }
    });
    const auto turn = [&] {
        CHECK(editor.previewRigKnob(QStringLiteral("macro"), 2, 0.8));
        waits = true;
    };
    const auto macroIn = [&](std::uint8_t slot) {
        const auto& macros = snapshotOf(score, slot).macros;
        return std::ranges::any_of(macros, [](const core::SnapshotMacro& each) {
            return each.macro == 2 && each.value == Approx(0.8);
        });
    };

    // Another one picked, then the song's again.
    turn();
    editor.pickSnapshot(0);
    CHECK_FALSE(waits);
    CHECK(editor.snapshot() == 0);
    CHECK(macroIn(1));
    CHECK(snapshotOf(score, 0) == before.snapshots[0]);
    CHECK(held.held == 0);
    score.undo();
    REQUIRE(rigOfTrack(score) == before);
    REQUIRE(editor.snapshot() == 0);
    turn();
    editor.back();
    CHECK_FALSE(waits);
    CHECK(editor.snapshot() == 1);
    CHECK(macroIn(0));
    CHECK(snapshotOf(score, 1) == before.snapshots[1]);
    CHECK(held.held == 0);
    score.undo();
    REQUIRE(rigOfTrack(score) == before);

    // The caret goes to where the song plays another.
    REQUIRE(
        score.executeEdit(core::insertMeasures(*score.song(), score.song()->measureCount(), 3)));
    REQUIRE(held.song.laidOut());
    playSnapshot(score, 0, 2);
    score.caretToMeasure(1);
    REQUIRE(editor.snapshot() == 1);
    turn();
    score.caretToMeasure(3);
    CHECK_FALSE(waits);
    CHECK(editor.snapshot() == 0);
    CHECK(macroIn(1));
    CHECK(snapshotOf(score, 0) == before.snapshots[0]);
    CHECK(held.held == 0);
    score.undo();
    REQUIRE(rigOfTrack(score) == before);

    // With its snapshot cleared there is nowhere to keep it.
    score.caretToMeasure(3);
    REQUIRE(editor.snapshot() == 0);
    turn();
    editor.clearSnapshot(0);
    CHECK_FALSE(waits);
    CHECK(editor.snapshot() == -1);
    CHECK(rigOfTrack(score).macros == before.macros);
    CHECK(snapshotOf(score, 1) == before.snapshots[1]);
    CHECK(held.held == 0);
    CHECK(refused == 0);
}

TEST_CASE("app.rig editor: a built-in rig's words show in the window's language", "[app][rig]") {
    QTranslator spanish;
    REQUIRE(spanish.load(QStringLiteral(GHOSTNOTE_APP_SPANISH_QM)));
    REQUIRE(QCoreApplication::installTranslator(&spanish));
    SongToEdit song("new");
    RigEditor editor;
    editor.setDocument(&song.score);
    REQUIRE(editor.loadBuiltin(QStringLiteral("lead")));

    const QVariantList macros = editor.macros();
    REQUIRE_FALSE(macros.isEmpty());
    CHECK(macros.first().toMap().value(QStringLiteral("name")).toString() ==
          QStringLiteral("Ganancia"));
    // The song keeps its own words.
    CHECK(rigOfTrack(song.score).macros.front().name == "Gain");
}

TEST_CASE("rig editor: a block left on B says so while another one is open", "[app][rig]") {
    WithRig w;
    const int first = idOfRow(w.editor, 0);
    const int second = idOfRow(w.editor, 1);
    REQUIRE(w.editor.setProperty("openId", first));
    CHECK_FALSE(w.editor.isOnB(first));
    w.editor.switchAB();
    CHECK(w.editor.isOnB(first));
    REQUIRE(w.editor.setProperty("openId", second));
    CHECK(w.editor.isOnB(first));
    CHECK_FALSE(w.editor.isOnB(second));
    REQUIRE(w.editor.setProperty("openId", first));
    w.editor.switchAB();
    CHECK_FALSE(w.editor.isOnB(first));
}

TEST_CASE("rig editor: what a view keeps of a rig stays with its track", "[app][rig]") {
    SongToEdit song("band.gp");
    REQUIRE(song.score.song()->trackCount() >= 2);
    RigEditor editor;
    editor.setDocument(&song.score);
    song.score.setCaretTrack(0);
    const QString other = editor.lookKey();
    song.score.setCaretTrack(1);
    const QString own = editor.lookKey();
    REQUIRE(own != other);
    song.score.removeTrack(0);
    REQUIRE(song.score.caretTrack() == 0);
    CHECK(editor.lookKey() == own);
    song.score.undo();
    song.score.setCaretTrack(0);
    CHECK(editor.lookKey() == other);
}
