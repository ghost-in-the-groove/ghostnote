// SPDX-License-Identifier: AGPL-3.0-or-later
// End-to-end SE-19 tests for ScoreView symbol clicks -> MeasurePopup,
// right-click context menu, chord/text popups, scope clarity, and playback.
#include <ghostnote/core/song.hpp>
#include <ghostnote/notation/display_list.hpp>
#include <ghostnote/notation/score_notes.hpp>

#include "caret_editor.hpp"
#include "score_document.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlError>
#include <QQuickItem>
#include <QQuickWindow>
#include <QRectF>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <QVariantList>
#include <QVariantMap>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <memory>
#include <optional>
#include <vector>

namespace {

using ghostnote::app::CaretEditor;
using ghostnote::app::ScoreDocument;
using ghostnote::notation::DisplayList;
using ghostnote::notation::Point;
using ghostnote::notation::Role;

template <typename Done>
bool settle(Done done, int timeoutMs = 15000) {
    QElapsedTimer clock;
    clock.start();
    while (!done() && clock.elapsed() < timeoutMs) {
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

/// Every item called `objectName` under `root`, in the order they are drawn in.
std::vector<QQuickItem*> findItems(QQuickItem* root, const QString& objectName) {
    std::vector<QQuickItem*> found;
    for (QQuickItem* child : root->childItems()) {
        if (child->objectName() == objectName) {
            found.push_back(child);
        }
        std::ranges::copy(findItems(child, objectName), std::back_inserter(found));
    }
    return found;
}

QQuickItem* symbolHighlight(QQuickItem* item, int pageIndex) {
    if (item == nullptr) {
        return nullptr;
    }
    if (item->objectName() == QLatin1StringView("symbolHighlight")) {
        for (const QQuickItem* above = item->parentItem(); above != nullptr;
             above = above->parentItem()) {
            if (const QVariant page = above->property("index"); page.isValid()) {
                return page.toInt() == pageIndex ? item : nullptr;
            }
        }
        return nullptr;
    }
    for (QQuickItem* child : item->childItems()) {
        if (QQuickItem* found = symbolHighlight(child, pageIndex)) {
            return found;
        }
    }
    return nullptr;
}

std::vector<Point> drawnOrigins(const DisplayList& page, Role role, std::size_t measure) {
    std::vector<Point> origins;
    for (const auto& glyph : page.glyphs) {
        if (glyph.role == role && glyph.measure == measure) {
            origins.push_back(glyph.origin);
        }
    }
    for (const auto& text : page.texts) {
        if (text.role == role && text.measure == measure) {
            origins.push_back(text.origin);
        }
    }
    return origins;
}

QVariantMap findSymbolAround(const ScoreDocument& score, int pageIndex, Point origin,
                             const char* kind) {
    for (int row = -6; row <= 6; ++row) {
        for (int col = -2; col <= 8; ++col) {
            const QVariantMap sym =
                score.symbolAt(pageIndex, origin.x + col * 0.25, origin.y + row * 0.25);
            if (sym.value(QStringLiteral("kind")).toString() == QLatin1StringView(kind)) {
                return sym;
            }
        }
    }
    return {};
}

QVariantMap findMeasureSymbol(const ScoreDocument& score, int pageIndex, Role role,
                              std::size_t measure, const char* kind) {
    const auto page = score.page(pageIndex);
    if (!page) {
        return {};
    }
    for (const Point origin : drawnOrigins(*page, role, measure)) {
        if (QVariantMap sym = findSymbolAround(score, pageIndex, origin, kind); !sym.isEmpty()) {
            return sym;
        }
    }
    return {};
}

void sendMouse(QQuickWindow* window, QEvent::Type type, QPointF scenePos, Qt::MouseButton button) {
    const Qt::MouseButtons buttons =
        type == QEvent::MouseButtonPress ? Qt::MouseButtons(button) : Qt::NoButton;
    QMouseEvent event(type, scenePos, scenePos, window->mapToGlobal(scenePos), button, buttons,
                      Qt::NoModifier);
    QCoreApplication::sendEvent(window, &event);
}

void clickButton(QObject* button) {
    REQUIRE(button != nullptr);
    REQUIRE(QMetaObject::invokeMethod(button, "clicked"));
    QCoreApplication::processEvents();
}

struct ScoreViewFixture {
    ScoreDocument document;
    CaretEditor editor;
    QQmlEngine engine;
    QStringList warnings;
    QQuickWindow window;
    std::unique_ptr<QObject> hostObj;
    QQuickItem* scoreView = nullptr;

    ScoreViewFixture() {
        QObject::connect(
            &engine, &QQmlEngine::warnings, &engine, [&](const QList<QQmlError>& list) {
                for (const QQmlError& error : list) {
                    const QString msg = error.toString();
                    if (!msg.contains(QStringLiteral("does not support customization"))) {
                        warnings.append(msg);
                    }
                }
            });

        editor.setDocument(&document);
        document.newSong(QStringLiteral("electric-guitar"));
        REQUIRE(settle([&] { return !document.busy() && document.pageCount() > 0; }));
        document.addTrack(QStringLiteral("electric-bass"));
        REQUIRE(settle([&] { return !document.busy() && document.pageCount() > 0; }));
        document.setMeasureCount(16);
        document.setTrack(ScoreDocument::kAllTracks);
        document.setView(ScoreDocument::View::Both);
        REQUIRE(settle([&] { return !document.busy() && document.pageCount() > 0; }));

        window.resize(1100, 900);
        window.show();
        QCoreApplication::processEvents();

        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import Ghostnote.App

            Item {
                id: host
                required property ScoreDocument document
                required property CaretEditor editor

                width: 1100
                height: 900

                ScoreView {
                    id: scoreView
                    objectName: "scoreView"
                    anchors.fill: parent
                    document: host.document
                    editor: host.editor
                }
            }
        )",
                          QUrl());
        INFO(component.errorString().toStdString());
        REQUIRE(component.isReady());

        hostObj.reset(component.createWithInitialProperties(
            {{QStringLiteral("document"), QVariant::fromValue(&document)},
             {QStringLiteral("editor"), QVariant::fromValue(&editor)}}));
        auto* host = qobject_cast<QQuickItem*>(hostObj.get());
        REQUIRE(host != nullptr);
        host->setParentItem(window.contentItem());
        scoreView = findItem(host, QStringLiteral("scoreView"));
        REQUIRE(scoreView != nullptr);

        REQUIRE(settle([&] {
            return !scoreView->property("settling").toBool() &&
                   symbolHighlight(scoreView, 0) != nullptr;
        }));
    }

    ~ScoreViewFixture() {
        if (QObject* popup = measurePopup(); popup != nullptr) {
            QMetaObject::invokeMethod(popup, "close");
            QCoreApplication::processEvents();
        }
        hostObj.reset();
    }

    [[nodiscard]] QObject* measurePopup() const {
        return scoreView->findChild<QObject*>(QStringLiteral("measurePopup"));
    }

    [[nodiscard]] QQuickItem* popupItem(const QString& name) const {
        QObject* popup = measurePopup();
        if (popup == nullptr) {
            return nullptr;
        }
        return findItem(qvariant_cast<QQuickItem*>(popup->property("contentItem")), name);
    }

    void clickPagePoint(int pageIndex, QPointF pageSpaces,
                        Qt::MouseButton button = Qt::LeftButton) {
        QQuickItem* light = symbolHighlight(scoreView, pageIndex);
        REQUIRE(light != nullptr);
        QQuickItem* paper = light->parentItem();
        REQUIRE(paper != nullptr);
        const double scale =
            scoreView->property("unit").toDouble() * scoreView->property("shownZoom").toDouble();
        const QPointF onPaper(pageSpaces.x() * scale, pageSpaces.y() * scale);

        // Scroll page point into view if needed.
        const QPointF inView = scoreView->mapFromItem(paper, onPaper);
        if (inView.y() < 40.0 || inView.y() > scoreView->height() - 40.0) {
            QQuickItem* pages = findItem(scoreView, QStringLiteral("pages"));
            if (pages != nullptr) {
                const double curY = pages->property("contentY").toDouble();
                const double targetY = std::max(0.0, curY + inView.y() - scoreView->height() / 3.0);
                pages->setProperty("contentY", targetY);
                QCoreApplication::processEvents();
            }
        }

        const QPointF scenePos = paper->mapToScene(onPaper);
        if (button == Qt::LeftButton) {
            sendMouse(&window, QEvent::MouseMove, scenePos, Qt::NoButton);
            QCoreApplication::processEvents();
        }
        sendMouse(&window, QEvent::MouseButtonPress, scenePos, button);
        sendMouse(&window, QEvent::MouseButtonRelease, scenePos, button);
        QCoreApplication::processEvents();
    }

    void clickSymbol(int pageIndex, const QVariantMap& symbol) {
        const QRectF box = symbol.value(QStringLiteral("rect")).toRectF();
        REQUIRE(box.width() > 0.0);
        clickPagePoint(pageIndex, box.center(), Qt::LeftButton);
    }

    void closeMeasurePopup() {
        QObject* popup = measurePopup();
        if (popup != nullptr && popup->property("visible").toBool()) {
            REQUIRE(QMetaObject::invokeMethod(popup, "close"));
            REQUIRE(settle([&] { return !popup->property("visible").toBool(); }));
        }
    }
};

} // namespace

