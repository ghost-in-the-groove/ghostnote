// SPDX-License-Identifier: AGPL-3.0-or-later
// The panel of the tracks in view (ADR-0492): its eyes, what it shows at each
// width and height, and a mix that a click does not move.
#include "accessible_controls.hpp"
#include "meter_hub.hpp"
#include "score_document.hpp"
#include "songs_to_edit.hpp"
#include <QCoreApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlError>
#include <QQuickItem>
#include <QQuickWindow>
#include <QWheelEvent>
#include <catch2/catch_test_macros.hpp>

#include <memory>

namespace {

using ghostnote::app::MeterHub;
using ghostnote::app::ScoreDocument;
using ghostnote::app::testing::SongToEdit;

QList<QQuickItem*> itemsIn(QQuickItem* item, const QString& name) {
    QList<QQuickItem*> found;
    if (item->objectName() == name) {
        found << item;
    }
    for (QQuickItem* child : item->childItems()) {
        found << itemsIn(child, name);
    }
    return found;
}

/// The panel in a window of its own, on a song of six tracks, all in view.
struct SightRig {
    SongToEdit song{"new"};
    ScoreDocument& score = song.score;
    MeterHub meters;
    QQmlEngine engine;
    QStringList warnings;
    QQuickWindow window;
    std::unique_ptr<QObject> made;
    QQuickItem* pane = nullptr;

    SightRig() {
        QObject::connect(
            &engine, &QQmlEngine::warnings, &engine, [this](const QList<QQmlError>& list) {
                for (const QQmlError& warning : list) {
                    // The tests keep the platform's style.
                    if (!warning.toString().contains(
                            QStringLiteral("The current style does not support customization"))) {
                        warnings << warning.toString();
                    }
                }
            });
        for (const char* preset :
             {"acoustic-guitar", "electric-bass", "piano", "electric-guitar", "electric-guitar"}) {
            score.addTrack(QString::fromLatin1(preset));
        }
        score.showAllTracks();
        REQUIRE(song.laidOut());
        QQmlComponent component(&engine);
        component.loadFromModule("Ghostnote.App", "SightPane");
        INFO(component.errorString().toStdString());
        REQUIRE(component.isReady());
        made.reset(component.createWithInitialProperties(
            {{QStringLiteral("document"), QVariant::fromValue(&score)},
             {QStringLiteral("meters"), QVariant::fromValue(&meters)},
             {QStringLiteral("width"), 296.0},
             {QStringLiteral("height"), 600.0}}));
        pane = qobject_cast<QQuickItem*>(made.get());
        REQUIRE(pane != nullptr);
        window.resize(600, 600);
        pane->setParentItem(window.contentItem());
        window.show();
        QCoreApplication::processEvents();
    }

    /// Puts every part where it goes, which some do only as a frame is drawn: one
    /// event loop does not always bring it.
    static void arrange(QQuickItem* item) {
        item->ensurePolished();
        for (QQuickItem* child : item->childItems()) {
            arrange(child);
        }
    }
    /// The part called `name` of the row of `track`.
    QQuickItem* part(int track, const char* name) {
        arrange(pane);
        for (QQuickItem* row : itemsIn(pane, QStringLiteral("sightRow"))) {
            if (row->property("index").toInt() == track) {
                const auto parts = itemsIn(row, QString::fromLatin1(name));
                return parts.isEmpty() ? nullptr : parts.front();
            }
        }
        return nullptr;
    }
    QPointF middle(int track, const char* name) {
        auto* item = part(track, name);
        REQUIRE(item != nullptr);
        return item->mapToScene(item->boundingRect().center());
    }
    void mouse(QEvent::Type type, const QPointF& at, Qt::KeyboardModifiers keys = Qt::NoModifier) {
        QMouseEvent event(type, at, at, at,
                          type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton,
                          type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, keys);
        QCoreApplication::sendEvent(&window, &event);
        QCoreApplication::processEvents();
    }
    void click(const QPointF& at, Qt::KeyboardModifiers keys = Qt::NoModifier) {
        mouse(QEvent::MouseButtonPress, at, keys);
        mouse(QEvent::MouseButtonRelease, at, keys);
    }
    void press(const char* button) {
        const auto found = itemsIn(pane, QString::fromLatin1(button));
        REQUIRE(found.size() == 1);
        REQUIRE(QMetaObject::invokeMethod(found.front(), "clicked"));
        QCoreApplication::processEvents();
    }
    void size(double width, double height) {
        pane->setSize(QSizeF(width, height));
        QCoreApplication::processEvents();
    }
    [[nodiscard]] QList<int> shown() const {
        QList<int> tracks;
        for (int t = 0; t < static_cast<int>(score.trackNames().size()); ++t) {
            if (score.trackVisible(t)) {
                tracks << t;
            }
        }
        return tracks;
    }
};

} // namespace

