// SPDX-License-Identifier: AGPL-3.0-or-later
// The side panel's state over an open score: the note it is on, what that has,
// and the edits its buttons make.
#include "panel_sample.hpp"
#include "songs_to_edit.hpp"
#include "symbol_panel.hpp"
#include <QObject>
#include <catch2/catch_test_macros.hpp>

using namespace ghostnote::app;
using ghostnote::app::testing::SongToEdit;

namespace {

struct Panel {
    SongToEdit song{"new"};
    SymbolPanel panel;

    Panel() {
        panel.setDocument(&song.score);
        panel.setEditor(&song.editor);
        song.score.typeDigit(5);
        REQUIRE(song.laidOut());
    }
    PanelSymbolState& at(const char* id) {
        PanelSymbolState* symbol = panel.symbol(QString::fromUtf8(id));
        REQUIRE(symbol != nullptr);
        return *symbol;
    }
};

} // namespace

TEST_CASE("symbol panel: the note, what it has and the edits follow the caret") {
    Panel test;
    SymbolPanel& panel = test.panel;
    CHECK(panel.player() == QStringLiteral("guitar"));
    CHECK(panel.hasCaret());
    CHECK_FALSE(panel.note().isEmpty());
    CHECK(panel.place().contains(QStringLiteral("5")));

    int said = 0;
    QObject::connect(&panel, &SymbolPanel::said, [&said] { ++said; });
    PanelSymbolState& bend = test.at("bend");
    CHECK(bend.form().isEmpty());
    panel.apply(QStringLiteral("bend"), QStringLiteral("bend"), 300);
    REQUIRE(test.song.laidOut());
    CHECK(bend.form() == QStringLiteral("bend"));
    CHECK(bend.amount() == 300);
    CHECK(bend.title().endsWith(QStringLiteral("1½")));
    CHECK(said == 1);
    CHECK(panel.present().contains(QVariant::fromValue(&bend)));
    CHECK_FALSE(panel.presentGroups().isEmpty());

    // The amount again leaves it; the same form asked for from its card takes
    // it off.
    panel.apply(QStringLiteral("bend"), QStringLiteral("bend"), 300, true);
    CHECK(bend.form() == QStringLiteral("bend"));
    panel.apply(QStringLiteral("bend"), QStringLiteral("bend"));
    REQUIRE(test.song.laidOut());
    CHECK(bend.form().isEmpty());

    // One step back each.
    test.song.score.undo();
    REQUIRE(test.song.laidOut());
    CHECK(bend.form() == QStringLiteral("bend"));
    CHECK(bend.amount() == 300);
}

TEST_CASE("symbol panel: what a click replaces is one undo step") {
    Panel test;
    test.song.score.typeDigit(7);
    test.panel.apply(QStringLiteral("vibrato"), QStringLiteral("wide"));
    REQUIRE(test.song.laidOut());
    CHECK(test.at("vibrato").form() == QStringLiteral("wide"));
    CHECK(test.panel.replaced(QStringLiteral("vibrato"), QStringLiteral("slight")).size() > 0);
    test.panel.apply(QStringLiteral("vibrato"), QStringLiteral("slight"));
    REQUIRE(test.song.laidOut());
    CHECK(test.at("vibrato").form() == QStringLiteral("slight"));
    test.song.score.undo();
    REQUIRE(test.song.laidOut());
    CHECK(test.at("vibrato").form() == QStringLiteral("wide"));
}

TEST_CASE("symbol panel: the instrument decides what is offered") {
    Panel test;
    int changed = 0;
    QObject::connect(&test.panel, &SymbolPanel::playerChanged, [&changed] { ++changed; });
    test.song.score.newSong(QStringLiteral("drum-kit"));
    REQUIRE(test.song.laidOut());
    CHECK(changed == 1);
    CHECK(test.panel.player() == QStringLiteral("drums"));
    for (const QVariant& group : test.panel.groups()) {
        for (const QVariant& symbol : group.toMap().value(QStringLiteral("symbols")).toList()) {
            CHECK(symbol.value<PanelSymbolState*>()->id() != QStringLiteral("bend"));
        }
    }
    CHECK_FALSE(test.panel.foreign(QStringLiteral("bend")).isEmpty());
}

TEST_CASE("symbol panel: pinned symbols come first and the view is one of three") {
    Panel test;
    test.panel.togglePinned(QStringLiteral("trill"));
    REQUIRE_FALSE(test.panel.quick().isEmpty());
    CHECK(test.panel.quick().front().value<PanelSymbolState*>()->id() == QStringLiteral("trill"));
    test.panel.togglePinned(QStringLiteral("trill"));
    CHECK(test.panel.pinned().isEmpty());
    test.panel.setView(QStringLiteral("all"));
    CHECK(test.panel.view() == QStringLiteral("all"));
    test.panel.setView(QStringLiteral("nothing"));
    CHECK(test.panel.view() == QStringLiteral("all"));
}

TEST_CASE("symbol panel: every form with a sample has a picture with its sign on it") {
    REQUIRE(ScoreDocument::musicFont() != nullptr);
    for (const SymbolPlayer player :
         {SymbolPlayer::Guitar, SymbolPlayer::Bass, SymbolPlayer::Keys, SymbolPlayer::Drums}) {
        for (const SymbolGroup& group : symbolSet(player).groups) {
            for (const Symbol symbol : group.symbols) {
                const SymbolEntry entry = symbolEntry(symbol, player);
                if (!hasSample(symbol)) {
                    continue;
                }
                for (const SymbolForm& form : entry.forms) {
                    INFO(entry.id << " " << form.id);
                    const PanelSample sample = panelSample(symbol, form.id, entry.amount, player,
                                                           *ScoreDocument::musicFont());
                    CHECK(sample.width > 0);
                    CHECK(sample.height > 0);
                    const auto& marks = sample.marks;
                    CHECK(marks.glyphs.size() + marks.lines.size() + marks.beams.size() +
                              marks.texts.size() + marks.curves.size() + marks.polygons.size() >
                          0);
                }
            }
        }
    }
}
