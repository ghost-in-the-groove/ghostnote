// SPDX-License-Identifier: AGPL-3.0-or-later
// A number typed into a field (Stepper.qml) is the one a dialog accepts: the
// button clicked takes the keyboard from the field first, which keeps what was
// typed.
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QMouseEvent>
#include <QObject>
#include <QPointF>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QString>
#include <QUrl>
#include <QVariant>
#include <catch2/catch_test_macros.hpp>

#include <memory>

namespace {

template <typename Done>
bool settle(Done done) {
    QElapsedTimer clock;
    clock.start();
    while (!done() && clock.elapsed() < 5000) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    return done();
}

/// The button under `item` that says `text`; null when none does.
QQuickItem* buttonSaying(QQuickItem* item, const QString& text) {
    if (item->inherits("QQuickAbstractButton") && item->property("text").toString() == text) {
        return item;
    }
    for (QQuickItem* child : item->childItems()) {
        if (QQuickItem* found = buttonSaying(child, text)) {
            return found;
        }
    }
    return nullptr;
}

void click(QQuickWindow* window, QQuickItem* item) {
    const QPointF at = item->mapToScene(QPointF(item->width() / 2, item->height() / 2));
    const QPointF global = window->mapToGlobal(at);
    QMouseEvent press(QEvent::MouseButtonPress, at, global, Qt::LeftButton, Qt::LeftButton,
                      Qt::NoModifier);
    QCoreApplication::sendEvent(window, &press);
    QMouseEvent release(QEvent::MouseButtonRelease, at, global, Qt::LeftButton, Qt::NoButton,
                        Qt::NoModifier);
    QCoreApplication::sendEvent(window, &release);
}

} // namespace

TEST_CASE("number fields: a dialog's OK takes the number typed and not yet entered") {
    QQmlEngine engine;
    QQmlComponent component(&engine);
    component.setData(R"(
        import QtQuick
        import QtQuick.Controls
        import Ghostnote.App

        ApplicationWindow {
            id: win
            width: 500
            height: 400
            visible: true
            property int seen: -1

            AppDialog {
                id: dialog
                objectName: "dialog"
                parent: win.contentItem
                anchors.centerIn: parent
                width: 320
                standardButtons: Dialog.Ok | Dialog.Cancel
                onAccepted: win.seen = number.value

                Stepper {
                    id: number
                    objectName: "number"
                    from: 0
                    to: 100
                    value: 10
                }
                Component.onCompleted: open()
            }
        }
    )",
                      QUrl());
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());
    const std::unique_ptr<QObject> root(component.create());
    auto* window = qobject_cast<QQuickWindow*>(root.get());
    REQUIRE(window != nullptr);
    auto* dialog = window->findChild<QObject*>(QStringLiteral("dialog"));
    REQUIRE(dialog != nullptr);
    REQUIRE(settle([&] { return dialog->property("opened").toBool(); }));

    auto* number = window->findChild<QQuickItem*>(QStringLiteral("number"));
    REQUIRE(number != nullptr);
    auto* field = number->property("contentItem").value<QQuickItem*>();
    REQUIRE(field != nullptr);
    field->forceActiveFocus(Qt::TabFocusReason);
    REQUIRE(settle([&] { return field->hasActiveFocus(); }));
    field->setProperty("text", QStringLiteral("42"));
    REQUIRE(number->property("value").toInt() == 10); // not entered yet

    auto* footer = dialog->property("footer").value<QQuickItem*>();
    REQUIRE(footer != nullptr);
    QQuickItem* ok = nullptr;
    REQUIRE(settle([&] {
        ok = buttonSaying(footer, QStringLiteral("OK"));
        return ok != nullptr && ok->width() > 0;
    }));
    click(window, ok);
    REQUIRE(settle([&] { return !dialog->property("visible").toBool(); }));
    CHECK(window->property("seen").toInt() == 42);
}
