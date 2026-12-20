// SPDX-License-Identifier: AGPL-3.0-or-later
#include "accessible_controls.hpp"
#include "key_map.hpp"
#include "score_document.hpp"
#include "songs_to_edit.hpp"
#include <QCoreApplication>
#include <QEvent>
#include <QKeyEvent>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QString>
#include <QVariant>
#include <catch2/catch_test_macros.hpp>

#include <memory>

using ghostnote::app::AccessibleControls;
using ghostnote::app::KeyMap;
using ghostnote::app::ScoreDocument;
using ghostnote::app::tabStops;
using ghostnote::app::testing::SongToEdit;

namespace {

void sendKey(QQuickWindow* window, int key, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
    QKeyEvent press(QEvent::KeyPress, key, modifiers);
    QKeyEvent release(QEvent::KeyRelease, key, modifiers);
    QCoreApplication::sendEvent(window, &press);
    QCoreApplication::sendEvent(window, &release);
    QCoreApplication::processEvents();
}

void clickButton(QObject* button) {
    REQUIRE(button != nullptr);
    REQUIRE(QMetaObject::invokeMethod(button, "clicked"));
    QCoreApplication::processEvents();
}

QQuickItem* findItem(QQuickItem* root, const QString& objectName) {
    if (root == nullptr) {
        return nullptr;
    }
    if (root->objectName() == objectName) {
        return root;
    }
    for (QQuickItem* child : root->childItems()) {
        if (QQuickItem* found = findItem(child, objectName)) {
            return found;
        }
    }
    return nullptr;
}

template <typename Fn>
void walkItems(QQuickItem* root, Fn&& fn) {
    if (root == nullptr) {
        return;
    }
    fn(root);
    for (QQuickItem* child : root->childItems()) {
        walkItems(child, fn);
    }
}

struct PaletteFixture {
    SongToEdit song{"new"};
    QQmlEngine engine;
    QQuickWindow window;
    std::unique_ptr<QQuickItem> host;
    QQuickItem* palette = nullptr;

    PaletteFixture() {
        window.resize(320, 640);
        window.show();
        QQmlComponent component(&engine);
        component.setData(R"(
import QtQuick
import Ghostnote.App

Item {
    id: root
    required property ScoreDocument document
    required property CaretEditor editor
    property int measureCount: 0
    property int textCount: 0
    property int lyricsCount: 0
    property alias palette: paletteItem

    width: 320
    height: 640

    EffectsPalette {
        id: paletteItem
        objectName: "effectsPanel"
        width: 236
        height: 640
        visible: true
        document: root.document
        editor: root.editor
        onMeasureRequested: ++root.measureCount
        onTextRequested: ++root.textCount
        onLyricsRequested: ++root.lyricsCount
    }
}
)",
                          QUrl());
        INFO(component.errorString().toStdString());
        REQUIRE(component.isReady());
        QObject* created = component.createWithInitialProperties(
            {{QStringLiteral("document"), QVariant::fromValue(&song.score)},
             {QStringLiteral("editor"), QVariant::fromValue(&song.editor)}});
        host.reset(qobject_cast<QQuickItem*>(created));
        REQUIRE(host != nullptr);
        host->setParentItem(window.contentItem());
        palette = findItem(host.get(), QStringLiteral("effectsPanel"));
        REQUIRE(palette != nullptr);
        QCoreApplication::processEvents();
    }
};

} // namespace

TEST_CASE("editor controls: tuning families follow the instrument and preserve custom setups") {
    ScoreDocument score;
    score.newSong(QStringLiteral("electric-guitar"));
    CHECK(score.trackTuning(0).value(QStringLiteral("family")).toString() ==
          QStringLiteral("guitar"));
    score.newSong(QStringLiteral("electric-bass"));
    score.setTrackTuning(0, QStringLiteral("bass-6"), 0, true);
    CHECK(score.trackTuning(0).value(QStringLiteral("family")).toString() ==
          QStringLiteral("bass"));
    score.setTrackTuning(0, QStringLiteral("D1 G1 C2 F2 A2 D3"), 0, true);
    CHECK(score.caretTuning().value(QStringLiteral("family")).toString() == QStringLiteral("bass"));
    score.newSong(QStringLiteral("ukulele"));
    CHECK(score.trackTuning(0).value(QStringLiteral("family")).toString() ==
          QStringLiteral("ukulele"));
    score.newSong(QStringLiteral("piano"));
    CHECK_FALSE(score.trackTuning(0).value(QStringLiteral("fretted")).toBool());
}