TEST_CASE("Tracks in view: the eyes show and hide, one by one or drawn down", "[app][tracks]") {
    SightRig rig;
    rig.click(rig.middle(1, "sightEye"));
    CHECK(rig.shown() == QList<int>{0, 2, 3, 4, 5});
    rig.click(rig.middle(1, "sightEye"));
    CHECK(rig.shown().size() == 6);

    // Held and drawn down, it does the same to each row on its way, however
    // quick the hand.
    rig.mouse(QEvent::MouseButtonPress, rig.middle(1, "sightEye"));
    rig.mouse(QEvent::MouseMove, rig.middle(4, "sightEye"));
    rig.mouse(QEvent::MouseButtonRelease, rig.middle(4, "sightEye"));
    CHECK(rig.shown() == QList<int>{0, 5});

    // With Alt, that one alone; again, those before.
    rig.click(rig.middle(3, "sightEye"), Qt::AltModifier);
    CHECK(rig.shown() == QList<int>{3});
    rig.click(rig.middle(3, "sightEye")); // the last one stays
    CHECK(rig.shown() == QList<int>{3});
    rig.click(rig.middle(3, "sightEye"), Qt::AltModifier);
    CHECK(rig.shown() == QList<int>{0, 5});

    rig.press("sightAllButton");
    CHECK(rig.shown().size() == 6);
    rig.press("sightAllButton");
    CHECK(rig.shown() == QList<int>{0, 5});
    rig.press("sightSeveralButton");
    CHECK_FALSE(rig.score.multiTrack());
    CHECK(rig.shown() == QList<int>{rig.score.caretTrack()});
    INFO(rig.warnings.join(QLatin1Char('\n')).toStdString());
    CHECK(rig.warnings.isEmpty());
}

TEST_CASE("Tracks in view: rows go down to one line and to a strip as room goes", "[app][tracks]") {
    SightRig rig;
    const auto shows = [&rig](const char* name) {
        const auto* item = rig.part(0, name);
        return item != nullptr && item->isVisible();
    };
    CHECK_FALSE(rig.pane->property("dense").toBool());
    CHECK(shows("sightNotation"));
    CHECK(shows("sightPan"));

    // Not all of them fit in two lines: one each, and all of them do.
    rig.size(296, 200);
    CHECK(rig.pane->property("dense").toBool());
    CHECK_FALSE(shows("sightNotation"));
    CHECK(shows("sightPan"));
    CHECK(shows("sightVolume"));
    CHECK(6 * rig.part(0, "sightRow")->height() <= 200);
    // Asked for, two lines stay.
    rig.press("sightDenseButton");
    CHECK_FALSE(rig.pane->property("dense").toBool());
    rig.press("sightDenseButton");
    CHECK(rig.pane->property("rows").toString().isEmpty());

    rig.size(380, 200); // wide enough for how it is read as well
    CHECK(shows("sightNotation"));
    rig.size(68, 600); // the eyes, the icons and the short names
    CHECK(rig.pane->property("strip").toBool());
    CHECK(shows("sightEye"));
    CHECK(shows("sightNameLabel"));
    CHECK_FALSE(shows("sightVolume"));
    CHECK_FALSE(shows("sightMuteButton"));

    ghostnote::app::AccessibleControls accessible;
    for (const QSizeF& room :
         {QSizeF(68, 600), QSizeF(68, 200), QSizeF(220, 200), QSizeF(296, 600), QSizeF(560, 200)}) {
        const double width = room.width();
        rig.size(width, room.height());
        accessible.walk(rig.pane);
        // Nothing sticks out of its row, nor lies over the next part.
        for (const char* name : {"sightNameLabel", "sightVolume", "sightPan", "sightMuteButton"}) {
            const auto* item = rig.part(0, name);
            if (item != nullptr && item->isVisible()) {
                CAPTURE(width, room.height(), name);
                const QRectF at = item->mapRectToItem(rig.pane, item->boundingRect());
                CHECK(at.left() >= 0);
                CHECK(at.right() <= width);
            }
        }
    }
    INFO(accessible.problems().join(QStringLiteral(" | ")).toStdString());
    CHECK(accessible.problems().isEmpty());
    INFO(rig.warnings.join(QLatin1Char('\n')).toStdString());
    CHECK(rig.warnings.isEmpty());
}

