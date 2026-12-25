// SPDX-License-Identifier: AGPL-3.0-or-later
// MeasurePopup structure vs settings grouping, musical icons, scope/range
// clarity, measure repeats (simile), endings, and mid-song clef/tuning (SE-19).
#include <ghostnote/core/song.hpp>

#include "accessible_controls.hpp"
#include "caret_editor.hpp"
#include "score_document.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QKeyEvent>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <QVariantList>
#include <QVariantMap>
#include <catch2/catch_test_macros.hpp>

#include <memory>

namespace {

using ghostnote::app::AccessibleControls;
using ghostnote::app::CaretEditor;
using ghostnote::app::ScoreDocument;

template <typename Done>
bool settle(Done done) {
    QElapsedTimer clock;
    clock.start();
    while (!done() && clock.elapsed() < 15000) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    return done();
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

bool isDescendantOf(const QQuickItem* item, const QQuickItem* ancestor) {
    for (const QQuickItem* cur = item; cur != nullptr; cur = cur->parentItem()) {
        if (cur == ancestor) {
            return true;
        }
    }
    return false;
}

void clickButton(QObject* button) {
    REQUIRE(button != nullptr);
    REQUIRE(QMetaObject::invokeMethod(button, "clicked"));
    QCoreApplication::processEvents();
}

QStringList& capturedWarnings() {
    static QStringList warnings;
    return warnings;
}

QtMessageHandler& previousHandler() {
    static QtMessageHandler handler = nullptr;
    return handler;
}

void collectWarnings(QtMsgType type, const QMessageLogContext& context, const QString& message) {
    const bool runnerEnvWarning =
        message.startsWith(QStringLiteral("QFontDatabase: Cannot find font directory")) ||
        message.startsWith(QStringLiteral("Populating font family aliases took")) ||
        message.startsWith(QStringLiteral("OpenThemeData() failed")) ||
        message.startsWith(QStringLiteral("QUnifiedTimer::stopAnimationDriver")) ||
        ((message.contains(QStringLiteral("Scroll.qml")) ||
          message.contains(QStringLiteral("Picker.qml"))) &&
         message.contains(QStringLiteral("does not support customization")));
    if (!runnerEnvWarning &&
        (type == QtWarningMsg || type == QtCriticalMsg || type == QtFatalMsg)) {
        capturedWarnings().append(message);
    }
    if (previousHandler() != nullptr) {
        previousHandler()(type, context, message);
    }
}

struct PopupFixture {
    ScoreDocument document;
    CaretEditor editor;
    QQmlEngine engine;
    std::unique_ptr<QObject> windowObj;
    QQuickWindow* window = nullptr;
    QObject* popup = nullptr;
    QQuickItem* popupContent = nullptr;

    PopupFixture() {
        capturedWarnings().clear();
        previousHandler() = qInstallMessageHandler(collectWarnings);

        editor.setDocument(&document);
        document.newSong(QStringLiteral("electric-guitar"));
        REQUIRE(settle([&] { return !document.busy() && document.pageCount() > 0; }));
        document.addTrack(QStringLiteral("electric-bass"));
        REQUIRE(settle([&] { return !document.busy() && document.pageCount() > 0; }));
        document.setCaretTrack(0);
        REQUIRE(settle([&] { return !document.busy(); }));

        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import QtQuick.Controls
            import Ghostnote.App

            ApplicationWindow {
                id: win
                width: 900
                height: 760
                visible: true

                required property ScoreDocument document
                required property CaretEditor editor

                MeasurePopup {
                    id: measurePopup
                    objectName: "measurePopup"
                    document: win.document
                    editor: win.editor
                }
                WordsPopup {
                    objectName: "previewWords"
                    canExplore: true
                    current: "Am"
                    offered: ["Dm", "C7"]
                }
            }
        )",
                          QUrl());
        INFO(component.errorString().toStdString());
        REQUIRE(component.isReady());

        windowObj.reset(component.createWithInitialProperties(
            {{QStringLiteral("document"), QVariant::fromValue(&document)},
             {QStringLiteral("editor"), QVariant::fromValue(&editor)}}));
        window = qobject_cast<QQuickWindow*>(windowObj.get());
        REQUIRE(window != nullptr);
        popup = window->findChild<QObject*>(QStringLiteral("measurePopup"));
        REQUIRE(popup != nullptr);
        REQUIRE(QMetaObject::invokeMethod(popup, "open"));
        REQUIRE(settle([&] { return popup->property("opened").toBool(); }));
        popupContent = qvariant_cast<QQuickItem*>(popup->property("contentItem"));
        REQUIRE(popupContent != nullptr);
    }

