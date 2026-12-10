// SPDX-License-Identifier: AGPL-3.0-or-later
// A chain of mixing effects as the lower panel's Effects tab edits it
// (ADR-0413): effects added, turned off, moved and removed, each one undo
// step of core's edits that the song keeps; the cards of the others staying
// while one changes; the card chosen staying on its effect; the caret's
// track's chain, a bus's and the master's; and a chain of 16 refused.
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/names.hpp>
#include <ghostnote/core/song.hpp>

#include "effect_chain_editor.hpp"
#include "mix_lane.hpp"
#include "score_document.hpp"
#include "songs_to_edit.hpp"
#include <QModelIndex>
#include <QObject>
#include <QString>
#include <QVariant>
#include <QVariantList>
#include <QVariantMap>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstddef>
#include <vector>

namespace {

using ghostnote::app::EffectChainEditor;
using ghostnote::app::ScoreDocument;
using ghostnote::app::testing::SongToEdit;
using ghostnote::core::Bus;
using ghostnote::core::ChainPlace;
using ghostnote::core::Effect;
using ghostnote::core::EffectKind;

const std::vector<Effect>& trackChain(const ScoreDocument& score, std::size_t track = 0) {
    return score.song()->effects(ChainPlace::ofTrack(track));
}

std::vector<EffectKind> kindsOf(const std::vector<Effect>& chain) {
    std::vector<EffectKind> kinds;
    for (const Effect& effect : chain) {
        kinds.push_back(effect.kind);
    }
    return kinds;
}

QString nameOfRow(const EffectChainEditor& chain, int row) {
    return chain.data(chain.index(row), EffectChainEditor::NameRole).toString();
}

bool bypassedRow(const EffectChainEditor& chain, int row) {
    return chain.data(chain.index(row), EffectChainEditor::BypassedRole).toBool();
}

// How the views were told of the rows changing.
struct Told {
    int inserted = 0;
    int removed = 0;
    int reset = 0;
    int changed = 0;

    explicit Told(EffectChainEditor& chain) {
        QObject::connect(&chain, &EffectChainEditor::rowsInserted, [this] { ++inserted; });
        QObject::connect(&chain, &EffectChainEditor::rowsRemoved, [this] { ++removed; });
        QObject::connect(&chain, &EffectChainEditor::modelReset, [this] { ++reset; });
        QObject::connect(&chain, &EffectChainEditor::dataChanged, [this] { ++changed; });
    }
};

} // namespace

TEST_CASE("effects chain: added, turned off, moved and removed, one undo step each",
          "[app][effects]") {
    SongToEdit song("new");
    ScoreDocument& score = song.score;
    EffectChainEditor chain;
    chain.setDocument(&score);

    // The caret's track's chain, empty in a new song.
    REQUIRE(chain.ready());
    CHECK(chain.chain() == QStringLiteral("track"));
    CHECK(chain.track() == score.caretTrack());
    CHECK(chain.count() == 0);
    CHECK(chain.current() == -1);
    Told told(chain);

    // Added at the end, then before it: each the current one, each a row
    // inserted, the cards on either side kept.
    REQUIRE(chain.add(QStringLiteral("compressor")));
    CHECK(score.undoName() == ScoreDocument::tr("Add effect"));
    CHECK(chain.count() == 1);
    CHECK(chain.current() == 0);
    REQUIRE(chain.add(QStringLiteral("eq"), 0));
    CHECK(kindsOf(trackChain(score)) == std::vector{EffectKind::Equalizer, EffectKind::Compressor});
    CHECK(chain.current() == 0);
    CHECK(nameOfRow(chain, 0) == QStringLiteral("Equalizer"));
    CHECK(nameOfRow(chain, 1) == QStringLiteral("Compressor"));
    CHECK(chain.data(chain.index(1), EffectChainEditor::KindRole).toString() ==
          QStringLiteral("compressor"));
    CHECK(told.inserted == 2);
    CHECK(told.reset == 0);

    // Turned off: its row alone changes.
    chain.setCurrent(1);
    chain.setBypassed(1, true);
    CHECK(score.undoName() == ScoreDocument::tr("Turn effect off"));
    CHECK(trackChain(score)[1].bypassed);
    CHECK(bypassedRow(chain, 1));
    CHECK(chain.currentBypassed());
    CHECK(chain.currentName() == QStringLiteral("Compressor"));
    CHECK(told.changed == 1);

    // Moved first, the current card going with it.
    chain.move(1, 0);
    CHECK(score.undoName() == ScoreDocument::tr("Move effect"));
    CHECK(kindsOf(trackChain(score)) == std::vector{EffectKind::Compressor, EffectKind::Equalizer});
    CHECK(chain.current() == 0);
    CHECK(chain.currentBypassed());
    CHECK(told.reset == 0);

    // Removed: the current card stays on its effect.
    chain.setCurrent(1);
    chain.remove(0);
    CHECK(score.undoName() == ScoreDocument::tr("Remove effect"));
    CHECK(kindsOf(trackChain(score)) == std::vector{EffectKind::Equalizer});
    CHECK(chain.current() == 0);
    CHECK(told.removed == 1);

    // Each was one step: undone one by one, the rows follow.
    score.undo();
    CHECK(chain.count() == 2);
    CHECK(nameOfRow(chain, 0) == QStringLiteral("Compressor"));
    score.undo();
    CHECK(nameOfRow(chain, 0) == QStringLiteral("Equalizer"));
    CHECK(bypassedRow(chain, 1));
    score.undo();
    CHECK_FALSE(bypassedRow(chain, 1));
    CHECK(told.reset == 0);
    REQUIRE(song.undoAll());
    CHECK(song.unchanged());
    CHECK(chain.count() == 0);
    CHECK(chain.current() == -1);
}