TEST_CASE(
    "SE-19 ScoreView: clicking printed signatures, clef, tempo and section opens MeasurePopup",
    "[app][se19][score_view][measure_popup]") {
    ScoreViewFixture fx;
    ScoreDocument& doc = fx.document;
    CaretEditor& editor = fx.editor;

    // Set distinct mid-song changes at measure 2 (0-based 1) so every symbol kind is printed.
    doc.setTimeSignatureFrom(1, 3, 4);
    doc.setKeySignatureFrom(1, 2, false); // D major (2 sharps)
    doc.setTempoFrom(1, 96);
    doc.setSection(1, QStringLiteral("Verse"));
    doc.setCaretTrack(0);
    doc.caretToMeasure(1);
    editor.setClef(2); // Alto clef on Electric Guitar from measure 2
    doc.caretToMeasure(0);
    REQUIRE(settle([&] { return !doc.busy() && doc.pageCount() > 0; }));
    REQUIRE(symbolHighlight(fx.scoreView, 0) != nullptr);

    // 1. Click printed Time Signature at measure 2 (0-based 1).
    const QVariantMap timeSym = findMeasureSymbol(doc, 0, Role::TimeSignature, 1, "time");
    REQUIRE_FALSE(timeSym.isEmpty());
    fx.clickSymbol(0, timeSym);

    QObject* popup = fx.measurePopup();
    REQUIRE(popup != nullptr);
    REQUIRE(settle([&] { return popup->property("opened").toBool(); }));
    CHECK(fx.scoreView->findChild<QObject*>(QStringLiteral("symbolCard")) == nullptr);
    CHECK(popup->property("focusedKind").toString() == QStringLiteral("time"));
    CHECK(doc.caretMeasure() == 1);
    CHECK(fx.popupItem(QStringLiteral("measurePopupTitle"))->property("text").toString() ==
          QStringLiteral("Measure 2"));
    CHECK(fx.popupItem(QStringLiteral("timeKeyTempoPart"))->property("open").toBool());
    CHECK(fx.popupItem(QStringLiteral("timeKeyTempoPart"))->property("highlighted").toBool());
    CHECK(fx.popupItem(QStringLiteral("timeKeyTempoPartScope"))
              ->property("text")
              .toString()
              .contains(QStringLiteral("All tracks")));
    CHECK(fx.popupItem(QStringLiteral("timeKeyTempoPartScope"))
              ->property("text")
              .toString()
              .contains(QStringLiteral("measure 2")));
    CHECK(popup->property("x").toDouble() >= 0.0);
    CHECK(popup->property("y").toDouble() >= 0.0);
    CHECK(popup->property("x").toDouble() + popup->property("width").toDouble() <=
          fx.scoreView->width() + 0.5);
    CHECK(popup->property("y").toDouble() + popup->property("height").toDouble() <=
          fx.scoreView->height() + 0.5);
    fx.closeMeasurePopup();

    // 2. Click printed Key Signature at measure 2 (reuses the same MeasurePopup instance).
    const QVariantMap keySym = findMeasureSymbol(doc, 0, Role::KeySignature, 1, "key");
    REQUIRE_FALSE(keySym.isEmpty());
    fx.clickSymbol(0, keySym);
    REQUIRE(settle([&] { return popup->property("opened").toBool(); }));
    CHECK(fx.measurePopup() == popup);
    CHECK(popup->property("focusedKind").toString() == QStringLiteral("key"));
    CHECK(doc.caretMeasure() == 1);
    CHECK(doc.caretKeyFifths() == 2);
    fx.closeMeasurePopup();

    // If a later system on page 0 repeats the key signature, clicking it targets measure 1 (2)
    // and shows the origin note.
    const auto page0 = doc.page(0);
    REQUIRE(page0);
    std::optional<std::size_t> courtesyMeasure;
    for (const auto& glyph : page0->glyphs) {
        if (glyph.role == Role::KeySignature && glyph.measure > 1) {
            courtesyMeasure = glyph.measure;
            break;
        }
    }
    if (courtesyMeasure) {
        const QVariantMap courtesyKey =
            findMeasureSymbol(doc, 0, Role::KeySignature, *courtesyMeasure, "key");
        if (!courtesyKey.isEmpty() && courtesyKey.value(QStringLiteral("shown")).toInt() > 1) {
            fx.clickSymbol(0, courtesyKey);
            REQUIRE(settle([&] { return popup->property("opened").toBool(); }));
            CHECK(doc.caretMeasure() == 1);
            QQuickItem* note = fx.popupItem(QStringLiteral("measurePopupSymbolNote"));
            REQUIRE(note != nullptr);
            CHECK(note->isVisible());
            CHECK(
                note->property("text").toString().contains(QString::number(*courtesyMeasure + 1)));
            CHECK(note->property("text").toString().contains(QStringLiteral("measure 2")));
            fx.closeMeasurePopup();
        }
    }

    // 3. Click printed Tempo mark at measure 2.
    const QVariantMap tempoSym = findMeasureSymbol(doc, 0, Role::Tempo, 1, "tempo");
    REQUIRE_FALSE(tempoSym.isEmpty());
    fx.clickSymbol(0, tempoSym);
    REQUIRE(settle([&] { return popup->property("opened").toBool(); }));
    CHECK(popup->property("focusedKind").toString() == QStringLiteral("tempo"));
    CHECK(doc.caretMeasure() == 1);
    CHECK(doc.caretTempo().value(QStringLiteral("bpm")).toInt() == 96);
    CHECK(fx.popupItem(QStringLiteral("timeKeyTempoPart"))->property("highlighted").toBool());
    fx.closeMeasurePopup();

    // 4. Click printed Section mark at measure 2, then rename it via sectionField.
    const QVariantMap sectionSym = findMeasureSymbol(doc, 0, Role::Section, 1, "section");
    REQUIRE_FALSE(sectionSym.isEmpty());
    fx.clickSymbol(0, sectionSym);
    REQUIRE(settle([&] { return popup->property("opened").toBool(); }));
    CHECK(popup->property("focusedKind").toString() == QStringLiteral("section"));
    CHECK(doc.caretMeasure() == 1);
    CHECK(fx.popupItem(QStringLiteral("sectionPart"))->property("highlighted").toBool());
    QQuickItem* sectionField = fx.popupItem(QStringLiteral("sectionField"));
    REQUIRE(sectionField != nullptr);
    CHECK(sectionField->property("text").toString() == QStringLiteral("Verse"));
    CHECK(sectionField->hasActiveFocus());
    sectionField->setProperty("text", QStringLiteral("Chorus"));
    REQUIRE(QMetaObject::invokeMethod(sectionField, "editingFinished"));
    REQUIRE(settle([&] { return !doc.busy(); }));
    CHECK(doc.sectionAt(1) == QStringLiteral("Chorus"));
    fx.closeMeasurePopup();

    // 5. Click printed Clef on Electric Bass (track 1, measure 0): moves caret to Bass track &
    // expands Clef and tuning automatically.
    const auto bassClefOrigins = drawnOrigins(*doc.page(0), Role::Clef, 0);
    QVariantMap bassClefSym;
    for (const Point origin : bassClefOrigins) {
        const QVariantMap sym = findSymbolAround(doc, 0, origin, "clef");
        if (!sym.isEmpty() && sym.value(QStringLiteral("track")).toInt() == 1) {
            bassClefSym = sym;
            break;
        }
    }
    REQUIRE_FALSE(bassClefSym.isEmpty());
    fx.clickSymbol(0, bassClefSym);
    REQUIRE(settle([&] { return popup->property("opened").toBool(); }));
    CHECK(popup->property("focusedKind").toString() == QStringLiteral("clef"));
    CHECK(doc.caretTrack() == 1);
    CHECK(doc.caretMeasure() == 0);
    CHECK(fx.popupItem(QStringLiteral("clefTuningPart"))->property("open").toBool());
    CHECK(fx.popupItem(QStringLiteral("clefTuningPart"))->property("highlighted").toBool());
    CHECK(fx.popupItem(QStringLiteral("clefTuningPartScope"))
              ->property("text")
              .toString()
              .contains(QStringLiteral("Electric bass")));
    CHECK(fx.popupItem(QStringLiteral("clefPicker"))->property("currentIndex").toInt() == 1);
    fx.closeMeasurePopup();

    // 6. Click mid-song Alto Clef on Electric Guitar (set at measure 1 -> 2, printed at system
    // starts from measure 2 onward) and change it to Tenor.
    QVariantMap guitarClefSym;
    for (const auto& glyph : doc.page(0)->glyphs) {
        if (glyph.role != Role::Clef || glyph.measure == 0) {
            continue;
        }
        const QVariantMap sym = findSymbolAround(doc, 0, glyph.origin, "clef");
        if (!sym.isEmpty() && sym.value(QStringLiteral("track")).toInt() == 0 &&
            sym.value(QStringLiteral("measure")).toInt() == 1) {
            guitarClefSym = sym;
            break;
        }
    }
    REQUIRE_FALSE(guitarClefSym.isEmpty());
    fx.clickSymbol(0, guitarClefSym);
    REQUIRE(settle([&] { return popup->property("opened").toBool(); }));
    CHECK(doc.caretTrack() == 0);
    CHECK(doc.caretMeasure() == 1);
    CHECK(fx.popupItem(QStringLiteral("clefTuningPart"))->property("open").toBool());
    CHECK(fx.popupItem(QStringLiteral("clefTuningPartScope"))
              ->property("text")
              .toString()
              .contains(QStringLiteral("Electric guitar")));
    CHECK(fx.popupItem(QStringLiteral("clefTuningPartScope"))
              ->property("text")
              .toString()
              .contains(QStringLiteral("measure 2")));

    QQuickItem* clefPicker = fx.popupItem(QStringLiteral("clefPicker"));
    REQUIRE(clefPicker != nullptr);
    CHECK(clefPicker->property("currentIndex").toInt() == 2);                   // Alto
    REQUIRE(QMetaObject::invokeMethod(clefPicker, "activated", Q_ARG(int, 3))); // Tenor
    REQUIRE(settle([&] { return !doc.busy(); }));
    CHECK(editor.clefAt(0, 0, 0) == 0);
    CHECK(editor.clefAt(0, 0, 1) == 3);
    CHECK(editor.clefAt(1, 0, 1) == 1); // Bass clef unchanged.

    INFO(fx.warnings.join(QStringLiteral("\n")).toStdString());
    CHECK(fx.warnings.isEmpty());
}