    ~PopupFixture() {
        if (popup != nullptr) {
            QMetaObject::invokeMethod(popup, "close");
            QCoreApplication::processEvents();
        }
        windowObj.reset();
        qInstallMessageHandler(previousHandler());
    }

    [[nodiscard]] QQuickItem* item(const QString& name) const {
        return findItem(popupContent, name);
    }
};

} // namespace

TEST_CASE("Measure and word previews follow edits without applying drafts",
          "[app][measure_popup]") {
    PopupFixture fx;
    auto* sample = fx.item(QStringLiteral("measurePreview"));
    REQUIRE(sample != nullptr);
    auto& doc = fx.document;
    CHECK(sample->property("numerator").toInt() == doc.caretTimeNumerator());
    CHECK(sample->property("denominator").toInt() == doc.caretTimeDenominator());
    doc.setTimeSignatureFrom(doc.caretMeasure(), 6, 8);
    REQUIRE(settle([&] {
        return sample->property("numerator").toInt() == 6 &&
               sample->property("denominator").toInt() == 8;
    }));
    for (const auto& name : {QStringLiteral("beatsInMeasure"), QStringLiteral("beatUnit")}) {
        const auto* picker = fx.item(name);
        REQUIRE(picker != nullptr);
        CHECK(picker->width() > 0);
        CHECK(picker->width() <= 100);
    }

    auto* section = fx.item(QStringLiteral("sectionField"));
    REQUIRE(section != nullptr);
    const auto original = doc.caretSection();
    const auto draft = QStringLiteral("New section");
    REQUIRE(section->setProperty("text", draft));
    CHECK(sample->property("section").toString() == draft);
    CHECK(doc.caretSection() == original);

    auto* words = fx.window->findChild<QObject*>(QStringLiteral("previewWords"));
    REQUIRE(words != nullptr);
    REQUIRE(QMetaObject::invokeMethod(words, "open"));
    REQUIRE(settle([&] { return words->property("opened").toBool(); }));
    auto* content = qvariant_cast<QQuickItem*>(words->property("contentItem"));
    auto* field = findItem(content, QStringLiteral("wordsField"));
    auto* preview = findItem(content, QStringLiteral("wordsPreview"));
    REQUIRE(field != nullptr);
    REQUIRE(preview != nullptr);
    REQUIRE(field->setProperty("text", QStringLiteral("G7")));
    CHECK(preview->property("text").toString() == QStringLiteral("G7"));
    REQUIRE(words->setProperty("pointed", 1));
    CHECK(preview->property("text").toString() == QStringLiteral("C7"));
    CHECK(field->property("text").toString() == QStringLiteral("G7"));
    REQUIRE(words->setProperty("pointed", -1));
    CHECK(preview->property("text").toString() == QStringLiteral("G7"));
    CHECK(words->property("current").toString() == QStringLiteral("Am"));
    REQUIRE(QMetaObject::invokeMethod(words, "close"));
    INFO(capturedWarnings().join(QStringLiteral("\n")).toStdString());
    CHECK(capturedWarnings().isEmpty());
}