TEST_CASE("effects chain: a parameter set is one step, a name not known does nothing",
          "[app][effects]") {
    SongToEdit song("new");
    ScoreDocument& score = song.score;
    EffectChainEditor chain;
    chain.setDocument(&score);
    REQUIRE(chain.add(QStringLiteral("utility")));
    const auto gain = ghostnote::core::parameterIndex(EffectKind::Utility, "gain").value_or(0);

    chain.setValue(0, QStringLiteral("gain"), -12.0);
    CHECK(score.undoName() == ScoreDocument::tr("Change effect"));
    CHECK(trackChain(score)[0].values[gain] == -12.0);
    CHECK(chain.data(chain.index(0), EffectChainEditor::AudibleRole).toBool());

    // Unknown kinds, parameters and rows change nothing.
    const bool modified = score.modified();
    const QString last = score.undoName();
    CHECK_FALSE(chain.add(QStringLiteral("wah")));
    chain.setValue(0, QStringLiteral("drive"), 1.0);
    chain.setValue(3, QStringLiteral("gain"), 1.0);
    chain.remove(5);
    chain.move(0, 4);
    chain.setBypassed(-1, true);
    CHECK(score.modified() == modified);
    CHECK(score.undoName() == last);
    CHECK(chain.count() == 1);
}

TEST_CASE("effects chain: the reverb bus's, the delay bus's and the master's", "[app][effects]") {
    SongToEdit song("new");
    ScoreDocument& score = song.score;
    EffectChainEditor chain;
    chain.setDocument(&score);
    REQUIRE(chain.add(QStringLiteral("eq")));

    chain.setChain(QStringLiteral("reverb"));
    CHECK(chain.track() == -1);
    CHECK(chain.count() == 0);
    CHECK(chain.current() == -1);
    REQUIRE(chain.add(QStringLiteral("limiter")));
    CHECK(kindsOf(score.song()->effects(ChainPlace::ofBus(Bus::Reverb))) ==
          std::vector{EffectKind::Limiter});

    chain.setChain(QStringLiteral("master"));
    REQUIRE(chain.add(QStringLiteral("compressor")));
    CHECK(kindsOf(score.song()->effects(ChainPlace::ofBus(Bus::Master))) ==
          std::vector{EffectKind::Compressor});
    CHECK(score.song()->effects(ChainPlace::ofBus(Bus::Delay)).empty());

    // A chain not known is the track's.
    chain.setChain(QStringLiteral("aux"));
    CHECK(chain.chain() == QStringLiteral("track"));
    CHECK(chain.count() == 1);
    CHECK(nameOfRow(chain, 0) == QStringLiteral("Equalizer"));
}

