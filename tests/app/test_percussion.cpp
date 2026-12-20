// SPDX-License-Identifier: AGPL-3.0-or-later
#include "percussion_editor.hpp"
#include <QCoreApplication>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <catch2/catch_test_macros.hpp>

#include <memory>
using namespace ghostnote::app;
TEST_CASE("Percussion: the score digits and the dock edit the same kit", "[app][percussion]") {
    ScoreDocument score;
    score.newSong(QStringLiteral("drum-kit"));
    PercussionEditor editor;
    editor.setDocument(&score);
    score.moveCaret(ScoreDocument::CaretMove::StringDown);
    score.typeDigit(1);
    CHECK(editor.active().contains(42));
    score.typeDigit(2);
    CHECK(editor.active().contains(92));
    score.typeDigit(3);
    CHECK(editor.active().contains(46));
    editor.hit(63);
    CHECK(editor.active().contains(63));
    CHECK(editor.active().contains(46));
    editor.extract(static_cast<int>(ghostnote::core::DrumGroup::Congas));
    REQUIRE(score.editedSong()->trackCount() == 2);
    score.undo();
    REQUIRE(score.editedSong()->trackCount() == 1);
    CHECK(editor.active().contains(63));
}
TEST_CASE("Percussion: the four pages load from a single document and kit", "[app][percussion]") {
    ScoreDocument score;
    score.newSong(QStringLiteral("drum-kit"));
    score.moveCaret(ScoreDocument::CaretMove::StringDown);
    score.typeDigit(2);
    QStringList warnings;
    QQmlEngine engine;
    QObject::connect(&engine, &QQmlEngine::warnings, &engine, [&](const QList<QQmlError>& list) {
        for (const auto& e : list) {
            if (!e.toString().contains(
                    QStringLiteral("The current style does not support customization"))) {
                warnings.append(e.toString());
            }
        }
    });
    QQuickWindow window;
    window.resize(900, 280);
    QQmlComponent pane(&engine);
    pane.loadFromModule("Ghostnote.App", "PercussionPane");
    INFO(pane.errorString().toStdString());
    REQUIRE(pane.isReady());
    std::unique_ptr<QObject> obj(
        pane.createWithInitialProperties({{QStringLiteral("document"), QVariant::fromValue(&score)},
                                          {QStringLiteral("width"), 900},
                                          {QStringLiteral("height"), 280},
                                          {QStringLiteral("position"), -1.0}}));
    auto* item = qobject_cast<QQuickItem*>(obj.get());
    REQUIRE(item);
    item->setParentItem(window.contentItem());
    window.show();
    for (int page = 0; page < 4; ++page) {
        REQUIRE(item->setProperty("chosen", page));
        QCoreApplication::processEvents();
        CHECK(item->property("page").toInt() == page);
    }
    score.typeDigit(0);
    CHECK(item->property("page").toInt() == 2);
    INFO(warnings.join(QLatin1Char('\n')).toStdString());
    CHECK(warnings.empty());
}