TEST_CASE("SE-19 MeasurePopup: groups settings separately from structure with icons, scope and "
          "accessible controls",
          "[app][measure_popup][accessible]") {
    PopupFixture fx;

    QQuickItem* settingsGroup = fx.item(QStringLiteral("measureSettingsGroup"));
    QQuickItem* structureGroup = fx.item(QStringLiteral("structureRepeatsGroup"));
    REQUIRE(settingsGroup != nullptr);
    REQUIRE(structureGroup != nullptr);
    CHECK(settingsGroup != structureGroup);
    CHECK(settingsGroup->isVisible());
    CHECK(structureGroup->isVisible());

    // Measure settings holds time/key/tempo, clef/tuning, swing/barline.
    for (const QString& name :
         {QStringLiteral("timeKeyTempoPart"), QStringLiteral("clefTuningPart"),
          QStringLiteral("swingBarlinePart")}) {
        QQuickItem* part = fx.item(name);
        REQUIRE(part != nullptr);
        CHECK(isDescendantOf(part, settingsGroup));
        CHECK_FALSE(isDescendantOf(part, structureGroup));
    }

    // Structure & repeats holds measure repeat (simile), repeat signs/endings, section, and jumps.
    for (const QString& name : {QStringLiteral("measureRepeatPart"), QStringLiteral("repeatsPart"),
                                QStringLiteral("sectionPart"), QStringLiteral("signsPart")}) {
        QQuickItem* part = fx.item(name);
        REQUIRE(part != nullptr);
        CHECK(isDescendantOf(part, structureGroup));
        CHECK_FALSE(isDescendantOf(part, settingsGroup));
    }

    // Musical icons and labels are visible on structure/repeat controls.
    for (const QString& name :
         {QStringLiteral("measureRepeatNoneChip"), QStringLiteral("measureRepeat1Chip"),
          QStringLiteral("measureRepeat2Chip"), QStringLiteral("repeatStartChip"),
          QStringLiteral("repeatEndChip")}) {
        QQuickItem* chip = fx.item(name);
        REQUIRE(chip != nullptr);
        CHECK(chip->isVisible());
        CHECK_FALSE(chip->property("text").toString().isEmpty());
    }

    // Check accessible controls in default state, then expand every collapsible part and re-check.
    {
        AccessibleControls controls;
        controls.walk(fx.popupContent);
        INFO(controls.problems().join(QStringLiteral("\n")).toStdString());
        CHECK(controls.problems().isEmpty());
    }

    clickButton(fx.item(QStringLiteral("clefTuningPartHeader")));
    clickButton(fx.item(QStringLiteral("swingBarlinePartHeader")));
    clickButton(fx.item(QStringLiteral("signsPartHeader")));
    REQUIRE(settle([&] {
        return fx.item(QStringLiteral("clefTuningPart"))->property("open").toBool() &&
               fx.item(QStringLiteral("swingBarlinePart"))->property("open").toBool() &&
               fx.item(QStringLiteral("signsPart"))->property("open").toBool();
    }));

    CHECK(fx.item(QStringLiteral("clefSymbol"))->isVisible());
    CHECK(fx.item(QStringLiteral("doubleBarChip"))->isVisible());
    CHECK(fx.item(QStringLiteral("navigationJumpPicker"))->isVisible());

    {
        AccessibleControls controls;
        controls.walk(fx.popupContent);
        INFO(controls.problems().join(QStringLiteral("\n")).toStdString());
        CHECK(controls.problems().isEmpty());
    }

    INFO(capturedWarnings().join(QStringLiteral("\n")).toStdString());
    CHECK(capturedWarnings().isEmpty());
}