TEST_CASE("effects chain: the caret's track's, whichever track it is on", "[app][effects]") {
    SongToEdit song("band.gp");
    ScoreDocument& score = song.score;
    REQUIRE(score.song()->trackCount() > 1);
    EffectChainEditor chain;
    chain.setDocument(&score);
    score.setCaretTrack(0);
    REQUIRE(chain.add(QStringLiteral("saturation")));
    const std::size_t before = trackChain(score, 1).size();

    score.setCaretTrack(1);
    REQUIRE(song.laidOut());
    CHECK(chain.track() == 1);
    CHECK(chain.count() == static_cast<int>(before));
    CHECK(chain.current() == -1);
    REQUIRE(chain.add(QStringLiteral("delay")));
    CHECK(trackChain(score, 1).size() == before + 1);
    CHECK(trackChain(score, 0).size() == 1);

    score.setCaretTrack(0);
    REQUIRE(song.laidOut());
    CHECK(chain.track() == 0);
    CHECK(nameOfRow(chain, chain.count() - 1) == QStringLiteral("Saturation"));
}

TEST_CASE("effects chain: a chain of 16 takes no more, and says why", "[app][effects]") {
    SongToEdit song("new");
    ScoreDocument& score = song.score;
    EffectChainEditor chain;
    chain.setDocument(&score);
    QString refused;
    QObject::connect(&score, &ScoreDocument::editFailed,
                     [&refused](const QString& message) { refused = message; });

    for (int i = 0; i < chain.most(); ++i) {
        REQUIRE(chain.add(QStringLiteral("utility")));
    }
    CHECK(chain.full());
    CHECK(chain.count() == 16);
    CHECK_FALSE(chain.add(QStringLiteral("eq")));
    CHECK_FALSE(refused.isEmpty());
    CHECK(trackChain(score).size() == 16);

    // The kinds the Add menu lists: every one, each with a name.
    const QVariantList kinds = EffectChainEditor::kinds();
    CHECK(kinds.size() == static_cast<qsizetype>(ghostnote::core::kEnumCount<EffectKind>));
    for (const QVariant& kind : kinds) {
        CHECK_FALSE(kind.toMap().value(QStringLiteral("name")).toString().isEmpty());
    }
}

TEST_CASE("effects chain: the card chosen stays on its effect", "[app][effects]") {
    SongToEdit song("new");
    ScoreDocument& score = song.score;
    EffectChainEditor chain;
    chain.setDocument(&score);
    REQUIRE(chain.add(QStringLiteral("eq")));
    REQUIRE(chain.add(QStringLiteral("compressor")));
    REQUIRE(chain.add(QStringLiteral("reverb")));
    REQUIRE(chain.add(QStringLiteral("limiter")));

    // Another effect moved past it, or taken out before it.
    chain.setCurrent(2);
    chain.move(0, 3);
    CHECK(chain.current() == 1);
    CHECK(chain.currentName() == QStringLiteral("Reverb"));
    chain.move(3, 0);
    CHECK(chain.current() == 2);
    chain.setCurrent(3);
    chain.remove(0);
    CHECK(chain.current() == 2);
    CHECK(chain.currentName() == QStringLiteral("Limiter"));

    // Its own taken out: the one after it, or the one before at the end.
    chain.setCurrent(0);
    chain.remove(0);
    CHECK(chain.currentName() == QStringLiteral("Reverb"));
    chain.setCurrent(1);
    chain.remove(1);
    CHECK(chain.current() == 0);
    CHECK(chain.currentName() == QStringLiteral("Reverb"));
    chain.setCurrent(-1);
    CHECK(chain.currentName().isEmpty());
}

TEST_CASE("effects chain: the current card follows its effect through undo and redo",
          "[app][effects]") {
    SongToEdit song("new");
    ScoreDocument& score = song.score;
    EffectChainEditor chain;
    chain.setDocument(&score);
    REQUIRE(chain.add(QStringLiteral("utility")));
    REQUIRE(chain.add(QStringLiteral("compressor")));
    REQUIRE(chain.add(QStringLiteral("eq")));
    // Each card names its effect by the identifier the song gave it (ADR-0415).
    CHECK(chain.data(chain.index(0), EffectChainEditor::EffectIdRole).toUInt() == 1);
    CHECK(chain.data(chain.index(2), EffectChainEditor::EffectIdRole).toUInt() == 3);
    chain.setCurrent(1);
    CHECK(chain.currentId() == 2);
    int moved = 0;
    int reset = 0;
    QObject::connect(&chain, &EffectChainEditor::rowsMoved, [&moved] { ++moved; });
    QObject::connect(&chain, &EffectChainEditor::modelReset, [&reset] { ++reset; });

    // The eq moved first: told as a row moved, the compressor still current.
    chain.move(2, 0);
    CHECK(moved == 1);
    CHECK(chain.current() == 2);
    CHECK(chain.currentName() == QStringLiteral("Compressor"));

    // Undone and redone, the move is a move again and the card stays on it.
    score.undo();
    CHECK(moved == 2);
    CHECK(chain.current() == 1);
    CHECK(chain.currentName() == QStringLiteral("Compressor"));
    score.redo();
    CHECK(chain.current() == 2);

    // The utility before it removed, then put back by undo.
    chain.remove(1);
    CHECK(chain.current() == 1);
    CHECK(chain.currentName() == QStringLiteral("Compressor"));
    score.undo();
    CHECK(chain.current() == 2);
    CHECK(chain.currentName() == QStringLiteral("Compressor"));
    CHECK(reset == 0);
}

