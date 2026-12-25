// SPDX-License-Identifier: AGPL-3.0-or-later
// A chain of mixing effects as the lower panel's Effects tab edits it
// (ADR-0413): effects added, turned off, moved and removed, each one undo
// step of core's edits that the song keeps; the cards of the others staying
// while one changes; the card chosen staying on its effect; the caret's
// track's chain, a bus's and the master's; and a chain of 16 refused.
#include <ghostnote/core/effect_kind_facts.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/names.hpp>
#include <ghostnote/core/song.hpp>

#include "effect_chain_editor.hpp"
#include "mix_lane.hpp"
#include "score_document.hpp"
#include "songs_to_edit.hpp"
#include <QCoreApplication>
#include <QList>
#include <QModelIndex>
#include <QObject>
#include <QString>
#include <QVariant>
#include <QVariantList>
#include <QVariantMap>
#include <catch2/catch_approx.hpp>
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
        // Rows that only stand at another place (RowRole) are not counted.
        QObject::connect(&chain, &EffectChainEditor::dataChanged,
                         [this](const QModelIndex&, const QModelIndex&, const QList<int>& roles) {
                             changed += roles.isEmpty() ? 1 : 0;
                         });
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
    CHECK_FALSE(chain.add(QStringLiteral("wobble")));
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