TEST_CASE("SE-19: Escape gives up a tempo and a section name being typed", "[app][measure_popup]") {
    PopupFixture fx;
    ScoreDocument& doc = fx.document;
    const QString lastBefore = doc.undoName();
    doc.setSection(0, QStringLiteral("Intro"));
    REQUIRE(settle([&] { return !doc.busy(); }));
    REQUIRE(doc.caretSection() == QStringLiteral("Intro"));
    const QVariantMap tempo = doc.caretTempo();

    // Types `key` over all of `field` and presses Escape, which closes the card.
    const auto giveUp = [&](QQuickItem* field, Qt::Key key, const QString& text) {
        REQUIRE(field != nullptr);
        REQUIRE(QMetaObject::invokeMethod(fx.popup, "open"));
        REQUIRE(settle([&] { return fx.popup->property("opened").toBool(); }));
        const QString before = field->property("text").toString();
        field->forceActiveFocus(Qt::TabFocusReason);
        REQUIRE(settle([&] { return field->hasActiveFocus(); }));
        REQUIRE(QMetaObject::invokeMethod(field, "selectAll"));
        QKeyEvent press(QEvent::KeyPress, key, Qt::NoModifier, text);
        QCoreApplication::sendEvent(fx.window, &press);
        REQUIRE(field->property("text").toString() == text);
        QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
        QCoreApplication::sendEvent(fx.window, &escape);
        REQUIRE(settle([&] { return !fx.popup->property("visible").toBool(); }));
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        CHECK(field->property("text").toString() == before);
    };
    QQuickItem* stepper = fx.item(QStringLiteral("tempoStepper"));
    REQUIRE(stepper != nullptr);
    giveUp(stepper->property("contentItem").value<QQuickItem*>(), Qt::Key_1, QStringLiteral("1"));
    CHECK(doc.caretTempo() == tempo);
    giveUp(fx.item(QStringLiteral("sectionField")), Qt::Key_V, QStringLiteral("V"));
    CHECK(doc.caretSection() == QStringLiteral("Intro"));

    // Nothing but the section it began with to undo.
    doc.undo();
    CHECK(doc.caretSection().isEmpty());
    CHECK(doc.undoName() == lastBefore);

    INFO(capturedWarnings().join(QStringLiteral("\n")).toStdString());
    CHECK(capturedWarnings().isEmpty());
}