TEST_CASE("SE-19 ScoreView: context menu, simile repeats, 1st/2nd endings and mid-song tuning",
          "[app][se19][score_view][measure_popup]") {
    ScoreViewFixture fx;
    ScoreDocument& doc = fx.document;
    CaretEditor& editor = fx.editor;

    // Put notes in measure 1 (0-based 0) so simile repeat has source music.
    doc.caretToMeasure(0);
    doc.typeDigit(3);
    doc.moveCaret(ScoreDocument::CaretMove::NextBeat);
    doc.typeDigit(5);
    REQUIRE(settle([&] { return !doc.busy() && doc.pageCount() > 0; }));

    // Open via a printed symbol first to verify right-click later resets symbol-only focus.
    const QVariantMap timeSym = findMeasureSymbol(doc, 0, Role::TimeSignature, 0, "time");
    REQUIRE_FALSE(timeSym.isEmpty());
    fx.clickSymbol(0, timeSym);
    QObject* popup = fx.measurePopup();
    REQUIRE(popup != nullptr);
    REQUIRE(settle([&] { return popup->property("opened").toBool(); }));
    CHECK(popup->property("focusedKind").toString() == QStringLiteral("time"));
    fx.closeMeasurePopup();

    // Right-click on measure 2 (0-based 1) opens MeasurePopup via the context menu handler.
    const QRectF m1Box = doc.measureBox(0, 1);
    REQUIRE(m1Box.width() > 0.0);
    fx.clickPagePoint(0, m1Box.center(), Qt::RightButton);
    REQUIRE(settle([&] { return popup->property("opened").toBool(); }));
    CHECK(popup->property("focusedKind").toString().isEmpty());
    CHECK(doc.caretMeasure() == 1);
    QQuickItem* symbolNote = fx.popupItem(QStringLiteral("measurePopupSymbolNote"));
    REQUIRE(symbolNote != nullptr);
    CHECK_FALSE(symbolNote->isVisible());

    // Apply 1-measure simile repeat at measure 2 (per-track scope).
    clickButton(fx.popupItem(QStringLiteral("measureRepeat1Chip")));
    REQUIRE(settle([&] { return !doc.busy() && doc.sequence() != nullptr; }));
    CHECK(editor.caretRepeat() == 1);
    REQUIRE(doc.song() != nullptr);
    CHECK(doc.song()->track(0).staff(0).measure(1).repeat == ghostnote::core::MeasureRepeat::One);
    CHECK(doc.song()->track(1).staff(0).measure(1).repeat == ghostnote::core::MeasureRepeat::None);

    // Clear simile at measure 2, then create a repeat passage with 1st and 2nd endings across
    // measures 1..3 (0-based 0..2).
    clickButton(fx.popupItem(QStringLiteral("measureRepeatNoneChip")));
    REQUIRE(settle([&] { return !doc.busy(); }));

    doc.caretToMeasure(0);
    clickButton(fx.popupItem(QStringLiteral("repeatStartChip")));
    doc.caretToMeasure(1);
    clickButton(fx.popupItem(QStringLiteral("endingChip1")));
    clickButton(fx.popupItem(QStringLiteral("repeatEndChip")));
    doc.caretToMeasure(2);
    clickButton(fx.popupItem(QStringLiteral("endingChip2")));
    REQUIRE(settle([&] { return !doc.busy() && doc.sequence() != nullptr; }));

    CHECK(doc.repeatsAt(0).value(QStringLiteral("start")).toBool());
    CHECK(doc.repeatsAt(1).value(QStringLiteral("times")).toInt() == 2);
    CHECK(doc.repeatsAt(1).value(QStringLiteral("endings")).toList() == QVariantList{1});
    CHECK(doc.repeatsAt(2).value(QStringLiteral("endings")).toList() == QVariantList{2});

    // Playback coherence: first pass jumps back from 1st ending to measure 0, then plays 2nd
    // ending after measure 0's second pass.
    const double m0 = doc.measureStart(0);
    const double m1 = doc.measureStart(1);
    const double m2 = doc.measureStart(2);
    CHECK(m1 > m0);
    CHECK(m2 > m1);
    CHECK(doc.jumpAt(m1 + 0.05) == 0);
    CHECK(m2 > 2.0 * (m1 - m0) - 0.01);

    // Mid-song tuning change at measure 4 (0-based 3) on Electric Guitar only.
    doc.caretToMeasure(3);
    clickButton(fx.popupItem(QStringLiteral("clefTuningPartHeader")));
    REQUIRE(settle(
        [&] { return fx.popupItem(QStringLiteral("clefTuningPart"))->property("open").toBool(); }));
    QQuickItem* tuningPicker = fx.popupItem(QStringLiteral("tuningPicker"));
    REQUIRE(tuningPicker != nullptr);
    REQUIRE(QMetaObject::invokeMethod(tuningPicker, "selected",
                                      Q_ARG(QString, QStringLiteral("guitar-drop-d"))));
    REQUIRE(settle([&] { return !doc.busy(); }));

    CHECK(doc.tuningAt(0, 0, 2).value(QStringLiteral("preset")).toString() ==
          QStringLiteral("guitar"));
    CHECK(doc.tuningAt(0, 0, 3).value(QStringLiteral("preset")).toString() ==
          QStringLiteral("guitar-drop-d"));
    CHECK(doc.tuningAt(1, 0, 3).value(QStringLiteral("preset")).toString() ==
          QStringLiteral("bass"));

    INFO(fx.warnings.join(QStringLiteral("\n")).toStdString());
    CHECK(fx.warnings.isEmpty());
}