TEST_CASE("Tracks in view: a click on the mix chooses the track and only a drag moves it",
          "[app][tracks][mix]") {
    SightRig rig;
    const auto before = rig.score.song()->track(2).mix();
    for (const char* control : {"sightVolume", "sightPan"}) {
        rig.score.focusTrack(0);
        const QPointF at = rig.middle(2, control);
        rig.click(at);
        CHECK(rig.score.caretTrack() == 2);
        QWheelEvent wheel(at, at, QPoint(), QPoint(0, 120), Qt::NoButton, Qt::NoModifier,
                          Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(&rig.window, &wheel);
        CHECK(rig.score.song()->track(2).mix() == before);
    }
    // From where it was, by as much as the hand moves.
    const QPointF at = rig.middle(2, "sightVolume");
    rig.mouse(QEvent::MouseButtonPress, at);
    rig.mouse(QEvent::MouseMove, at + QPointF(-12, 0));
    rig.mouse(QEvent::MouseButtonRelease, at + QPointF(-12, 0));
    const double moved = rig.score.song()->track(2).mix().volume;
    CHECK(moved < before.volume);
    CHECK(moved > before.volume - 0.3);
}

TEST_CASE("Tracks in view: the list goes to the track one moves to", "[app][tracks]") {
    SightRig rig;
    rig.pane->setHeight(150);
    QCoreApplication::processEvents();
    const auto lists = itemsIn(rig.pane, QStringLiteral("sightList"));
    REQUIRE(lists.size() == 1);
    REQUIRE(lists.front()->property("contentHeight").toDouble() > lists.front()->height());
    for (const int track : {5, 0}) {
        rig.score.focusTrack(track);
        QCoreApplication::processEvents();
        CHECK(rig.score.caretTrack() == track);
        QQuickItem* eye = rig.part(track, "sightEye");
        REQUIRE(eye != nullptr);
        const double y = eye->mapToItem(lists.front(), eye->boundingRect().center()).y();
        CHECK(y > 0);
        CHECK(y < lists.front()->height());
    }

    // Closing the last row in sight takes the caret to the one under it: the
    // list waits for the button to go up, or the hand would close that one too.
    rig.score.focusTrack(4);
    QCoreApplication::processEvents();
    const QPointF at = rig.middle(4, "sightEye");
    rig.mouse(QEvent::MouseButtonPress, at);
    CHECK(rig.score.caretTrack() == 5);
    rig.mouse(QEvent::MouseMove, at + QPointF(0, 1));
    rig.mouse(QEvent::MouseButtonRelease, at + QPointF(0, 1));
    CHECK(rig.shown() == QList<int>{0, 1, 2, 3, 5});
    const double y = lists.front()->mapFromScene(rig.middle(5, "sightEye")).y();
    CHECK(y < lists.front()->height());
}

TEST_CASE("Tracks in view: how a track is read, one way at least", "[app][tracks]") {
    SightRig rig;
    using View = ScoreDocument::View;
    REQUIRE(rig.score.trackView(0) == View::Both);
    const auto press = [&rig](int track, const char* name) {
        auto* button = rig.part(track, name);
        REQUIRE(button != nullptr);
        REQUIRE(QMetaObject::invokeMethod(button, "clicked"));
        QCoreApplication::processEvents();
    };
    press(0, "sightNotation");
    CHECK(rig.score.trackView(0) == View::Tablature);
    press(0, "sightTablature"); // the last way stays
    CHECK(rig.score.trackView(0) == View::Tablature);
    press(0, "sightNotation");
    CHECK(rig.score.trackView(0) == View::Both);
    // Asked of a hidden one, it shows read that way.
    rig.score.setTrackVisible(0, false);
    press(0, "sightTablature");
    CHECK(rig.score.trackVisible(0));
    CHECK(rig.score.trackView(0) == View::Tablature);
    CHECK(rig.part(3, "sightNotation") == nullptr); // a piano has one way
}
