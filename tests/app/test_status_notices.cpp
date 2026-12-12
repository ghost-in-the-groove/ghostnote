// SPDX-License-Identifier: AGPL-3.0-or-later
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlExtensionPlugin>
#include <QQuickItem>
#include <QQuickWindow>
#include <catch2/catch_test_macros.hpp>

#include <memory>

Q_IMPORT_QML_PLUGIN(Ghostnote_AppPlugin)

TEST_CASE("Status notices: one total with only the relevant categories", "[app][status]") {
    QQmlEngine engine;
    QQuickWindow window;
    window.resize(760, 480);
    QQmlComponent component(&engine);
    component.loadFromModule("Ghostnote.App", "StatusNotices");
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());
    std::unique_ptr<QObject> object(
        component.createWithInitialProperties({{QStringLiteral("imports"), 2},
                                               {QStringLiteral("measures"), 0},
                                               {QStringLiteral("layouts"), 3}}));
    auto* button = qobject_cast<QQuickItem*>(object.get());
    REQUIRE(button != nullptr);
    button->setParentItem(window.contentItem());
    button->setY(450);
    CHECK(button->property("total").toInt() == 5);
    REQUIRE(QMetaObject::invokeMethod(button, "clicked"));
    auto* menu = button->findChild<QObject*>(QStringLiteral("statusMenu"));
    REQUIRE(menu != nullptr);
    CHECK(menu->property("visible").toBool());
    auto* imports = menu->findChild<QObject*>(QStringLiteral("importWarningsLabel"));
    auto* measures = menu->findChild<QObject*>(QStringLiteral("measureIssuesLabel"));
    auto* layouts = menu->findChild<QObject*>(QStringLiteral("layoutIssuesLabel"));
    REQUIRE(imports != nullptr);
    REQUIRE(measures != nullptr);
    REQUIRE(layouts != nullptr);
    CHECK(imports->property("shown").toBool());
    CHECK_FALSE(measures->property("shown").toBool());
    CHECK(layouts->property("shown").toBool());
    button->setProperty("imports", 0);
    button->setProperty("measures", 1);
    CHECK(button->property("total").toInt() == 4);
    CHECK_FALSE(imports->property("shown").toBool());
    CHECK(measures->property("shown").toBool());
    button->setProperty("layouts", 0);
    button->setProperty("measures", 0);
    CHECK_FALSE(button->isVisible());
    // The menu remains visible until its exit transition finishes.
    QElapsedTimer timer;
    timer.start();
    while (menu->property("visible").toBool() && timer.elapsed() < 2000) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    CHECK_FALSE(menu->property("visible").toBool());
}
