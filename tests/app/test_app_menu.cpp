// SPDX-License-Identifier: AGPL-3.0-or-later
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <catch2/catch_test_macros.hpp>

#include <memory>

namespace {

// Walk the visual children: a command has text even before it has a label.
QQuickItem* labelOf(QQuickItem* parent, const QString& text) {
    for (auto* child : parent->childItems()) {
        if (child->property("text").toString() == text) {
            return child;
        }
        if (auto* label = labelOf(child, text)) {
            return label;
        }
    }
    return nullptr;
}

} // namespace

TEST_CASE("App menu: commands work before the first opening and only that menu makes labels") {
    QQmlEngine engine;
    QQuickWindow window;
    window.resize(900, 500);
    window.show();
    QQmlComponent component(&engine);
    component.setData(R"(
        import QtQuick
        import Ghostnote.App
        Item {
            id: host
            property int runs: 0
            AppMenu {
                id: menu
                objectName: "mainMenu"
                AppMenuItem {
                    objectName: "command"
                    command: "file.open"
                    text: "Open"
                    keys: "Ctrl+O"
                    onTriggered: host.runs++
                }
                AppMenu {
                    id: childMenu
                    title: "Tools"
                    AppMenuItem {
                        objectName: "nested"
                        text: "Nested"
                    }
                }
            }
            function runShortcut() { menu.itemAt(0).triggered(); }
            function showMenu() { menu.open(); }
            function showChild() { childMenu.open(); }
        }
    )",
                      QUrl());
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());
    std::unique_ptr<QObject> object(component.create());
    auto* host = qobject_cast<QQuickItem*>(object.get());
    REQUIRE(host);
    host->setParentItem(window.contentItem());
    auto* menu = host->findChild<QObject*>(QStringLiteral("mainMenu"));
    auto* command = host->findChild<QQuickItem*>(QStringLiteral("command"));
    auto* nested = host->findChild<QQuickItem*>(QStringLiteral("nested"));
    REQUIRE(menu);
    REQUIRE(command);
    REQUIRE(nested);
    REQUIRE(QMetaObject::invokeMethod(host, "runShortcut"));
    CHECK(host->property("runs").toInt() == 1);
    CHECK(command->property("command").toString() == QStringLiteral("file.open"));
    CHECK(command->property("keys").toString() == QStringLiteral("Ctrl+O"));
    CHECK_FALSE(labelOf(command, QStringLiteral("Open")));
    CHECK_FALSE(labelOf(command, QStringLiteral("Ctrl+O")));

    const auto name = QStringLiteral("Open a score with a much longer name");
    command->setProperty("text", name);
    REQUIRE(QMetaObject::invokeMethod(host, "showMenu"));
    auto* label = labelOf(command, name);
    auto* keys = labelOf(command, QStringLiteral("Ctrl+O"));
    REQUIRE(label);
    REQUIRE(keys);
    CHECK(menu->property("width").toReal() >= label->implicitWidth() + keys->implicitWidth() + 70);
    CHECK_FALSE(labelOf(nested, QStringLiteral("Nested")));
    REQUIRE(QMetaObject::invokeMethod(host, "showChild"));
    CHECK(labelOf(nested, QStringLiteral("Nested")));
}