// ---- The full view (ADR-0413) ------------------------------------------------

TEST_CASE("effects view: a knob dragged is heard without an undo step, let go it is one",
          "[app][effects]") {
    SongToEdit song("new");
    ScoreDocument& score = song.score;
    EffectChainEditor chain;
    chain.setDocument(&score);
    REQUIRE(chain.add(QStringLiteral("utility")));
    const int gain =
        static_cast<int>(ghostnote::core::parameterIndex(EffectKind::Utility, "gain").value_or(0));
    chain.setOpenId(chain.currentId());
    REQUIRE(chain.open() == 0);
    const QString before = score.undoName();
    int previewed = 0;
    QObject::connect(&score, &ScoreDocument::effectPreviewed, [&previewed] { ++previewed; });

    // Dragged: playback is told, addressed by the effect's identifier; the
    // song and the history are not touched.
    CHECK(chain.preview(gain, -9.0));
    CHECK(chain.preview(gain, -12.0));
    CHECK(previewed == 2);
    CHECK(score.effectPreview().id == static_cast<ghostnote::core::EffectId>(chain.openId()));
    CHECK(score.effectPreview().place == ChainPlace::ofTrack(0));
    CHECK(score.effectPreview().parameter == static_cast<std::size_t>(gain));
    CHECK(score.effectPreview().value == -12.0);
    CHECK(trackChain(score)[0].values[static_cast<std::size_t>(gain)] == 0.0);
    CHECK(score.undoName() == before);
    // Out of range, what is heard is clamped as the song would keep it.
    CHECK(chain.preview(gain, 99.0));
    CHECK(score.effectPreview().value == 24.0);

    // Let go: one "Change effect", which one undo takes back.
    chain.commit(gain, -12.0);
    CHECK(score.undoName() == ScoreDocument::tr("Change effect"));
    CHECK(trackChain(score)[0].values[static_cast<std::size_t>(gain)] == -12.0);
    CHECK(chain.openValues().at(gain).toDouble() == -12.0);
    score.undo();
    CHECK(trackChain(score)[0].values[static_cast<std::size_t>(gain)] == 0.0);
    CHECK(score.undoName() == before);

    // Let go where it began: no step, and playback hears the song's value.
    previewed = 0;
    chain.preview(gain, -3.0);
    chain.commit(gain, 0.0);
    CHECK(score.undoName() == before);
    CHECK(previewed == 2);
    CHECK(score.effectPreview().value == 0.0);

    // Nothing previewed for a parameter the effect lacks, or with none open.
    CHECK_FALSE(chain.preview(99, 1.0));
    chain.setOpenId(0);
    CHECK_FALSE(chain.preview(gain, 1.0));
}

TEST_CASE("effects view: a value typed as its unit is written", "[app][effects]") {
    SongToEdit song("new");
    ScoreDocument& score = song.score;
    EffectChainEditor chain;
    chain.setDocument(&score);
    REQUIRE(chain.add(QStringLiteral("utility")));
    chain.setOpenId(chain.currentId());
    const int gain =
        static_cast<int>(ghostnote::core::parameterIndex(EffectKind::Utility, "gain").value_or(0));
    const int below = static_cast<int>(
        ghostnote::core::parameterIndex(EffectKind::Utility, "mono-below").value_or(0));
    CHECK(chain.parseValue(gain, QStringLiteral("-6 dB")) == -6.0);
    CHECK(chain.parseValue(below, QStringLiteral("A4")) == 440.0);
    CHECK(std::isnan(chain.parseValue(gain, QStringLiteral("loud"))));
    CHECK(chain.formatValue(gain, -6.0) == ghostnote::app::formatEffectValue(
                                               ghostnote::core::effectParameters(
                                                   EffectKind::Utility)[static_cast<std::size_t>(gain)],
                                               -6.0));
}

