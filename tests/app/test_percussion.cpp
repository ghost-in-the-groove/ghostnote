// SPDX-License-Identifier: AGPL-3.0-or-later
#include "percussion_editor.hpp"
#include <QCoreApplication>
#include <QObject>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QVariant>
#include <QVariantMap>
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
TEST_CASE("Percussion: the kit is told again only when its strokes are others",
          "[app][percussion]") {
    ScoreDocument score;
    score.newSong(QStringLiteral("drum-kit"));
    PercussionEditor editor;
    editor.setDocument(&score);
    int kits = 0;
    int groups = 0;
    int families = 0;
    QObject::connect(&editor, &PercussionEditor::kitChanged, [&kits] { ++kits; });
    QObject::connect(&editor, &PercussionEditor::groupsChanged, [&groups] { ++groups; });
    QObject::connect(&editor, &PercussionEditor::familiesChanged, [&families] { ++families; });
    const auto used = [&editor](int code) {
        for (const QVariant& stroke : editor.strokes()) {
            if (stroke.toMap().value(QStringLiteral("code")).toInt() == code) {
                return stroke.toMap().value(QStringLiteral("used")).toBool();
            }
        }
        return false;
    };
    const auto hits = [&editor] {
        return editor.groups().front().toMap().value(QStringLiteral("hits")).toInt();
    };

    // The first conga: a stroke in use and a group more.
    editor.hit(63);
    CHECK(kits == 1);
    CHECK(families == 1);
    CHECK(used(63));
    REQUIRE(editor.families().size() == 1);
    CHECK(hits() == 1);

    // Another, and its mix level, change what the group holds and no stroke.
    groups = 0;
    score.moveCaret(ScoreDocument::CaretMove::NextBeat);
    editor.hit(63);
    CHECK(hits() == 2);
    CHECK(groups == 1);
    editor.mix(static_cast<int>(ghostnote::core::DrumGroup::Congas), 40, 0, false, false);
    CHECK(editor.groups().front().toMap().value(QStringLiteral("volume")).toInt() == 40);
    CHECK(groups == 2);
    CHECK(kits == 1);
    CHECK(families == 1);

    // Brushes, undo back to no conga and another drum track are all told.
    editor.useBrushes(true);
    CHECK(kits == 2);
    CHECK(editor.brushes());
    for (int i = 0; i < 4; ++i) {
        score.undo();
    }
    CHECK_FALSE(used(63));
    CHECK_FALSE(editor.brushes());
    CHECK(editor.families().isEmpty());
    const int before = kits;
    score.addTrack(QStringLiteral("drum-kit"));
    score.setCaretTrack(1);
    CHECK(kits == before + 1);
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
        if (page == 1) {
            // A stroke written does not take the other pads away.
            const QQuickItem* pads = nullptr;
            for (QQuickItem* each : item->findChildren<QQuickItem*>()) {
                pads = each->objectName() == QStringLiteral("percussionPads") ? each : pads;
            }
            REQUIRE(pads != nullptr);
            CHECK(pads->property("count").toInt() >= 16);
        }
    }
    score.typeDigit(0);
    CHECK(item->property("page").toInt() == 2);
    INFO(warnings.join(QLatin1Char('\n')).toStdString());
    CHECK(warnings.empty());
}