TEST_CASE("SE-19 ScoreView: chord and beat text symbols still open ChordPopup and TextPopup",
          "[app][se19][score_view]") {
    ScoreViewFixture fx;
    ScoreDocument& doc = fx.document;
    CaretEditor& editor = fx.editor;

    doc.caretToMeasure(0);
    doc.typeDigit(0);
    editor.setChordSymbol(QStringLiteral("Am"));
    editor.setBeatText(QStringLiteral("let ring"));
    REQUIRE(settle([&] { return !doc.busy() && doc.pageCount() > 0; }));

    const QVariantMap chordSym = findMeasureSymbol(doc, 0, Role::Chord, 0, "chord");
    REQUIRE_FALSE(chordSym.isEmpty());
    fx.clickSymbol(0, chordSym);
    QObject* chordPopup = fx.scoreView->findChild<QObject*>(QStringLiteral("chordPopup"));
    REQUIRE(chordPopup != nullptr);
    REQUIRE(settle([&] { return chordPopup->property("opened").toBool(); }));
    CHECK(fx.measurePopup() == nullptr);
    REQUIRE(QMetaObject::invokeMethod(chordPopup, "close"));
    REQUIRE(settle([&] { return !chordPopup->property("visible").toBool(); }));

    const QVariantMap textSym = findMeasureSymbol(doc, 0, Role::BeatText, 0, "text");
    REQUIRE_FALSE(textSym.isEmpty());
    fx.clickSymbol(0, textSym);
    QObject* textPopup = fx.scoreView->findChild<QObject*>(QStringLiteral("textPopup"));
    REQUIRE(textPopup != nullptr);
    REQUIRE(settle([&] { return textPopup->property("opened").toBool(); }));
    CHECK(fx.measurePopup() == nullptr);
    REQUIRE(QMetaObject::invokeMethod(textPopup, "close"));
    REQUIRE(settle([&] { return !textPopup->property("visible").toBool(); }));

    INFO(fx.warnings.join(QStringLiteral("\n")).toStdString());
    CHECK(fx.warnings.isEmpty());
}