TEST_CASE("SE-19 MeasurePopup: writes measure repeat (simile) and passage with 1st/2nd endings",
          "[app][measure_popup]") {
    PopupFixture fx;
    ScoreDocument& doc = fx.document;
    CaretEditor& editor = fx.editor;

    // Write notes into measure 1 (0-based 0) on Electric Guitar.
    doc.caretToMeasure(0);
    doc.typeDigit(5);
    doc.moveCaret(ScoreDocument::CaretMove::NextBeat);
    doc.typeDigit(7);
    REQUIRE(settle([&] { return !doc.busy() && doc.sequence() != nullptr; }));

    // Move to measure 2 (0-based 1): 1-measure simile is available, 2-measure is not.
    doc.caretToMeasure(1);
    REQUIRE(settle([&] { return !doc.busy(); }));

    QQuickItem* scope = fx.item(QStringLiteral("measureRepeatPartScope"));
    REQUIRE(scope != nullptr);
    CHECK(scope->property("text").toString().contains(QStringLiteral("Electric guitar")));
    CHECK(scope->property("text").toString().contains(QStringLiteral("Measure 2")));

    QQuickItem* simile1 = fx.item(QStringLiteral("measureRepeat1Chip"));
    QQuickItem* simile2 = fx.item(QStringLiteral("measureRepeat2Chip"));
    REQUIRE(simile1 != nullptr);
    REQUIRE(simile2 != nullptr);
    CHECK(simile1->isEnabled());
    CHECK_FALSE(simile2->isEnabled());

    // Apply 1-measure simile via the MeasurePopup button.
    clickButton(simile1);
    REQUIRE(settle([&] { return !doc.busy() && doc.sequence() != nullptr; }));
    CHECK(editor.caretRepeat() == 1);
    CHECK(simile1->property("on").toBool());
    REQUIRE(doc.song() != nullptr);
    CHECK(doc.song()->track(0).staff(0).measure(1).repeat == ghostnote::core::MeasureRepeat::One);

    // Simile is per-staff/track: Electric bass (track 1) does not have it.
    doc.setCaretTrack(1);
    REQUIRE(settle([&] { return !doc.busy(); }));
    CHECK(editor.caretRepeat() == 0);
    CHECK(scope->property("text").toString().contains(QStringLiteral("Electric bass")));
    doc.setCaretTrack(0);
    REQUIRE(settle([&] { return !doc.busy(); }));

    // Clear simile at measure 2, then apply 2-measure simile at measure 3 (0-based 2).
    clickButton(fx.item(QStringLiteral("measureRepeatNoneChip")));
    REQUIRE(settle([&] { return !doc.busy(); }));
    CHECK(editor.caretRepeat() == 0);

    doc.caretToMeasure(2);
    REQUIRE(settle([&] { return !doc.busy(); }));
    CHECK(simile2->isEnabled());
    clickButton(simile2);
    REQUIRE(settle([&] { return !doc.busy() && doc.sequence() != nullptr; }));
    CHECK(editor.caretRepeat() == 2);
    CHECK(doc.song()->track(0).staff(0).measure(2).repeat ==
          ghostnote::core::MeasureRepeat::TwoFirst);
    CHECK(doc.song()->track(0).staff(0).measure(3).repeat ==
          ghostnote::core::MeasureRepeat::TwoSecond);
    clickButton(fx.item(QStringLiteral("measureRepeatNoneChip")));
    REQUIRE(settle([&] { return !doc.busy(); }));

    // Passage with repeat signs and 1st / 2nd endings across measures 1..3 (0-based 0..2).
    doc.caretToMeasure(0);
    clickButton(fx.item(QStringLiteral("repeatStartChip")));
    doc.caretToMeasure(1);
    clickButton(fx.item(QStringLiteral("endingChip1")));
    clickButton(fx.item(QStringLiteral("repeatEndChip")));
    doc.caretToMeasure(2);
    clickButton(fx.item(QStringLiteral("endingChip2")));
    REQUIRE(settle([&] { return !doc.busy() && doc.sequence() != nullptr; }));

    CHECK(doc.repeatsAt(0).value(QStringLiteral("start")).toBool());
    CHECK(doc.repeatsAt(1).value(QStringLiteral("times")).toInt() == 2);
    CHECK(doc.repeatsAt(1).value(QStringLiteral("endings")).toList() == QVariantList{1});
    CHECK(doc.repeatsAt(2).value(QStringLiteral("endings")).toList() == QVariantList{2});

    // Global scope: Bass (track 1) sees the exact same repeat signs and endings.
    doc.setCaretTrack(1);
    REQUIRE(settle([&] { return !doc.busy(); }));
    CHECK(doc.caretRepeats().value(QStringLiteral("endings")).toList() == QVariantList{2});

    // Playback follows 1st ending -> back to measure 1 -> skips 1st ending -> plays 2nd ending.
    const double m0 = doc.measureStart(0);
    const double m1 = doc.measureStart(1);
    const double m2 = doc.measureStart(2);
    CHECK(m0 >= 0.0);
    CHECK(m1 > m0);
    CHECK(m2 > m1);
    // On the first pass at m1, playback jumps back to measure 0 (start of repeat).
    CHECK(doc.jumpAt(m1 + 0.05) == 0);
    // Duration includes the repeated pass of measure 0 plus measure 2 (2nd ending).
    CHECK(m2 > 2.0 * (m1 - m0) - 0.01);

    INFO(capturedWarnings().join(QStringLiteral("\n")).toStdString());
    CHECK(capturedWarnings().isEmpty());
}

