// SPDX-License-Identifier: AGPL-3.0-or-later
// The Song panel as it is pressed (ADR-0499): its tiles change what the song
// starts with, and its outline names, reaches and loops the sections.
#include <ghostnote/core/song.hpp>

#include "songs_to_edit.hpp"
#include <QCoreApplication>
#include <QKeyEvent>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QUrl>
#include <QVariant>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <memory>
#include <vector>

namespace {

using ghostnote::app::ScoreDocument;
using ghostnote::app::testing::SongToEdit;

void gather(QQuickItem* from, const QString& name, std::vector<QQuickItem*>& found) {
    if (from->objectName() == name && from->isVisible()) {
        found.push_back(from);
    }
    const QList<QQuickItem*> children = from->childItems();
    for (QQuickItem* child : children) {
        gather(child, name, found);
    }
}

/// The song panel of a new song of twelve measures, in a window of its own.
struct Panel {
    SongToEdit edited{"new"};
    ScoreDocument& score = edited.score;
    QQmlEngine engine;
    QQuickWindow window;
    std::unique_ptr<QObject> made;
    QQuickItem* pane = nullptr;

    Panel() {
        score.setMeasureCount(12);
        window.resize(400, 700);
        QQmlComponent component(&engine);
        component.setData(R"(import Ghostnote.App
SongPane {
    property int asked: -1
    property string looped
    property string chosen
    onMeasureRequested: measure => asked = measure
    onSectionRequested: (first, last) => chosen = first + "-" + last
    onLoopRequested: (first, last) => looped = first + "-" + last
})",
                          QUrl());
        INFO(component.errorString().toStdString());
        REQUIRE(component.isReady());
        made.reset(component.createWithInitialProperties(
            {{QStringLiteral("document"), QVariant::fromValue(&score)},
             {QStringLiteral("width"), 320.0},
             {QStringLiteral("height"), 680.0}}));
        pane = qobject_cast<QQuickItem*>(made.get());
        REQUIRE(pane != nullptr);
        pane->setParentItem(window.contentItem());
        window.show();
        window.requestActivate();
        settle();
    }

    /// Lets the list make its rows, which it does as the window is drawn.
    void settle() {
        for (int turn = 0; turn < 3; ++turn) {
            QCoreApplication::processEvents();
            window.grabWindow();
        }
    }
    std::vector<QQuickItem*> all(const char* name) {
        std::vector<QQuickItem*> found;
        gather(pane, QString::fromLatin1(name), found);
        return found;
    }
    QQuickItem* item(const char* name) {
        const auto found = all(name);
        INFO(name);
        REQUIRE(found.size() == 1);
        return found.front();
    }
    /// The outline's row of a measure, 0-based.
    QQuickItem* row(int measure) {
        const auto rows = all("songOutlineRow");
        const auto found = std::ranges::find_if(rows, [measure](const QQuickItem* each) {
            return each->property("measure").toInt() == measure;
        });
        INFO(measure);
        REQUIRE(found != rows.end());
        return *found;
    }
    void press(QQuickItem* button) {
        REQUIRE(QMetaObject::invokeMethod(button, "click"));
        settle();
    }
    void type(int key, const QString& text = {}) {
        for (const auto kind : {QEvent::KeyPress, QEvent::KeyRelease}) {
            QKeyEvent event(kind, key, Qt::NoModifier, text);
            QCoreApplication::sendEvent(&window, &event);
        }
        settle();
    }
    [[nodiscard]] QString section(int measure) const { return score.sectionAt(measure); }
};

} // namespace

TEST_CASE("Song panel: a tile opens the card that changes what the song starts with",
          "[app][song-panel]") {
    Panel panel;
    ScoreDocument& score = panel.score;
    CHECK(panel.all("songTempo").empty());

    // The tempo takes the keyboard at once.
    panel.press(panel.item("songTempoTile"));
    REQUIRE(panel.all("songTempo").size() == 1);
    CHECK(panel.window.activeFocusItem() != nullptr);
    panel.type(Qt::Key_9, QStringLiteral("9"));
    panel.type(Qt::Key_6, QStringLiteral("6"));
    panel.type(Qt::Key_Return, QStringLiteral("\r"));
    CHECK(score.tempo() == 96.0);

    // One card at a time; Escape closes it and leaves its tile the keyboard.
    panel.press(panel.item("songKeyTile"));
    CHECK(panel.all("songTempo").empty());
    REQUIRE(QMetaObject::invokeMethod(panel.item("songMode"), "activated", Q_ARG(int, 1)));
    CHECK(score.keyMinor());
    panel.item("songMode")->forceActiveFocus();
    panel.type(Qt::Key_Escape);
    CHECK(panel.all("songMode").empty());
    CHECK(panel.window.activeFocusItem() == panel.item("songKeyTile"));

    panel.press(panel.item("songTimeTile"));
    REQUIRE(QMetaObject::invokeMethod(panel.item("songBeats"), "activated", Q_ARG(int, 4)));
    CHECK(score.timeNumerator() == 5);
    CHECK(score.timeDenominator() == 4);
}