TEST_CASE("Score pointer integration across measures and barlines", "[app][score_pointer]") {
    ScoreViewFixture fx;
    auto& doc = fx.document;
    auto* paper = symbolHighlight(fx.scoreView, 0)->parentItem();
    const double scale =
        fx.scoreView->property("unit").toDouble() * fx.scoreView->property("shownZoom").toDouble();
    const auto location = [&](int index, bool bar) {
        const auto box = doc.measureBox(0, index);
        REQUIRE(box.isValid());
        const auto at = QPointF(bar ? box.right() : box.center().x(), box.center().y());
        return paper->mapToScene(at * scale);
    };
    quint64 stamp = 100;
    auto send = [&](QEvent::Type type, QPointF pos, Qt::MouseButtons buttons,
                    Qt::KeyboardModifiers keys = Qt::NoModifier) {
        QMouseEvent mouse(type, pos, pos, fx.window.mapToGlobal(pos),
                          type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton, buttons, keys);
        mouse.setTimestamp(stamp += 25);
        QCoreApplication::sendEvent(&fx.window, &mouse);
        QCoreApplication::processEvents();
    };
    const auto tap = [&](int index, Qt::KeyboardModifiers keys) {
        const auto p = location(index, false);
        send(QEvent::MouseMove, p, Qt::NoButton, keys);
        send(QEvent::MouseButtonPress, p, Qt::LeftButton, keys);
        send(QEvent::MouseButtonRelease, p, Qt::NoButton, keys);
    };
    SECTION("Drag back over whole measures inside a staff") {
        const QRectF first = doc.measureBox(0, 0);
        const QRectF last = doc.measureBox(0, 2);
        const auto on = [&](double x) {
            return paper->mapToScene(QPointF(x, first.bottom() - 2.0) * scale);
        };
        const auto a = on(last.right() - 0.5);
        const auto b = on(first.left() + 0.5);
        send(QEvent::MouseMove, a, Qt::NoButton);
        send(QEvent::MouseButtonPress, a, Qt::LeftButton);
        send(QEvent::MouseMove, (a + b) / 2, Qt::LeftButton);
        send(QEvent::MouseMove, b, Qt::LeftButton);
        send(QEvent::MouseButtonRelease, b, Qt::NoButton);
        REQUIRE(doc.hasSelection());
        CHECK(doc.selectionFirst() == 0);
        CHECK(doc.selectionLast() == 2);
        CHECK(fx.scoreView->property("activeDrag").value<QQuickItem*>() == nullptr);
    }
    SECTION("Escape lets go of a selection under way") {
        const QRectF first = doc.measureBox(0, 0);
        const auto a = paper->mapToScene(QPointF(first.left() + 0.5, first.bottom() - 2.0) * scale);
        const auto b = location(1, false);
        send(QEvent::MouseMove, a, Qt::NoButton);
        send(QEvent::MouseButtonPress, a, Qt::LeftButton);
        send(QEvent::MouseMove, b, Qt::LeftButton);
        REQUIRE(fx.scoreView->property("activeDrag").value<QQuickItem*>() != nullptr);
        QKeyEvent key(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
        QCoreApplication::sendEvent(&fx.window, &key);
        CHECK_FALSE(doc.hasSelection());
        CHECK(fx.scoreView->property("activeDrag").value<QQuickItem*>() == nullptr);
        send(QEvent::MouseMove, b + QPointF(5, 0), Qt::LeftButton);
        send(QEvent::MouseButtonRelease, b, Qt::NoButton);
        CHECK_FALSE(doc.hasSelection());
    }
    SECTION("Double click and reverse range") {
        tap(1, Qt::NoModifier);
        tap(1, Qt::NoModifier);
        REQUIRE(doc.hasSelection());
        CHECK(doc.selectionFirst() == 1);
        CHECK(doc.selectionLast() == 1);
        tap(0, Qt::ShiftModifier);
        CHECK(doc.selectionFirst() == 0);
        CHECK(doc.selectionLast() == 1);
        tap(2, Qt::ShiftModifier);
        CHECK(doc.selectionFirst() == 1);
        CHECK(doc.selectionLast() == 2);
    }
    SECTION("A chosen note lands however long it was held, and nothing unseen takes its click") {
        doc.caretToMeasure(0);
        doc.typeDigit(0); // the measure lacks the rest, and offers to fill it
        REQUIRE(settle([&] { return !doc.busy() && doc.pageCount() > 0; }));
        const auto notes = ghostnote::notation::scoreNotes(*doc.page(0), *doc.editedSong());
        REQUIRE_FALSE(notes.empty());
        const QPointF centre(notes[0].centre.x, notes[0].centre.y);
        auto* fill = fx.scoreView->findChild<QQuickItem*>(QStringLiteral("fillVoiceGap"));
        REQUIRE(fill != nullptr);
        CHECK_FALSE(fill->contains(QPointF(fill->width() / 2, fill->height() / 2)));

        const QPointF from = paper->mapToScene(centre * scale);
        const QPointF to = paper->mapToScene((centre - QPointF(0, notes[0].space * 2)) * scale);
        send(QEvent::MouseMove, from, Qt::NoButton);
        send(QEvent::MouseButtonPress, from, Qt::LeftButton);
        send(QEvent::MouseButtonRelease, from, Qt::NoButton);
        REQUIRE(doc.rollSelectionCount() == 1);
        const int before = doc.editedSong()
                               ->track(0)
                               .staff(0)
                               .measure(0)
                               .voices[0]
                               .beats[0]
                               .notes[0]
                               .pitch.midiNumber();
        stamp += 1000; // no double click
        send(QEvent::MouseButtonPress, from, Qt::LeftButton);
        send(QEvent::MouseMove, (from + to) / 2, Qt::LeftButton);
        stamp += 5000;
        send(QEvent::MouseMove, to, Qt::LeftButton);
        send(QEvent::MouseButtonRelease, to, Qt::NoButton);
        QCoreApplication::processEvents();
        CHECK(doc.editedSong()
                  ->track(0)
                  .staff(0)
                  .measure(0)
                  .voices[0]
                  .beats[0]
                  .notes[0]
                  .pitch.midiNumber() > before);
    }
    SECTION("A barline stays under the pointer, and its line keeps its measures") {
        const auto measures = doc.page(0)->systems.front().measureCount;
        REQUIRE(measures > 2);
        const auto p = location(1, true);
        send(QEvent::MouseMove, p, Qt::NoButton);
        send(QEvent::MouseButtonPress, p, Qt::LeftButton);
        for (const double away : {20.0, 45.0, 70.0, 60.0}) {
            CAPTURE(away);
            send(QEvent::MouseMove, p + QPointF(away, 0), Qt::LeftButton);
            CHECK(settle([&] {
                return !doc.busy() && std::abs(location(1, true).x() - p.x() - away) < 4.0;
            }));
            CHECK(doc.page(0)->systems.front().measureCount == measures);
        }
        send(QEvent::MouseButtonRelease, p + QPointF(60, 0), Qt::NoButton);
        CHECK(settle([&] { return !doc.busy() && !doc.previewing(); }));
        CHECK(doc.spacingAt(1) > 100);
        CHECK(doc.undoName() != QString());
    }
    SECTION("An edit lets go of a barline being dragged") {
        const auto p = location(1, true);
        send(QEvent::MouseMove, p, Qt::NoButton);
        send(QEvent::MouseButtonPress, p, Qt::LeftButton);
        send(QEvent::MouseMove, p + QPointF(40, 0), Qt::LeftButton);
        REQUIRE(fx.scoreView->property("activeDrag").value<QQuickItem*>() != nullptr);
        REQUIRE(doc.previewing());
        doc.removeMeasure(); // the first: the ones after it take other numbers
        CHECK(fx.scoreView->property("activeDrag").value<QQuickItem*>() == nullptr);
        send(QEvent::MouseMove, p + QPointF(60, 0), Qt::LeftButton);
        CHECK_FALSE(doc.previewing());
        send(QEvent::MouseButtonRelease, p + QPointF(60, 0), Qt::NoButton);
        REQUIRE(settle([&] { return !doc.busy(); }));
        for (int measure = 0; measure < doc.measureCount(); ++measure) {
            CHECK(doc.spacingAt(measure) == 100);
        }
    }
    SECTION("A barline's drag is of its measure wherever the caret goes") {
        const auto p = location(1, true);
        send(QEvent::MouseMove, p, Qt::NoButton);
        send(QEvent::MouseButtonPress, p, Qt::LeftButton);
        send(QEvent::MouseMove, p + QPointF(40, 0), Qt::LeftButton);
        doc.caretToMeasure(2);
        CHECK(doc.previewing());
        send(QEvent::MouseButtonRelease, p + QPointF(40, 0), Qt::NoButton);
        CHECK(fx.scoreView->property("activeDrag").value<QQuickItem*>() == nullptr);
        REQUIRE(settle([&] { return !doc.busy(); }));
        CHECK(doc.spacingAt(1) > 100);
        CHECK(doc.spacingAt(2) == 100);
    }
    SECTION("A press on a grip that slips changes nothing") {
        fx.scoreView->setProperty("layoutMarks", true);
        doc.setSpacingAt(0, 119); // as a barline sets it, and a grip does not
        REQUIRE(settle([&] { return !doc.busy(); }));
        QCoreApplication::processEvents();
        const auto song = *doc.song();
        const auto grips = findItems(paper, QStringLiteral("layoutGrip"));
        REQUIRE_FALSE(grips.empty());
        for (const auto* grip : grips) {
            const auto p = grip->mapToScene(QPointF(12, 12));
            for (const QPointF slip : {QPointF(2, 0), QPointF(-2, 0), QPointF(0, 2)}) {
                send(QEvent::MouseMove, p, Qt::NoButton);
                send(QEvent::MouseButtonPress, p, Qt::LeftButton);
                send(QEvent::MouseMove, p + slip, Qt::LeftButton);
                CHECK_FALSE(doc.previewing());
                send(QEvent::MouseButtonRelease, p + slip, Qt::NoButton);
            }
        }
        REQUIRE(settle([&] { return !doc.busy(); }));
        CHECK(*doc.song() == song);
    }
    SECTION("A grip's drag ends when the caret goes to another measure with as many grips") {
        fx.scoreView->setProperty("layoutMarks", true);
        QCoreApplication::processEvents();
        const auto grips = findItems(paper, QStringLiteral("layoutGrip"));
        REQUIRE_FALSE(grips.empty());
        const auto song = *doc.song();
        const auto drag = [&](QPointF from) {
            send(QEvent::MouseMove, from, Qt::NoButton);
            send(QEvent::MouseButtonPress, from, Qt::LeftButton);
            send(QEvent::MouseMove, from + QPointF(40, 0), Qt::LeftButton);
            REQUIRE(fx.scoreView->property("activeDrag").value<QQuickItem*>() != nullptr);
            REQUIRE(doc.previewing());
        };
        const auto p = grips.front()->mapToScene(QPointF(12, 12));
        drag(p);
        doc.caretToMeasure(1);
        REQUIRE(findItems(paper, QStringLiteral("layoutGrip")) == grips);
        CHECK(fx.scoreView->property("activeDrag").value<QQuickItem*>() == nullptr);
        send(QEvent::MouseMove, p + QPointF(60, 0), Qt::LeftButton);
        CHECK_FALSE(doc.previewing());
        send(QEvent::MouseButtonRelease, p + QPointF(60, 0), Qt::NoButton);
        REQUIRE(settle([&] { return !doc.busy(); }));
        CHECK(*doc.song() == song);

        // Let go where it was dragged, it is made.
        const auto again = grips.back()->mapToScene(QPointF(12, 12));
        drag(again);
        send(QEvent::MouseButtonRelease, again + QPointF(40, 0), Qt::NoButton);
        CHECK(fx.scoreView->property("activeDrag").value<QQuickItem*>() == nullptr);
        CHECK_FALSE(doc.previewing());
        CHECK_FALSE(*doc.song() == song);
    }
    SECTION("A grip's drag ends when the caret goes to a measure with fewer grips") {
        doc.typeDigit(5);
        doc.moveCaret(ScoreDocument::CaretMove::NextBeat);
        doc.typeDigit(7);
        REQUIRE(settle([&] { return !doc.busy(); }));
        fx.scoreView->setProperty("layoutMarks", true);
        QCoreApplication::processEvents();
        const auto song = *doc.song();
        const QRectF drawn = doc.measureBox(0, 0);
        const auto grips = findItems(paper, QStringLiteral("layoutGrip"));
        REQUIRE(grips.size() >= 3);
        const auto p = grips.back()->mapToScene(QPointF(12, 12)); // the measure's spacing
        const QPointF half(drawn.width() * scale / 2, 0);
        send(QEvent::MouseMove, p, Qt::NoButton);
        send(QEvent::MouseButtonPress, p, Qt::LeftButton);
        send(QEvent::MouseMove, p + half, Qt::LeftButton);
        REQUIRE(fx.scoreView->property("activeDrag").value<QQuickItem*>() != nullptr);
        REQUIRE(doc.previewing());
        doc.caretToMeasure(1);
        // The grips of the measure left go, the one held with them.
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        const auto fewer = findItems(paper, QStringLiteral("layoutGrip"));
        REQUIRE_FALSE(fewer.empty());
        REQUIRE(fewer.size() < grips.size());
        CHECK(fx.scoreView->property("activeDrag").value<QQuickItem*>() == nullptr);
        CHECK_FALSE(doc.previewing());
        send(QEvent::MouseButtonRelease, p + half, Qt::NoButton);
        REQUIRE(settle([&] { return !doc.busy(); }));
        CHECK(doc.measureBox(0, 0) == drawn);

        // Nor is it made by a press on another grip.
        const auto other = fewer.back()->mapToScene(QPointF(12, 12));
        send(QEvent::MouseMove, other, Qt::NoButton);
        send(QEvent::MouseButtonPress, other, Qt::LeftButton);
        send(QEvent::MouseButtonRelease, other, Qt::NoButton);
        CHECK(*doc.song() == song);
    }
    SECTION("A barline dragged down breaks no line") {
        const auto song = *doc.song();
        const auto p = location(0, true);
        send(QEvent::MouseMove, p, Qt::NoButton);
        send(QEvent::MouseButtonPress, p, Qt::LeftButton);
        send(QEvent::MouseMove, p + QPointF(0, 40), Qt::LeftButton);
        send(QEvent::MouseButtonRelease, p + QPointF(0, 40), Qt::NoButton);
        REQUIRE(settle([&] { return !doc.busy(); }));
        CHECK(*doc.song() == song);
    }
    INFO(fx.warnings.join(QStringLiteral("\n")).toStdString());
    CHECK(fx.warnings.isEmpty());
}

TEST_CASE("app.score a second click on the notation writes, and Escape goes back") {
    ScoreViewFixture fx;
    auto& doc = fx.document;
    fx.document.setInsertMode(true);
    auto* paper = symbolHighlight(fx.scoreView, 0)->parentItem();
    const double scale =
        fx.scoreView->property("unit").toDouble() * fx.scoreView->property("shownZoom").toDouble();
    const auto page = doc.page(0);
    REQUIRE(page);
    const auto staff = std::ranges::find(page->staves, ghostnote::notation::StaffView::Standard,
                                         &ghostnote::notation::StaffBox::view);
    REQUIRE(staff != page->staves.end());
    const QPointF at = paper->mapToScene(
        QPointF(doc.measureBox(0, 0).center().x(), staff->y + staff->height / 2) * scale);
    const auto click = [&] {
        for (const auto type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
            QMouseEvent mouse(type, at, at, fx.window.mapToGlobal(at), Qt::LeftButton,
                              type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton,
                              Qt::NoModifier);
            QCoreApplication::sendEvent(&fx.window, &mouse);
            QCoreApplication::processEvents();
        }
    };
    const auto revision = doc.editRevision();
    click();
    CHECK(fx.scoreView->property("staffNote").toString() == QStringLiteral("B4"));
    CHECK(doc.editRevision() == revision);
    click();
    CHECK(doc.editRevision() != revision);
    CHECK(doc.song()->track(0).staff(0).measure(0).voices[0].beats.front().notes.size() == 1);
    CHECK(doc.caret().beat == 1); // on to the next one
    CHECK(fx.scoreView->property("staffNote").toString() == QStringLiteral("B4"));
    REQUIRE(settle([&] { return !doc.busy(); }));

    fx.scoreView->forceActiveFocus();
    QKeyEvent key(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QCoreApplication::sendEvent(&fx.window, &key);
    CHECK(fx.scoreView->property("staffNote").toString().isEmpty());
    CHECK(doc.insertMode());
    INFO(fx.warnings.join(QStringLiteral("\n")).toStdString());
    CHECK(fx.warnings.isEmpty());
}

TEST_CASE("app.score zoom keeps the same paper coordinate under the pointer") {
    ScoreViewFixture fx;
    auto* view = fx.scoreView;
    REQUIRE(QMetaObject::invokeMethod(view, "putZoom", Q_ARG(double, 2.0)));
    auto* paper = symbolHighlight(view, 0)->parentItem();
    const QPointF point(460, 380);
    const auto at = paper->mapFromItem(view, point) / 2;
    REQUIRE(
        QMetaObject::invokeMethod(view, "zoomAround", Q_ARG(QPointF, point), Q_ARG(double, 2.5)));
    const auto after = paper->mapFromItem(view, point) / 2.5;
    CHECK((after - at).manhattanLength() < 1.5);
    CHECK_FALSE(fx.document.hasSelection());
    CHECK(fx.warnings.isEmpty());
}

TEST_CASE("app.score cancelling a passage or batch dialog preserves the range") {
    ScoreViewFixture fx;
    fx.document.extendSelection(2);
    const auto first = fx.document.selectionFirst();
    const auto last = fx.document.selectionLast();
    const auto revision = fx.document.editRevision();
    const auto close = [&](const QString& name) {
        QObject* dialog = fx.scoreView->findChild<QObject*>(name);
        REQUIRE(dialog != nullptr);
        REQUIRE(settle([&] { return dialog->property("opened").toBool(); }));
        REQUIRE(QMetaObject::invokeMethod(dialog, "reject"));
        REQUIRE(settle([&] { return !dialog->property("visible").toBool(); }));
    };
    REQUIRE(QMetaObject::invokeMethod(fx.scoreView, "nameSection"));
    close(QStringLiteral("nameSectionDialog"));
    REQUIRE(QMetaObject::invokeMethod(fx.scoreView, "openMeasureBatch", Q_ARG(int, 3)));
    close(QStringLiteral("measureBatchDialog"));
    CHECK(fx.document.selectionFirst() == first);
    CHECK(fx.document.selectionLast() == last);
    CHECK(fx.document.editRevision() == revision);
    INFO(fx.warnings.join(QStringLiteral("\n")).toStdString());
    CHECK(fx.warnings.isEmpty());
}