TEST_CASE("effects chain: a song with fewer tracks takes the place of the one shown",
          "[app][effects]") {
    SongToEdit band("band.gp");
    SongToEdit solo("new");
    REQUIRE(band.score.song()->trackCount() > 1);
    REQUIRE(solo.score.song()->trackCount() == 1);
    EffectChainEditor chain;
    chain.setDocument(&band.score);
    chain.setPinnedTrack(1);
    REQUIRE(chain.add(QStringLiteral("compressor")));
    const auto id = static_cast<int>(trackChain(band.score, 1).back().id);
    REQUIRE_FALSE(chain.macroText(id, 0, 0.5).isEmpty());

    // The window reads the effect it shows as soon as it hears of the song.
    int read = 0;
    const auto readEffect = [&] {
        ++read;
        CHECK(chain.macroText(id, 0, 0.5).isEmpty());
    };
    QObject::connect(&chain, &EffectChainEditor::pinnedTrackChanged, readEffect);
    QObject::connect(&chain, &EffectChainEditor::documentChanged, readEffect);
    chain.setDocument(&solo.score);
    CHECK(read == 2);
    CHECK(chain.track() == 0);
    CHECK(chain.count() == 0);

    // Another song in the same document is told the same way.
    solo.score.newSong(QStringLiteral("electric-guitar"));
    REQUIRE(solo.laidOut());
    CHECK(read == 3);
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

    // The kinds the Add menu lists: every one a chain takes (core's row of
    // each kind says which; not the ones that sit only in a rig), each with a
    // name.
    const QVariantList kinds = EffectChainEditor::kinds();
    CHECK(static_cast<std::size_t>(kinds.size()) == ghostnote::core::chainKindCount());
    for (const QVariant& kind : kinds) {
        CHECK(kind.toMap().value(QStringLiteral("kind")).toString() != QStringLiteral("cabinet"));
    }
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

TEST_CASE("effects chain: a card's number follows it when others are added, moved or removed",
          "[app][effects]") {
    SongToEdit song("new");
    ScoreDocument& score = song.score;
    EffectChainEditor chain;
    chain.setDocument(&score);
    REQUIRE(chain.add(QStringLiteral("delay")));
    REQUIRE(chain.add(QStringLiteral("reverb")));
    REQUIRE(chain.add(QStringLiteral("compressor")));

    // What a card holds of its row, kept as a view keeps it: read when the
    // card is made and again only when the list says it changed.
    std::vector<int> cards;
    const auto rowAt = [&chain](int row) {
        return chain.data(chain.index(row), EffectChainEditor::RowRole).toInt();
    };
    const auto readAll = [&] {
        cards.clear();
        for (int row = 0; row < chain.count(); ++row) {
            cards.push_back(rowAt(row));
        }
    };
    readAll();
    QObject::connect(&chain, &EffectChainEditor::modelReset, readAll);
    QObject::connect(&chain, &EffectChainEditor::rowsInserted,
                     [&](const QModelIndex&, int first, int) {
                         cards.insert(cards.begin() + first, rowAt(first));
                     });
    QObject::connect(
        &chain, &EffectChainEditor::rowsRemoved,
        [&](const QModelIndex&, int first, int) { cards.erase(cards.begin() + first); });
    QObject::connect(&chain, &EffectChainEditor::rowsMoved,
                     [&](const QModelIndex&, int from, int, const QModelIndex&, int to) {
                         const int card = cards[static_cast<std::size_t>(from)];
                         cards.erase(cards.begin() + from);
                         cards.insert(cards.begin() + (to > from ? to - 1 : to), card);
                     });
    QObject::connect(&chain, &EffectChainEditor::dataChanged,
                     [&](const QModelIndex& first, const QModelIndex& last) {
                         for (int row = first.row(); row <= last.row(); ++row) {
                             cards[static_cast<std::size_t>(row)] = rowAt(row);
                         }
                     });

    chain.remove(0);
    CHECK(cards == std::vector{0, 1});
    chain.move(0, 1);
    CHECK(cards == std::vector{0, 1});
    REQUIRE(chain.add(QStringLiteral("eq"), 0));
    CHECK(cards == std::vector{0, 1, 2});
    score.undo();
    CHECK(cards == std::vector{0, 1});
    score.undo();
    score.undo();
    CHECK(cards == std::vector{0, 1, 2});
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
    CHECK(
        chain.formatValue(gain, -6.0) ==
        ghostnote::app::withLocalDecimals(ghostnote::app::formatEffectValue(
            ghostnote::core::effectParameters(EffectKind::Utility)[static_cast<std::size_t>(gain)],
            -6.0)));
}

TEST_CASE("effects view: the header's switch and reset are one undo step each", "[app][effects]") {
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
        for (const QVariant& parameter :
             sections[s].toMap()[QStringLiteral("parameters")].toList()) {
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

TEST_CASE("effects view: a view open in one song is not open in the next", "[app][effects]") {
    // Another song whose effect has the same identifier as the first one's.
    SongToEdit other("new");
    EffectChainEditor there;
    there.setDocument(&other.score);
    REQUIRE(there.add(QStringLiteral("eq")));

    ScoreDocument score;
    EffectChainEditor chain;
    chain.setDocument(&score);
    // The view kept from the last run, set while no song shows, is for the first.
    chain.setView(QStringLiteral("track:1"));
    score.newSong(QStringLiteral("electric-guitar"));
    REQUIRE(chain.add(QStringLiteral("eq")));
    CHECK(chain.openId() == 1);
    CHECK(chain.open() == 0);

    // A new song in the same document.
    score.newSong(QStringLiteral("electric-guitar"));
    CHECK(chain.openId() == 0);
    CHECK(chain.view().isEmpty());

    // Another song's tab.
    REQUIRE(chain.add(QStringLiteral("eq")));
    chain.setCurrent(0);
    chain.setOpenId(chain.currentId());
    REQUIRE(chain.open() == 0);
    chain.setDocument(&other.score);
    CHECK(chain.openId() == 0);
    CHECK(chain.open() == -1);
}

namespace {

int idOfRow(const EffectChainEditor& chain, int row) {
    return chain.data(chain.index(row), EffectChainEditor::EffectIdRole).toInt();
}

QVariantList macrosOfRow(const EffectChainEditor& chain, int row) {
    return chain.data(chain.index(row), EffectChainEditor::MacrosRole).toList();
}

std::size_t parameterOf(EffectKind kind, const char* name) {
    return ghostnote::core::parameterIndex(kind, name).value_or(0);
}

} // namespace

TEST_CASE("effects faces: a card holds its kind's macros, read from the song", "[app][effects]") {
    SongToEdit song("new");
    ScoreDocument& score = song.score;
    EffectChainEditor chain;
    chain.setDocument(&score);
    REQUIRE(chain.add(QStringLiteral("compressor")));
    REQUIRE(chain.add(QStringLiteral("limiter")));

    CHECK(chain.data(chain.index(0), EffectChainEditor::MacroCountRole).toInt() == 4);
    CHECK(chain.data(chain.index(1), EffectChainEditor::MacroCountRole).toInt() == 3);
    const QVariantList macros = macrosOfRow(chain, 0);
    REQUIRE(macros.size() == 4);
    CHECK(macros[0].toMap()[QStringLiteral("name")].toString() ==
          QCoreApplication::translate("ghostnote::app::EffectMacro", "Amount"));
    CHECK(macros[0].toMap()[QStringLiteral("effectId")].toInt() == idOfRow(chain, 0));
    // The output macro is in the middle at the default makeup, with its lead's value written.
    const QVariantMap output = macros[2].toMap();
    CHECK(output[QStringLiteral("position")].toDouble() == Catch::Approx(0.5));
    CHECK(output[QStringLiteral("initial")].toDouble() == Catch::Approx(0.5));
    CHECK(output[QStringLiteral("origin")].toDouble() == Catch::Approx(0.5));
    CHECK(output[QStringLiteral("text")].toString() ==
          chain.macroText(idOfRow(chain, 0), output[QStringLiteral("macroPlace")].toInt(), 0.5));
    // The macro's text follows the position it is asked at.
    CHECK(chain.macroText(idOfRow(chain, 0), 2, 1.0) != chain.macroText(idOfRow(chain, 0), 2, 0.0));
    CHECK(chain.macroText(99, 2, 0.5).isEmpty());
    CHECK(chain.macroText(idOfRow(chain, 0), 40, 0.5).isEmpty());
}

TEST_CASE("effects faces: a macro dragged is heard without an undo step, let go it is one",
          "[app][effects]") {
    SongToEdit song("new");
    ScoreDocument& score = song.score;
    EffectChainEditor chain;
    chain.setDocument(&score);
    REQUIRE(chain.add(QStringLiteral("compressor")));
    const int id = idOfRow(chain, 0);
    const std::size_t threshold = parameterOf(EffectKind::Compressor, "threshold");
    const std::size_t ratio = parameterOf(EffectKind::Compressor, "ratio");
    const QString before = score.undoName();
    const std::vector<double> start = trackChain(score)[0].values;
    std::vector<std::size_t> heard;
    QObject::connect(&score, &ScoreDocument::effectPreviewed,
                     [&heard, &score] { heard.push_back(score.effectPreview().parameter); });

    // Dragged: each parameter the macro moves is handed to playback by the
    // effect's identifier; the song and the history are untouched.
    CHECK(chain.previewMacro(id, 0, 0.75));
    REQUIRE(heard.size() == 2);
    CHECK(heard[0] == threshold);
    CHECK(heard[1] == ratio);
    CHECK(score.effectPreview().id == static_cast<ghostnote::core::EffectId>(id));
    CHECK(score.effectPreview().place == ChainPlace::ofTrack(0));
    CHECK(trackChain(score)[0].values == start);
    CHECK(score.undoName() == before);

    // Let go: one "Change effect" for both, one undo takes both back.
    chain.commitMacro(id, 0, 0.75);
    CHECK(score.undoName() == ScoreDocument::tr("Change effect"));
    CHECK(trackChain(score)[0].values[threshold] == Catch::Approx(-30.0));
    CHECK(trackChain(score)[0].values[ratio] != start[ratio]);
    const QVariantMap amount = macrosOfRow(chain, 0)[0].toMap();
    CHECK(amount[QStringLiteral("position")].toDouble() == Catch::Approx(0.75));
    score.undo();
    CHECK(trackChain(score)[0].values == start);
    CHECK(score.undoName() == before);

    // Let go where it began: no step, and playback hears the song's values.
    heard.clear();
    chain.previewMacro(id, 0, 0.9);
    chain.commitMacro(id, 0,
                      macrosOfRow(chain, 0)[0].toMap()[QStringLiteral("position")].toDouble());
    CHECK(score.undoName() == before);
    REQUIRE(heard.size() == 4);
    CHECK(score.effectPreview().value == start[ratio]);

    // A drag given up does the same; a macro or an effect that is not there
    // hands nothing over.
    heard.clear();
    chain.previewMacro(id, 0, 0.1);
    chain.endMacroPreview(id, 0);
    CHECK(score.effectPreview().value == start[ratio]);
    heard.clear();
    CHECK_FALSE(chain.previewMacro(id, 9, 0.5));
    CHECK_FALSE(chain.previewMacro(77, 0, 0.5));
    CHECK_FALSE(chain.previewMacro(id, 0, std::nan("")));
    CHECK(heard.empty());
}

TEST_CASE("effects faces: the face follows a parameter edited in the full view", "[app][effects]") {
    SongToEdit song("new");
    ScoreDocument& score = song.score;
    EffectChainEditor chain;
    chain.setDocument(&score);
    REQUIRE(chain.add(QStringLiteral("compressor")));
    REQUIRE(chain.add(QStringLiteral("saturation")));
    const int compressor = idOfRow(chain, 0);
    const std::size_t threshold = parameterOf(EffectKind::Compressor, "threshold");
    chain.setOpenId(compressor);
    const double was = macrosOfRow(chain, 0)[0].toMap()[QStringLiteral("position")].toDouble();

    int changed = 0;
    int other = 0;
    QObject::connect(
        &chain, &EffectChainEditor::dataChanged,
        [&changed, &other](const QModelIndex& at) { (at.row() == 0 ? changed : other)++; });
    chain.commit(static_cast<int>(threshold), -10.0);
    // The card told of the change, the other card not, and the macro reads
    // what the threshold says: -10 dB is a quarter of the way to -40.
    CHECK(changed == 1);
    CHECK(other == 0);
    const double now = macrosOfRow(chain, 0)[0].toMap()[QStringLiteral("position")].toDouble();
    CHECK(now != was);
    CHECK(now == Catch::Approx(0.25));
    // The open view's own macros say the same.
    CHECK(chain.openMacros()[0].toMap()[QStringLiteral("position")].toDouble() ==
          Catch::Approx(0.25));

    // The other way: a macro moved shows in the view's values.
    chain.commitMacro(compressor, 0, 1.0);
    CHECK(chain.openValues().at(static_cast<int>(threshold)).toDouble() == Catch::Approx(-40.0));
}

TEST_CASE("effects faces: an effect's macros are addressed by identifier, through moves",
          "[app][effects]") {
    SongToEdit song("new");
    ScoreDocument& score = song.score;
    EffectChainEditor chain;
    chain.setDocument(&score);
    REQUIRE(chain.add(QStringLiteral("saturation")));
    REQUIRE(chain.add(QStringLiteral("utility")));
    const int utility = idOfRow(chain, 1);
    const std::size_t gain = parameterOf(EffectKind::Utility, "gain");
    std::size_t previewedId = 0;
    QObject::connect(&score, &ScoreDocument::effectPreviewed,
                     [&] { previewedId = score.effectPreview().id; });

    chain.move(1, 0);
    REQUIRE(idOfRow(chain, 0) == utility);
    // The macro is the utility's still, not the effect now second.
    CHECK(chain.previewMacro(utility, 0, 1.0));
    CHECK(previewedId == static_cast<std::size_t>(utility));
    chain.commitMacro(utility, 0, 1.0);
    CHECK(trackChain(score)[0].kind == EffectKind::Utility);
    CHECK(trackChain(score)[0].values[gain] == Catch::Approx(12.0));
    CHECK(trackChain(score)[1].kind == EffectKind::Saturation);
}

TEST_CASE("effects faces: pointing at a macro lights what it moves in the open view",
          "[app][effects]") {
    SongToEdit song("new");
    ScoreDocument& score = song.score;
    EffectChainEditor chain;
    chain.setDocument(&score);
    REQUIRE(chain.add(QStringLiteral("compressor")));
    REQUIRE(chain.add(QStringLiteral("saturation")));
    const int compressor = idOfRow(chain, 0);
    const int saturation = idOfRow(chain, 1);
    int told = 0;
    QObject::connect(&chain, &EffectChainEditor::litChanged, [&told] { ++told; });

    // Nothing open: nothing to light.
    chain.lightMacro(compressor, 0);
    CHECK(chain.lit().isEmpty());
    CHECK(told == 0);

    chain.setOpenId(compressor);
    chain.lightMacro(compressor, 0); // amount: threshold and ratio
    REQUIRE(chain.lit().size() == 2);
    CHECK(chain.lit()[0].toInt() ==
          static_cast<int>(parameterOf(EffectKind::Compressor, "threshold")));
    CHECK(chain.lit()[1].toInt() == static_cast<int>(parameterOf(EffectKind::Compressor, "ratio")));
    CHECK(told == 1);
    chain.lightMacro(compressor, 0); // the same again says nothing
    CHECK(told == 1);
    // Another effect's macro is no business of the open view.
    chain.lightMacro(saturation, 0);
    CHECK(chain.lit().isEmpty());
    CHECK(told == 2);
    chain.lightMacro(compressor, 2);
    CHECK(chain.lit().size() == 1);
    chain.lightMacro(compressor, -1);
    CHECK(chain.lit().isEmpty());

    // Closing the view or opening another puts the lights out.
    chain.lightMacro(compressor, 0);
    chain.setOpenId(saturation);
    CHECK(chain.lit().isEmpty());
}