TEST_CASE("editor controls: preview counts changed notes without applying a retuning") {
    ScoreDocument score;
    score.newSong(QStringLiteral("electric-guitar"));
    score.typeDigit(0);
    const auto original = score.trackTuning(0);
    const auto lower = QStringLiteral("guitar-half-step-down");
    CHECK(score.setTrackTuning(0, lower, 0, true, true) == 1);
    CHECK(score.setCaretTuning(lower, false, true) == 1);
    CHECK(score.trackTuning(0) == original);
    score.setTrackTuning(0, lower, 0, true);
    CHECK(score.trackTuning(0) != original);
    score.undo();
    CHECK(score.trackTuning(0) == original);
}

TEST_CASE("editor controls: six-string bass only offers guitar presets on demand") {
    QQmlEngine engine;
    QQmlComponent component(&engine);
    component.loadFromModule("Ghostnote.App", "TuningPicker");
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());
    std::unique_ptr<QObject> picker(component.createWithInitialProperties(
        {{QStringLiteral("presets"), ScoreDocument::tuningPresets()},
         {QStringLiteral("family"), QStringLiteral("bass")},
         {QStringLiteral("notes"), QStringLiteral("B0 E1 A1 D2 G2 C3")},
         {QStringLiteral("preset"), QStringLiteral("bass-6")}}));
    REQUIRE(picker);
    CHECK(picker->property("currentIndex").toInt() == 0);
    // Bass, custom entry and the expander.
    CHECK(picker->property("count").toInt() == 3);
    picker->setProperty("expanded", true);
    const int all = picker->property("count").toInt();
    CHECK(all > 3);
    picker->setProperty("fixedStrings", true);
    CHECK(picker->property("count").toInt() < all);
    CHECK(picker->property("count").toInt() > 3);
}

TEST_CASE("editor controls: left palette starts with expression and folds by keyboard",
          "[app][accessible]") {
    PaletteFixture fixture;
    auto* palette = fixture.palette;
    for (const QString& name :
         {QStringLiteral("writingGroupSwitcher"), QStringLiteral("frequentActionsRow"),
          QStringLiteral("entryGroup")}) {
        CHECK(findItem(palette, name) == nullptr);
    }

    auto* expression = findItem(palette, QStringLiteral("expressionGroupHeader"));
    auto* measure = findItem(palette, QStringLiteral("measureGroupHeader"));
    REQUIRE(expression != nullptr);
    REQUIRE(measure != nullptr);
    const auto stops = tabStops(palette);
    CHECK(stops.contains(expression));
    CHECK(stops.contains(measure));
    CHECK(expression->mapToItem(palette, QPointF()).y() < expression->height());

    expression->forceActiveFocus(Qt::TabFocusReason);
    sendKey(&fixture.window, Qt::Key_Return);
    CHECK_FALSE(findItem(palette, QStringLiteral("expressionGroup"))->property("open").toBool());
    CHECK(findItem(palette, QStringLiteral("measureGroup"))->property("open").toBool());
    // Qt can defer positioning until the next frame. Lay out the folded group
    // before its parent column positions the measure header.
    for (auto* item = expression->parentItem(); item && item != palette;
         item = item->parentItem()) {
        item->ensurePolished();
    }
    CHECK(measure->mapToItem(palette, QPointF()).y() < palette->height());
    sendKey(&fixture.window, Qt::Key_Return);
    CHECK(findItem(palette, QStringLiteral("expressionGroup"))->property("open").toBool());
}