TEST_CASE("App menu: a submenu stays beside its scrolled parent at either window edge") {
    QQmlEngine engine;
    QQuickWindow window;
    window.resize(760, 230);
    window.show();
    QCoreApplication::processEvents();
    QQmlComponent component(&engine);
    component.setData(R"(
        import QtQuick
        import QtQuick.Controls
        import Ghostnote.App
        Item {
            id: host
            AppMenu {
                id: menu
                objectName: "mainMenu"
                AppMenuItem { text: "First" }
                AppMenuItem { text: "2" }
                AppMenuItem { text: "3" }
                AppMenuItem { text: "4" }
                AppMenuItem { text: "5" }
                AppMenuItem { text: "6" }
                AppMenuItem { text: "7" }
                AppMenuItem { text: "8" }
                AppMenuItem { text: "9" }
                AppMenu {
                    objectName: "childMenu"
                    title: "Last"
                    AppMenuItem { text: "Una lista de herramientas de escritura" }
                }
            }
            function showMenu() {
                menu.open();
                menu.currentIndex = menu.count - 1;
                menu.contentItem.positionViewAtEnd();
                menu.itemAt(menu.count - 1).click();
            }
        }
    )",
                      QUrl());
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());
    std::unique_ptr<QObject> object(component.create());
    auto* host = qobject_cast<QQuickItem*>(object.get());
    REQUIRE(host);
    host->setParentItem(window.contentItem());
    SECTION("left") {
        host->setX(0);
    }
    SECTION("right") {
        host->setX(560);
    }
    auto* menu = host->findChild<QObject*>(QStringLiteral("mainMenu"));
    auto* child = host->findChild<QObject*>(QStringLiteral("childMenu"));
    REQUIRE(menu);
    REQUIRE(child);
    REQUIRE(QMetaObject::invokeMethod(host, "showMenu"));
    QElapsedTimer timer;
    timer.start();
    while (!child->property("opened").toBool() && timer.elapsed() < 1500) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    REQUIRE(child->property("visible").toBool());
    const auto bounds = [](QObject* popup) {
        auto* item = popup->property("contentItem").value<QQuickItem*>();
        const QPointF pos = item->mapToScene(QPointF(-popup->property("leftPadding").toReal(),
                                                     -popup->property("topPadding").toReal()));
        return QRectF(
            pos, QSizeF(popup->property("width").toReal(), popup->property("height").toReal()));
    };
    auto* opener = child->property("parent").value<QObject*>();
    REQUIRE(opener);
    auto* row = qobject_cast<QQuickItem*>(opener);
    REQUIRE(row);
    CHECK(row->mapToScene(QPointF(0, row->height())).y() <= window.height());
    const auto first = bounds(menu);
    const auto second = bounds(child);
    CAPTURE(first.x(), first.width(), second.x(), second.width(), second.y());
    CHECK_FALSE(first.intersects(second));
    CHECK(second.left() >= 0);
    CHECK(second.right() <= window.width());
    CHECK(second.bottom() <= window.height());
}

TEST_CASE("App menu: a submenu that is not shown has no row and stays closed") {
    QQmlEngine engine;
    QQuickWindow window;
    window.resize(900, 500);
    window.show();
    QQmlComponent component(&engine);
    component.setData(R"(
        import QtQuick
        import Ghostnote.App
        Item {
            id: host
            AppMenu {
                id: menu
                AppMenuItem { text: "First" }
                AppMenu {
                    id: childMenu
                    objectName: "childMenu"
                    title: "Hidden"
                    shown: false
                    enabled: false
                    AppMenuItem { text: "Nested" }
                }
            }
            function showMenu() { menu.open(); }
            function childRow() { return menu.itemAt(1); }
        }
    )",
                      QUrl());
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());
    std::unique_ptr<QObject> object(component.create());
    auto* host = qobject_cast<QQuickItem*>(object.get());
    REQUIRE(host);
    host->setParentItem(window.contentItem());
    REQUIRE(QMetaObject::invokeMethod(host, "showMenu"));
    QCoreApplication::processEvents();
    QVariant row;
    REQUIRE(QMetaObject::invokeMethod(host, "childRow", Q_RETURN_ARG(QVariant, row)));
    auto* item = qobject_cast<QQuickItem*>(row.value<QObject*>());
    REQUIRE(item);
    CHECK_FALSE(item->isVisible());
    CHECK(item->implicitHeight() == 0);
    auto* child = host->findChild<QObject*>(QStringLiteral("childMenu"));
    REQUIRE(child);
    CHECK_FALSE(child->property("visible").toBool());
}
