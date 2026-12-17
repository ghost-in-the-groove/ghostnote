// SPDX-License-Identifier: AGPL-3.0-or-later
#include <QQmlEngine>
#include <QQmlComponent>
#include <QQmlExtensionPlugin>
#include <catch2/catch_test_macros.hpp>
Q_IMPORT_QML_PLUGIN(Ghostnote_AppPlugin)

TEST_CASE("Chord explorer loads in the editor", "[app][chord]") {
    QQmlEngine engine;
    QQmlComponent component(&engine);
    component.loadFromModule("Ghostnote.App", "ChordExplorer");
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());
}