TEST_CASE("effects view: the header's switch and reset are one undo step each",
          "[app][effects]") {
    SongToEdit song("new");
    ScoreDocument& score = song.score;
    EffectChainEditor chain;
    chain.setDocument(&score);
    REQUIRE(chain.add(QStringLiteral("compressor")));
    chain.setOpenId(chain.currentId());
    CHECK(chain.openAtDefaults());
    const QString before = score.undoName();

    chain.setOpenBypassed(true);
    CHECK(chain.openBypassed());
    CHECK(trackChain(score)[0].bypassed);
    CHECK(score.undoName() == ScoreDocument::tr("Turn effect off"));
    score.undo();
    CHECK_FALSE(trackChain(score)[0].bypassed);
    CHECK(score.undoName() == before);

    // Two values moved, one reset puts both back; one undo brings both.
    const auto threshold =
        ghostnote::core::parameterIndex(EffectKind::Compressor, "threshold").value_or(0);
    const auto ratio = ghostnote::core::parameterIndex(EffectKind::Compressor, "ratio").value_or(0);
    chain.commit(static_cast<int>(threshold), -30.0);
    chain.commit(static_cast<int>(ratio), 8.0);
    CHECK_FALSE(chain.openAtDefaults());
    chain.resetOpen();
    CHECK(score.undoName() == ScoreDocument::tr("Reset effect"));
    CHECK(chain.openAtDefaults());
    score.undo();
    CHECK(trackChain(score)[0].values[threshold] == -30.0);
    CHECK(trackChain(score)[0].values[ratio] == 8.0);
    CHECK(score.undoName() == ScoreDocument::tr("Change effect"));

    // A section's reset: only its values, one step; at its defaults it adds
    // none.
    const QVariantList sections = chain.openSections();
    REQUIRE_FALSE(sections.isEmpty());
    int holding = -1;
    for (int s = 0; s < sections.size(); ++s) {
        for (const QVariant& parameter : sections[s].toMap()[QStringLiteral("parameters")].toList()) {
            if (parameter.toMap()[QStringLiteral("place")].toInt() == static_cast<int>(threshold)) {
                holding = s;
            }
        }
    }
    REQUIRE(holding >= 0);
    CHECK_FALSE(chain.sectionAtDefaults(holding));
    chain.resetSection(holding);
    CHECK(chain.sectionAtDefaults(holding));
    CHECK(trackChain(score)[0].values[threshold] ==
          ghostnote::core::effectParameters(EffectKind::Compressor)[threshold].initial);
    const QString afterReset = score.undoName();
    chain.resetSection(holding);
    CHECK(score.undoName() == afterReset);
}

TEST_CASE("effects view: open by its effect's identifier, through moves, undo and removal",
          "[app][effects]") {
    SongToEdit song("new");
    ScoreDocument& score = song.score;
    EffectChainEditor chain;
    chain.setDocument(&score);
    REQUIRE(chain.add(QStringLiteral("utility")));
    REQUIRE(chain.add(QStringLiteral("compressor")));
    REQUIRE(chain.add(QStringLiteral("reverb")));
    chain.setCurrent(1);
    const int id = chain.currentId();
    chain.setOpenId(id);
    CHECK(chain.open() == 1);
    CHECK(chain.openKind() == QStringLiteral("compressor"));
    CHECK(chain.view() == QStringLiteral("track:%1").arg(id));

    // Moved, the view stays on its effect.
    chain.move(1, 2);
    CHECK(chain.openId() == id);
    CHECK(chain.open() == 2);
    CHECK(chain.openKind() == QStringLiteral("compressor"));
    chain.remove(0);
    CHECK(chain.open() == 1);
    score.undo();
    CHECK(chain.open() == 2);

    // Another chain shown keeps the view, shown again with its chain.
    chain.setChain(QStringLiteral("master"));
    CHECK(chain.open() == -1);
    chain.setChain(QStringLiteral("track"));
    CHECK(chain.open() == 2);

    // Its effect taken out: the view closes, and stays closed through undo.
    chain.remove(2);
    CHECK(chain.openId() == 0);
    CHECK(chain.open() == -1);
    CHECK(chain.view().isEmpty());

    // The view kept from one run to the next opens it again.
    score.undo();
    EffectChainEditor again;
    again.setDocument(&score);
    again.setView(QStringLiteral("track:%1").arg(id));
    CHECK(again.chain() == QStringLiteral("track"));
    CHECK(again.openKind() == QStringLiteral("compressor"));
    again.setView(QStringLiteral("nonsense"));
    CHECK(again.openId() == 0);
}
