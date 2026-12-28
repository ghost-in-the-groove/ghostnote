// SPDX-License-Identifier: AGPL-3.0-or-later
// The cards that float over the score stay inside the view, however narrow
// the window leaves it.
#include "settle.hpp"
#include <QMetaObject>
#include <QObject>
#include <QQmlApplicationEngine>
#include <QQmlExtensionPlugin>
#include <QQuickItem>
#include <QQuickWindow>
#include <QString>
#include <QTemporaryDir>
#include <catch2/catch_test_macros.hpp>

using ghostnote::app::testing::settle;

Q_IMPORT_QML_PLUGIN(Ghostnote_AppPlugin)

namespace {} // namespace

TEST_CASE("score cards: the text card fits a narrow window", "[app][text]") {
    const QTemporaryDir dir;
    REQUIRE(dir.isValid());
    QQmlApplicationEngine engine;
    engine.setInitialProperties({
        {QStringLiteral("rememberSettings"), false},
        {QStringLiteral("windowStateFile"), dir.filePath(QStringLiteral("window.ini"))},
        {QStringLiteral("recoveryFolder"), dir.filePath(QStringLiteral("recovery"))},
    });
    engine.loadFromModule("Ghostnote.App", "Main");
    REQUIRE_FALSE(engine.rootObjects().isEmpty());
    auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().front());
    REQUIRE(window != nullptr);
    window->resize(760, 700);
    auto* documents = window->findChild<QObject*>(QStringLiteral("documents"));
    REQUIRE(documents != nullptr);
    REQUIRE(QMetaObject::invokeMethod(documents, "newSong",
                                      Q_ARG(QString, QStringLiteral("electric-guitar"))));
    auto* view = window->findChild<QQuickItem*>(QStringLiteral("scoreView"));
    REQUIRE(view != nullptr);

    QObject* card = nullptr;
    REQUIRE(settle([&] {
        if (window->width() != 760 || view->width() <= 0.0) {
            return false;
        }
        QMetaObject::invokeMethod(view, "openTextPopupAtCaret");
        card = window->findChild<QObject*>(QStringLiteral("textPopup"));
        return card != nullptr && card->property("opened").toBool();
    }));
    const double left = card->property("x").toDouble();
    const double wide = card->property("width").toDouble();
    CHECK(left >= 0.0);
    CHECK(left + wide <= view->width());
}