TEST_CASE("SE-19 MeasurePopup: mid-song clef, tuning, section and signature reflect exact scope",
          "[app][measure_popup]") {
    PopupFixture fx;
    ScoreDocument& doc = fx.document;
    CaretEditor& editor = fx.editor;

    // Move to measure 4 (0-based 3) on Electric Guitar (track 0).
    doc.caretToMeasure(3);
    REQUIRE(settle([&] { return !doc.busy(); }));

    // Expand Clef and tuning.
    clickButton(fx.item(QStringLiteral("clefTuningPartHeader")));
    REQUIRE(settle(
        [&] { return fx.item(QStringLiteral("clefTuningPart"))->property("open").toBool(); }));

    QQuickItem* clefScope = fx.item(QStringLiteral("clefTuningPartScope"));
    QQuickItem* tuningRange = fx.item(QStringLiteral("tuningRangeLabel"));
    REQUIRE(clefScope != nullptr);
    REQUIRE(tuningRange != nullptr);
    CHECK(clefScope->property("text").toString().contains(QStringLiteral("Electric guitar")));
    CHECK(clefScope->property("text").toString().contains(QStringLiteral("measure 4")));
    CHECK(tuningRange->property("text").toString().contains(QStringLiteral("Electric guitar")));
    CHECK(tuningRange->property("text").toString().contains(QStringLiteral("measure 4")));

    // Change clef mid-song to Alto (index 2) via clefPicker.
    QQuickItem* clefPicker = fx.item(QStringLiteral("clefPicker"));
    REQUIRE(clefPicker != nullptr);
    REQUIRE(QMetaObject::invokeMethod(clefPicker, "activated", Q_ARG(int, 2)));
    REQUIRE(settle([&] { return !doc.busy(); }));

    CHECK(editor.caretClef() == 2);
    CHECK(editor.clefAt(0, 0, 2) == 0); // Measures 1..3 remain Treble.
    CHECK(editor.clefAt(0, 0, 3) == 2); // Measure 4+ become Alto.
    CHECK(editor.clefAt(0, 0, 5) == 2);
    CHECK(editor.clefAt(1, 0, 3) == 1); // Bass track stays on Bass clef.

    // Change tuning mid-song to Drop D via TuningPicker signal -> RetuneDialog.
    QQuickItem* tuningPicker = fx.item(QStringLiteral("tuningPicker"));
    REQUIRE(tuningPicker != nullptr);
    REQUIRE(QMetaObject::invokeMethod(tuningPicker, "selected",
                                      Q_ARG(QString, QStringLiteral("guitar-drop-d"))));
    REQUIRE(settle([&] { return !doc.busy(); }));

    CHECK(doc.tuningAt(0, 0, 2).value(QStringLiteral("preset")).toString() ==
          QStringLiteral("guitar"));
    CHECK_FALSE(doc.tuningAt(0, 0, 2).value(QStringLiteral("own")).toBool());
    CHECK(doc.tuningAt(0, 0, 3).value(QStringLiteral("preset")).toString() ==
          QStringLiteral("guitar-drop-d"));
    CHECK(doc.tuningAt(0, 0, 3).value(QStringLiteral("own")).toBool());
    CHECK(doc.tuningAt(0, 0, 5).value(QStringLiteral("preset")).toString() ==
          QStringLiteral("guitar-drop-d"));
    // Electric bass track tuning is unaffected.
    CHECK(doc.tuningAt(1, 0, 3).value(QStringLiteral("preset")).toString() ==
          QStringLiteral("bass"));
    CHECK(fx.item(QStringLiteral("removeTuningButton"))->isVisible());

    // Global settings & structure at measure 4 affect all tracks and show All tracks scope.
    QQuickItem* timeScope = fx.item(QStringLiteral("timeKeyTempoPartScope"));
    QQuickItem* sectionScope = fx.item(QStringLiteral("sectionPartScope"));
    REQUIRE(timeScope != nullptr);
    REQUIRE(sectionScope != nullptr);
    CHECK(timeScope->property("text").toString().contains(QStringLiteral("All tracks")));
    CHECK(timeScope->property("text").toString().contains(QStringLiteral("measure 4")));
    CHECK(sectionScope->property("text").toString().contains(QStringLiteral("All tracks")));
    CHECK(sectionScope->property("text").toString().contains(QStringLiteral("measure 4")));

    QQuickItem* sectionField = fx.item(QStringLiteral("sectionField"));
    REQUIRE(sectionField != nullptr);
    sectionField->setProperty("text", QStringLiteral("Bridge"));
    REQUIRE(QMetaObject::invokeMethod(sectionField, "editingFinished"));
    REQUIRE(settle([&] { return !doc.busy(); }));
    CHECK(doc.sectionAt(3) == QStringLiteral("Bridge"));

    doc.setCaretTrack(1);
    REQUIRE(settle([&] { return !doc.busy(); }));
    CHECK(doc.caretSection() == QStringLiteral("Bridge"));

    INFO(capturedWarnings().join(QStringLiteral("\n")).toStdString());
    CHECK(capturedWarnings().isEmpty());
}
