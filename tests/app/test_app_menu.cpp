// SPDX-License-Identifier: AGPL-3.0-or-later
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <catch2/catch_test_macros.hpp>

#include <memory>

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