TEST_CASE("editor controls: writing groups sync active state, summaries and custom shortcuts") {
    PaletteFixture fixture;
    QQuickItem* palette = fixture.palette;
    ScoreDocument& score = fixture.song.score;
    auto& editor = fixture.song.editor;

    // Enter a note on string 1, fret 5 so note effects and pitch shift can act.
    score.typeDigit(5);
    REQUIRE(fixture.song.laidOut());

    const int midiBefore = editor.pitchesAtCaret().front().midiNumber();
    clickButton(findItem(palette, QStringLiteral("raisePitchTile")));
    REQUIRE(fixture.song.laidOut());
    CHECK(editor.pitchesAtCaret().front().midiNumber() == midiBefore + 1);
    clickButton(findItem(palette, QStringLiteral("lowerPitchTile")));
    REQUIRE(fixture.song.laidOut());
    CHECK(editor.pitchesAtCaret().front().midiNumber() == midiBefore);

    // Measure and structure tools: repeats, barline, insert/delete, popups.
    clickButton(findItem(palette, QStringLiteral("expressionGroupHeader")));
    clickButton(findItem(palette, QStringLiteral("measurePopupTile")));
    clickButton(findItem(palette, QStringLiteral("measureStructureTile")));
    clickButton(findItem(palette, QStringLiteral("measureTextTile")));
    clickButton(findItem(palette, QStringLiteral("measureLyricsTile")));
    CHECK(fixture.host->property("measureCount").toInt() == 2);
    CHECK(fixture.host->property("textCount").toInt() == 1);
    CHECK(fixture.host->property("lyricsCount").toInt() == 1);

    clickButton(findItem(palette, QStringLiteral("measureRepeatStartTile")));
    REQUIRE(fixture.song.laidOut());
    CHECK(score.caretRepeats().value(QStringLiteral("start")).toBool());
    CHECK(findItem(palette, QStringLiteral("measureRepeatStartTile"))->property("active").toBool());

    clickButton(findItem(palette, QStringLiteral("measureDoubleBarTile")));
    REQUIRE(fixture.song.laidOut());
    CHECK(score.caretRepeats().value(QStringLiteral("doubleBar")).toBool());

    // Fold Measure and verify live summary reflects measure, signature and barline marks.
    clickButton(findItem(palette, QStringLiteral("measureGroupHeader")));
    const QString measureSummary =
        findItem(palette, QStringLiteral("measureGroupSummary"))->property("text").toString();
    CHECK(measureSummary.contains(QStringLiteral("M1")));
    CHECK(measureSummary.contains(QStringLiteral("4/4")));
    CHECK(measureSummary.contains(QStringLiteral("|:")));
    CHECK(measureSummary.contains(QStringLiteral("||")));

    // Fold Expression and verify active techniques appear in its folded summary.
    clickButton(findItem(palette, QStringLiteral("expressionGroupHeader")));
    editor.setVibrato(2);
    editor.setHairpin(2);
    REQUIRE(fixture.song.laidOut());
    clickButton(findItem(palette, QStringLiteral("expressionGroupHeader")));
    const QString expressionSummary =
        findItem(palette, QStringLiteral("expressionGroupSummary"))->property("text").toString();
    CHECK(expressionSummary.contains(QStringLiteral("Wide vibrato")));
    CHECK(expressionSummary.contains(QStringLiteral("Diminuendo")));

    // Instrument-aware filtering: switching to piano hides fretted-only expression tools.
    score.newSong(QStringLiteral("piano"));
    REQUIRE(fixture.song.laidOut());
    clickButton(findItem(palette, QStringLiteral("expressionGroupHeader")));
    CHECK_FALSE(editor.caretFretted());
    walkItems(findItem(palette, QStringLiteral("expressionGroup")), [](QQuickItem* child) {
        const QString title = child->property("title").toString();
        if (title == QStringLiteral("Bend") || title == QStringLiteral("Slide") ||
            title == QStringLiteral("Harmonic") || title == QStringLiteral("Whammy bar")) {
            CHECK_FALSE(child->isVisible());
        }
    });

    // Custom shortcuts from KeyMap update tooltips on palette tiles.
    auto* keyMap = fixture.engine.singletonInstance<KeyMap*>(QStringLiteral("Ghostnote.App"),
                                                             QStringLiteral("KeyMap"));
    REQUIRE(keyMap != nullptr);
    keyMap->addKey(QStringLiteral("edit.measure"), QStringLiteral("Ctrl+Alt+M"));
    QCoreApplication::processEvents();
    auto* measurePopupTile = findItem(palette, QStringLiteral("measurePopupTile"));
    REQUIRE(measurePopupTile != nullptr);
    CHECK(measurePopupTile->property("keys").toString().contains(QStringLiteral("M")));
    keyMap->restore(QStringLiteral("edit.measure"));
}

TEST_CASE("editor controls: left writing tools stay usable and accessible in a narrow view",
          "[app][accessible]") {
    PaletteFixture fixture;
    QQuickItem* palette = fixture.palette;
    palette->setWidth(176.0);
    palette->setHeight(360.0);
    QCoreApplication::processEvents();

    AccessibleControls controls;
    controls.walk(fixture.window.contentItem());
    INFO(controls.problems().join(QStringLiteral("\n")).toStdString());
    CHECK(controls.problems().isEmpty());

    for (const QString& name :
         {QStringLiteral("expressionGroupHeader"), QStringLiteral("measureGroupHeader")}) {
        QQuickItem* item = findItem(palette, name);
        REQUIRE(item != nullptr);
        const QPointF topLeft = item->mapToItem(palette, QPointF(0.0, 0.0));
        CHECK(topLeft.x() >= 0.0);
        CHECK(topLeft.x() + item->width() <= palette->width() + 0.5);
    }

    clickButton(findItem(palette, QStringLiteral("expressionGroupHeader")));
    QQuickItem* structureTile = findItem(palette, QStringLiteral("measureStructureTile"));
    REQUIRE(structureTile != nullptr);
    CHECK(structureTile->width() <= palette->width() - 20.0);
}
