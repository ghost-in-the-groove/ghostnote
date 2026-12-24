// SPDX-License-Identifier: AGPL-3.0-or-later
// The Track tab as it is pressed (ADR-0495): its style, strings, capo and
// switches change the song shown, and undoing shows them back.
#include <ghostnote/core/playing_style.hpp>

#include "meter_hub.hpp"
#include "songs_to_edit.hpp"
#include <QMetaObject>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QUrl>
#include <QVariant>
#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <string>

namespace {

using ghostnote::core::PlayingStyle;

QQuickItem* itemUnder(QQuickItem* from, const QString& name) {
    if (from->objectName() == name) {
        return from;
    }
    const QList<QQuickItem*> children = from->childItems();
    for (QQuickItem* child : children) {
        if (QQuickItem* found = itemUnder(child, name)) {
            return found;
        }
    }
    return nullptr;
}

} // namespace

TEST_CASE("Track panel: what is pressed changes the track, and undoing shows it back",
          "[app][track-panel]") {
    ghostnote::app::testing::SongToEdit edited("new");
    ghostnote::app::ScoreDocument& score = edited.score;
    ghostnote::app::MeterHub meters;
    QQmlEngine engine;
    QQuickWindow window;
    window.resize(400, 900);
    QQmlComponent component(&engine);
    component.setData(R"(import Ghostnote.App
SongPane { onPlayedStrokesRequested: shown => document.playedStrokes = shown })",
                      QUrl());
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());
    const std::unique_ptr<QObject> made(component.createWithInitialProperties(
        {{QStringLiteral("document"), QVariant::fromValue(&score)},
         {QStringLiteral("meters"), QVariant::fromValue(&meters)},
         {QStringLiteral("tab"), 1},
         {QStringLiteral("width"), 320.0},
         {QStringLiteral("height"), 880.0}}));
    auto* pane = qobject_cast<QQuickItem*>(made.get());
    REQUIRE(pane != nullptr);
    pane->setParentItem(window.contentItem());
    window.show();
    QCoreApplication::processEvents();

    const auto item = [&](const char* name, QQuickItem* in = nullptr) {
        QQuickItem* found = itemUnder(in != nullptr ? in : pane, QString::fromLatin1(name));
        INFO(name);
        REQUIRE(found != nullptr);
        return found;
    };
    const auto press = [&](QQuickItem* button) {
        REQUIRE(QMetaObject::invokeMethod(button, "click"));
        REQUIRE(edited.laidOut());
    };
    const auto explained = [&] {
        return item("playingExplained")->property("text").toString();
    };
    const auto tuning = [&] {
        return score.trackTuning(0).value(QStringLiteral("notes")).toString();
    };

    // The hand, and what the panel says of it.
    const QString usual = explained();
    CHECK_FALSE(usual.isEmpty());
    press(item("playingHand-fingers"));
    CHECK(score.song()->track(0).playingStyle() == PlayingStyle::Fingers);
    CHECK_FALSE(explained() == usual);
    score.undo();
    CHECK(explained() == usual);

    // One of its ways, by the control of them.
    REQUIRE(QMetaObject::invokeMethod(item("playingWays"), "activated", Q_ARG(int, 2)));
    CHECK(score.song()->track(0).playingStyle() == PlayingStyle::PickDown);
    score.undo();
    REQUIRE(edited.laidOut());

    // The lowest string a tone down, and undone in one step.
    const QString before = tuning();
    press(item("stringDown", item("string6")));
    press(item("stringDown", item("string6")));
    CHECK(tuning() == QStringLiteral("D2 A2 D3 G3 B3 E4"));
    score.undo();
    REQUIRE(edited.laidOut());
    CHECK(tuning() == before);
    CHECK(edited.unchanged());

    // The switch waits for a sampled instrument, which the synthesizer is not.
    QQuickItem* varies = item("trackVariedTakes");
    CHECK_FALSE(varies->isVisible());
    CHECK(varies->property("on").toBool());
    press(varies);
    CHECK_FALSE(score.song()->track(0).variedTakes());
    CHECK_FALSE(varies->property("on").toBool());
    score.undo();
    CHECK(varies->property("on").toBool());

    // The eye is the reader's own: it never changes the song.
    press(item("playedStrokesButton"));
    CHECK(score.playedStrokes());
    press(item("playedStrokesButton"));
    CHECK_FALSE(score.playedStrokes());
    CHECK(edited.unchanged());
}