TEST_CASE("Song panel: a section is named in its row, and is none before", "[app][song-panel]") {
    Panel panel;
    ScoreDocument& score = panel.score;
    score.caretToMeasure(4);
    panel.settle();
    CHECK(panel.all("songOutlineRow").empty());

    // Given up, it leaves nothing.
    panel.press(panel.item("songFirstSection"));
    CHECK(panel.item("songSectionName")->hasActiveFocus());
    panel.type(Qt::Key_S, QStringLiteral("s"));
    panel.type(Qt::Key_Escape);
    CHECK(panel.section(4).isEmpty());
    CHECK(panel.all("songOutlineRow").empty());

    panel.press(panel.item("songFirstSection"));
    panel.type(Qt::Key_S, QStringLiteral("s"));
    panel.type(Qt::Key_Return, QStringLiteral("\r"));
    CHECK(panel.section(4) == QStringLiteral("s"));
    CHECK(panel.all("songSectionName").empty());
    CHECK(panel.row(4)->hasActiveFocus());
    // A section starts there already.
    CHECK_FALSE(panel.item("songAddSection")->isEnabled());

    // F2 names it again, over the whole name; undone in one step.
    panel.type(Qt::Key_F2);
    REQUIRE(panel.item("songSectionName")->hasActiveFocus());
    panel.type(Qt::Key_B, QStringLiteral("b"));
    panel.type(Qt::Key_Return, QStringLiteral("\r"));
    CHECK(panel.section(4) == QStringLiteral("b"));
    score.undo();
    CHECK(panel.section(4) == QStringLiteral("s"));

    // Emptied, the section goes.
    panel.settle();
    panel.row(4)->forceActiveFocus();
    panel.type(Qt::Key_F2);
    panel.type(Qt::Key_Backspace);
    panel.type(Qt::Key_Return, QStringLiteral("\r"));
    CHECK(panel.section(4).isEmpty());
}

TEST_CASE("Song panel: the outline goes to a section, and its rows are walked with the arrows",
          "[app][song-panel]") {
    Panel panel;
    ScoreDocument& score = panel.score;
    score.setSection(0, QStringLiteral("Intro"));
    score.setSection(4, QStringLiteral("Solo"));
    score.setTempoFrom(6, 90);
    panel.settle();
    REQUIRE(panel.all("songOutlineRow").size() == 3);

    // A section is chosen whole, for the loop to repeat; a change of tempo is
    // only gone to.
    panel.press(panel.row(4));
    CHECK(panel.pane->property("chosen").toString() == QStringLiteral("4-11"));
    panel.press(panel.row(6));
    CHECK(panel.pane->property("asked").toInt() == 6);
    CHECK(panel.pane->property("chosen").toString() == QStringLiteral("4-11"));

    panel.row(4)->forceActiveFocus();
    panel.type(Qt::Key_Down);
    CHECK(panel.row(6)->hasActiveFocus());
    panel.type(Qt::Key_Up);
    panel.type(Qt::Key_Up);
    CHECK(panel.row(0)->hasActiveFocus());
}

TEST_CASE("Song panel: the menu of a section is about that section", "[app][song-panel]") {
    Panel panel;
    ScoreDocument& score = panel.score;
    score.setSection(0, QStringLiteral("Intro"));
    score.setSection(4, QStringLiteral("Riff"));
    score.setSection(8, QStringLiteral("Solo"));
    panel.settle();

    const auto choose = [&panel](int item) {
        panel.row(4)->forceActiveFocus();
        panel.type(Qt::Key_Menu);
        auto* menu = panel.made->findChild<QObject*>(QStringLiteral("songSectionMenu"));
        REQUIRE(menu != nullptr);
        QQuickItem* chosen = nullptr;
        REQUIRE(QMetaObject::invokeMethod(menu, "itemAt", Q_RETURN_ARG(QQuickItem*, chosen),
                                          Q_ARG(int, item)));
        REQUIRE(chosen != nullptr);
        REQUIRE(QMetaObject::invokeMethod(chosen, "triggered"));
        QMetaObject::invokeMethod(menu, "close");
        panel.settle();
    };
    choose(0);
    CHECK(panel.pane->property("asked").toInt() == 4);
    choose(2);
    CHECK(panel.pane->property("looped").toString() == QStringLiteral("4-7"));
    choose(1);
    CHECK(panel.item("songSectionName")->property("text").toString() == QStringLiteral("Riff"));
    panel.type(Qt::Key_Escape);
    choose(3);
    CHECK(panel.section(0) == QStringLiteral("Intro"));
    CHECK(panel.section(4).isEmpty());
    CHECK(panel.section(8) == QStringLiteral("Solo"));
}

TEST_CASE("Song panel: of an outline longer than the panel only the rows in sight are made",
          "[app][song-panel]") {
    Panel panel;
    ScoreDocument& score = panel.score;
    constexpr int kMeasures = 200;
    score.setMeasureCount(kMeasures);
    for (int measure = 0; measure < kMeasures; ++measure) {
        score.setTempoFrom(measure, 100 + (measure % 2));
    }
    score.setSection(kMeasures - 1, QStringLiteral("End"));
    panel.settle();
    CHECK(panel.all("songOutlineRow").size() < 60);

    // Scrolled to its end, the last ones are there, in their place.
    auto* view = panel.item("songDetails");
    view->setProperty("contentY", view->property("contentHeight").toDouble() - view->height());
    panel.settle();
    QQuickItem* last = panel.row(kMeasures - 1);
    const QPointF at = last->mapToItem(view, QPointF());
    CHECK(at.y() > 0);
    CHECK(at.y() + last->height() < view->height());
    CHECK(panel.all("songOutlineRow").size() < 60);
}
