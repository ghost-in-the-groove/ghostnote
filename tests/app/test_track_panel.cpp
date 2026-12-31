// SPDX-License-Identifier: AGPL-3.0-or-later
// The Track tab as it is pressed (ADR-0495): its style, strings, capo and
// switches change the song shown, and undoing shows them back.
#include <ghostnote/core/playing_style.hpp>

#include "audio_controller.hpp"
#include "meter_hub.hpp"
#include "songs_to_edit.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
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

    // Nor has it two sides to bring together (ADR-0020).
    CHECK_FALSE(item("trackStereo")->isVisible());

    // A guitar has articulations to choose, whatever plays it (ADR-0514).
    QQuickItem* smart = item("trackSmartArticulations");
    CHECK(smart->isVisible());
    CHECK_FALSE(smart->property("on").toBool());
    press(smart);
    CHECK(score.song()->track(0).smartArticulations());
    CHECK(smart->property("on").toBool());
    score.undo();
    REQUIRE(edited.laidOut());
    CHECK_FALSE(smart->property("on").toBool());

    // The eye is the reader's own: it never changes the song.
    press(item("playedStrokesButton"));
    CHECK(score.playedStrokes());
    press(item("playedStrokesButton"));
    CHECK_FALSE(score.playedStrokes());
    CHECK(edited.unchanged());
}

TEST_CASE("Track panel: a drum track names the kit it plays, and offers its takes",
          "[app][track-panel]") {
    ghostnote::app::testing::SongToEdit edited("band.gp");
    ghostnote::app::ScoreDocument& score = edited.score;
    score.setTrack(2);
    ghostnote::app::MeterHub meters;
    AudioController audio;
    audio.setDocument(&score);
    QQmlEngine engine;
    QQuickWindow window;
    window.resize(400, 900);
    QQmlComponent component(&engine);
    component.setData("import Ghostnote.App\nSongPane {}", QUrl());
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());
    const std::unique_ptr<QObject> made(component.createWithInitialProperties(
        {{QStringLiteral("document"), QVariant::fromValue(&score)},
         {QStringLiteral("meters"), QVariant::fromValue(&meters)},
         {QStringLiteral("playback"), QVariant::fromValue(&audio)},
         {QStringLiteral("tab"), 1},
         {QStringLiteral("width"), 320.0},
         {QStringLiteral("height"), 880.0}}));
    auto* pane = qobject_cast<QQuickItem*>(made.get());
    REQUIRE(pane != nullptr);
    pane->setParentItem(window.contentItem());
    window.show();
    QCoreApplication::processEvents();

    QQuickItem* kit = itemUnder(pane, QStringLiteral("trackKitSource"));
    QQuickItem* varies = itemUnder(pane, QStringLiteral("trackVariedTakes"));
    REQUIRE(kit != nullptr);
    REQUIRE(varies != nullptr);
    CHECK_FALSE(kit->isVisible());
    CHECK_FALSE(varies->isVisible());

    audio.setSfz(QStringLiteral("percussion"), QString::fromUtf8(GHOSTNOTE_TEST_SFZ));
    QElapsedTimer clock;
    clock.start();
    while (audio.loadingSoundFont() && clock.elapsed() < 10000) {
        QCoreApplication::processEvents();
    }
    REQUIRE_FALSE(audio.loadingSoundFont());
    CHECK(kit->isVisible());
    CHECK(kit->property("text").toString() == QStringLiteral("test-guitar"));
    CHECK(varies->isVisible());

    // A kit has two sides, which it can bring together (ADR-0020).
    QQuickItem* stereo = itemUnder(pane, QStringLiteral("trackStereo"));
    REQUIRE(stereo != nullptr);
    CHECK(stereo->isVisible());
    CHECK(stereo->property("on").toBool());
    REQUIRE(QMetaObject::invokeMethod(stereo, "click"));
    REQUIRE(edited.laidOut());
    CHECK_FALSE(stereo->property("on").toBool());
    CHECK(score.song()->track(2).mix().mono);
    score.undo();
    REQUIRE(edited.laidOut());
    CHECK(stereo->property("on").toBool());

    // Its own takes, a switch that goes when no take varies (ADR-0495).
    QQuickItem* doubled = itemUnder(pane, QStringLiteral("trackDoubled"));
    REQUIRE(doubled != nullptr);
    CHECK(doubled->isVisible());
    CHECK_FALSE(doubled->property("on").toBool());
    REQUIRE(QMetaObject::invokeMethod(doubled, "click"));
    REQUIRE(edited.laidOut());
    CHECK(doubled->property("on").toBool());
    CHECK(score.song()->track(2).doubled());
    score.undo();
    REQUIRE(edited.laidOut());
    CHECK_FALSE(doubled->property("on").toBool());
    score.setVariedTakes(2, false);
    REQUIRE(edited.laidOut());
    CHECK_FALSE(doubled->isVisible());
    score.undo();
    REQUIRE(edited.laidOut());

    // The player's two switches, each undone in one step (ADR-0513, ADR-0514).
    QQuickItem* human = itemUnder(pane, QStringLiteral("trackHumanTouch"));
    QQuickItem* smart = itemUnder(pane, QStringLiteral("trackSmartArticulations"));
    REQUIRE(human != nullptr);
    REQUIRE(smart != nullptr);
    CHECK_FALSE(itemUnder(pane, QStringLiteral("trackStyleSection"))->isVisible());
    for (QQuickItem* row : {human, smart}) {
        CHECK(row->isVisible());
        CHECK_FALSE(row->property("on").toBool());
        REQUIRE(QMetaObject::invokeMethod(row, "click"));
        REQUIRE(edited.laidOut());
        CHECK(row->property("on").toBool());
        CHECK((row == human ? score.song()->track(2).humanTouch()
                            : score.song()->track(2).smartArticulations()));
        score.undo();
        REQUIRE(edited.laidOut());
        CHECK_FALSE(row->property("on").toBool());
    }

    // A piano has no articulations to choose. A pitched track names its own
    // sound, in its button.
    score.setTrack(1);
    CHECK(human->isVisible());
    CHECK_FALSE(smart->isVisible());
    CHECK_FALSE(kit->isVisible());
    // Nobody plays a helicopter.
    score.setTrackProgram(1, 125);
    REQUIRE(edited.laidOut());
    CHECK_FALSE(human->isVisible());
    score.undo();
    REQUIRE(edited.laidOut());
    CHECK(human->isVisible());
    score.setTrack(2);
    CHECK(kit->isVisible());

    audio.clearSfz(QStringLiteral("percussion"));
    CHECK_FALSE(kit->isVisible());
    CHECK_FALSE(varies->isVisible());
}
