// SPDX-License-Identifier: AGPL-3.0-or-later
#include "chat_controller.hpp"
#include <QQmlComponent>
#include <QQmlEngine>
#include <QVariant>
#include <catch2/catch_test_macros.hpp>

#include <memory>

TEST_CASE("Chat settings expose the current service without opting into outside access") {
    QQmlEngine engine;
    QQmlComponent component(&engine);
    component.loadFromModule("Ghostnote.App", "ChatSettings");
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());
    ghostnote::app::ChatController controller;
    std::unique_ptr<QObject> settings(
        component.createWithInitialProperties({{"controller", QVariant::fromValue(&controller)}}));
    REQUIRE(settings);
    CHECK_FALSE(controller.property("externalEnabled").toBool());
    CHECK_FALSE(controller.property("allowEditsForService").toBool());
    const auto* destination = settings->findChild<QObject*>("chatDestination");
    REQUIRE(destination);
    CHECK_FALSE(destination->property("text").toString().isEmpty());

    REQUIRE(settings->setProperty("page", 1));
    auto* permission = settings->findChild<QObject*>("chatReadPermission");
    REQUIRE(permission);
    REQUIRE(controller.setProperty("askTools", QStringList{"read"}));
    CHECK(permission->property("currentIndex").toInt() == 1);
    REQUIRE(settings->setProperty("page", 2));
    auto* key = settings->findChild<QObject*>("chatApiKey");
    REQUIRE(key);
    CHECK(key->property("echoMode").toInt() != 0);
    REQUIRE(key->setProperty("text", "session-only"));
    REQUIRE(QMetaObject::invokeMethod(settings.get(), "clearSecret"));
    CHECK(key->property("text").toString().isEmpty());
    CHECK_FALSE(controller.property("externalEnabled").toBool());
}
