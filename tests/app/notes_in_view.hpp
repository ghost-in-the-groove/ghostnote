// SPDX-License-Identifier: AGPL-3.0-or-later
// A score view on a few notes of a guitar, driven with the pointer and the
// keys, for the tests of what one does on a note.
#pragma once

#include "score_document.hpp"
#include "songs_to_edit.hpp"
#include "window_state.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPointF>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlError>
#include <QQuickItem>
#include <QQuickWindow>
#include <QString>
#include <QStringList>
#include <catch2/catch_test_macros.hpp>

#include <memory>

namespace ghostnote::app::testing {

template <typename Done>
[[nodiscard]] bool settle(Done done) {
    QElapsedTimer clock;
    clock.start();
    while (!done() && clock.elapsed() < 15000) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    return done();
}

// Four notes on string 3 of the first measure, the caret on the first.
inline void writeNotes(ScoreDocument& score) {
    for (int beat = 0; beat < 4; ++beat) {
        score.caretToNote(0, 0, 0, 0, beat, 3);
        score.typeDigit(beat % 2 == 0 ? 5 : 7);
    }
    score.caretToNote(0, 0, 0, 0, 0, 3);
    REQUIRE(settle([&] { return !score.busy() && score.pageCount() > 0; }));
}

/// A score view with four notes on string 3 of a guitar, the third with a
/// vibrato, and the caret on the first.
struct ViewWithSettings {
    SongToEdit song{"new"};
    WindowState state;
    QQmlEngine engine;
    QStringList warnings;
    QQuickWindow window;
    std::unique_ptr<QObject> host;
    QQuickItem* view = nullptr;
    quint64 stamp = 1000;

    ViewWithSettings() {
        QObject::connect(&engine, &QQmlEngine::warnings, &engine,
                         [this](const QList<QQmlError>& list) {
                             for (const QQmlError& error : list) {
                                 const QString text = error.toString();
                                 if (!text.contains(QStringLiteral("does not support"))) {
                                     warnings.append(text);
                                 }
                             }
                         });
        writeNotes(song.score);
        song.score.caretToNote(0, 0, 0, 0, 2, 3);
        song.editor.setVibrato(1);
        song.score.caretToNote(0, 0, 0, 0, 0, 3);
        REQUIRE(song.laidOut());
        window.resize(1100, 900);
        window.show();
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import Ghostnote.App

            Item {
                id: host
                required property ScoreDocument document
                required property CaretEditor editor
                required property WindowState state_
                property string asked

                width: 1100
                height: 900

                ScoreView {
                    objectName: "scoreView"
                    anchors.fill: parent
                    document: host.document
                    editor: host.editor
                    settings: host.state_
                    onSymbolSettingsRequested: symbol => host.asked = symbol
                }
            }
        )",
                          QUrl());
        INFO(component.errorString().toStdString());
        REQUIRE(component.isReady());
        host.reset(component.createWithInitialProperties(
            {{QStringLiteral("document"), QVariant::fromValue(&song.score)},
             {QStringLiteral("editor"), QVariant::fromValue(&song.editor)},
             {QStringLiteral("state_"), QVariant::fromValue(&state)}}));
        auto* item = qobject_cast<QQuickItem*>(host.get());
        REQUIRE(item != nullptr);
        item->setParentItem(window.contentItem());
        view = item->findChild<QQuickItem*>(QStringLiteral("scoreView"));
        REQUIRE(view != nullptr);
        REQUIRE(settle([this] { return !view->property("settling").toBool() && paper(); }));
    }

    // The item of page 0, which its light is on.
    [[nodiscard]] QQuickItem* paper() const {
        QQuickItem* light = child(view, QStringLiteral("symbolHighlight"));
        return light != nullptr ? light->parentItem() : nullptr;
    }
    [[nodiscard]] static QQuickItem* child(QQuickItem* root, const QString& name) {
        if (root == nullptr || root->objectName() == name) {
            return root;
        }
        for (QQuickItem* next : root->childItems()) {
            if (QQuickItem* found = child(next, name)) {
                return found;
            }
        }
        return nullptr;
    }
    [[nodiscard]] QObject* popup(const char* name) const {
        auto* found = view->findChild<QObject*>(QLatin1String(name));
        return found != nullptr && found->property("opened").toBool() ? found : nullptr;
    }
    /// Whether the popup is gone, the keys back in the view: `opened` ends as
    /// it starts to close.
    [[nodiscard]] bool gone(const char* name) const {
        auto* found = view->findChild<QObject*>(QLatin1String(name));
        return found == nullptr || !found->property("visible").toBool();
    }
    [[nodiscard]] QQuickItem* inMenu(const QString& name) const {
        QObject* menu = popup("symbolMenu");
        return menu == nullptr ? nullptr
                               : child(menu->property("contentItem").value<QQuickItem*>(), name);
    }
    /// The place of `at`, in staff spaces on page 0, in the window.
    [[nodiscard]] QPointF inWindow(QPointF at) const {
        const double scale =
            view->property("unit").toDouble() * view->property("shownZoom").toDouble();
        return paper()->mapToScene(at * scale);
    }
    void mouse(QEvent::Type type, QPointF scene, Qt::MouseButton button) {
        const bool up = type == QEvent::MouseButtonRelease;
        QMouseEvent event(type, scene, scene, window.mapToGlobal(scene),
                          type == QEvent::MouseMove ? Qt::NoButton : button,
                          up ? Qt::NoButton : button, Qt::NoModifier);
        event.setTimestamp(stamp += 25);
        QCoreApplication::sendEvent(&window, &event);
        QCoreApplication::processEvents();
    }
    void click(QPointF at, Qt::MouseButton button) {
        mouse(QEvent::MouseButtonPress, inWindow(at), button);
        mouse(QEvent::MouseButtonRelease, inWindow(at), button);
    }
    void rightClick(QPointF at) { click(at, Qt::RightButton); }
    void press(Qt::Key key, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
        for (const QEvent::Type type : {QEvent::KeyPress, QEvent::KeyRelease}) {
            QKeyEvent event(type, key, modifiers);
            QCoreApplication::sendEvent(&window, &event);
        }
        QCoreApplication::processEvents();
    }
    void click(const QString& name) {
        QQuickItem* item = inMenu(name);
        INFO(name.toStdString());
        REQUIRE(item != nullptr);
        REQUIRE(item->isVisible());
        REQUIRE(QMetaObject::invokeMethod(item, "click"));
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
};

} // namespace ghostnote::app::testing
