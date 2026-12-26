// SPDX-License-Identifier: AGPL-3.0-or-later
#include "lower_panel.hpp"
#include "meter_hub.hpp"
#include "percussion_editor.hpp"
#include <QCoreApplication>
#include <QMouseEvent>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <catch2/catch_test_macros.hpp>

#include <memory>

using namespace ghostnote::app;

TEST_CASE("app: percussion pattern keeps stroke identity, voice and undo", "[app][percussion]") {
    ScoreDocument score;
    score.newSong(QStringLiteral("drum-kit"));
    PercussionEditor editor;
    editor.setDocument(&score);
    editor.hit(92);
    const auto pattern = [&] {
        return editor.pattern();
    };
    REQUIRE_FALSE(pattern().isEmpty());
    CHECK(pattern().front().toMap().value(QStringLiteral("codes")).toList().contains(92));
    editor.hit(44);
    const auto closed = pattern().front().toMap().value(QStringLiteral("codes")).toList();
    CHECK(closed.contains(44));
    CHECK(closed.contains(92)); // Foot and stick have distinct lanes.
    score.undo();
    CHECK_FALSE(pattern().front().toMap().value(QStringLiteral("codes")).toList().contains(44));
    CHECK(pattern().front().toMap().value(QStringLiteral("codes")).toList().contains(92));
    REQUIRE(pattern().size() > 1);
    editor.goToStep(1);
    CHECK(editor.currentStep() == 1);
    editor.hit(38);
    CHECK(pattern().at(1).toMap().value(QStringLiteral("codes")).toList().contains(38));
    editor.setPosition(0.0);
    editor.goToStep(0);
    CHECK(score.caret().beat == 1);
    editor.setPosition(-1.0);
    editor.goToStep(0);
    CHECK(score.caret().beat == 0);
    score.setCaretVoice(2);
    REQUIRE_FALSE(pattern().isEmpty());
    CHECK(pattern().front().toMap().value(QStringLiteral("codes")).toList().isEmpty());
    editor.setDocument(nullptr);
    CHECK(pattern().isEmpty());
}

TEST_CASE("app: the percussion pattern shows the four measures around when they fit",
          "[app][percussion]") {
    ScoreDocument score;
    score.newSong(QStringLiteral("drum-kit"));
    PercussionEditor editor;
    editor.setDocument(&score);
    while (score.song()->track(0).staff(0).measureCount() < 8) {
        score.insertMeasure(true);
    }
    const auto at = [&](int step, const QString& what) {
        return editor.pattern().at(step).toMap().value(what).toInt();
    };
    // Four quarters in the second measure, one in each of the others.
    for (int measure = 0; measure < 8; ++measure) {
        for (int beat = 0; beat < (measure == 1 ? 4 : 1); ++beat) {
            score.caretToNote(0, 0, measure, 0, beat, 1);
            editor.hit(38);
        }
    }
    score.caretToNote(0, 0, 1, 0, 2, 1);
    // One and a place for more, the four, and the other two measures' own.
    REQUIRE(editor.pattern().size() == 10);
    CHECK(at(0, QStringLiteral("measure")) == 0);
    CHECK(at(2, QStringLiteral("measure")) == 1);
    CHECK(at(9, QStringLiteral("group")) == 3);
    CHECK(editor.currentStep() == 4);
    // A step of another measure takes the caret there, and the pattern stays.
    editor.goToStep(8);
    CHECK(score.caret().measure == 3);
    CHECK(score.caret().beat == 0);
    CHECK(editor.currentStep() == 8);
    CHECK(editor.pattern().size() == 10);
    // The measures after are the next four.
    score.caretToNote(0, 0, 4, 0, 0, 1);
    CHECK(editor.pattern().size() == 8);
    CHECK(at(0, QStringLiteral("measure")) == 4);
}

TEST_CASE("app: percussion layouts share selection and audition never edits", "[app][percussion]") {
    ScoreDocument score;
    score.newSong(QStringLiteral("drum-kit"));
    QStringList warnings;
    QQmlEngine engine;
    QObject::connect(&engine, &QQmlEngine::warnings, &engine, [&](const QList<QQmlError>& list) {
        for (const auto& error : list) {
            if (!error.toString().contains(
                    QStringLiteral("The current style does not support customization"))) {
                warnings.append(error.toString());
            }
        }
    });
    QQuickWindow window;
    window.resize(1150, 420);
    QQmlComponent component(&engine);
    component.loadFromModule("Ghostnote.App", "PercussionPane");
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());
    std::unique_ptr<QObject> pane(component.createWithInitialProperties(
        {{QStringLiteral("document"), QVariant::fromValue(&score)},
         {QStringLiteral("position"), -1.0}}));
    auto* item = qobject_cast<QQuickItem*>(pane.get());
    REQUIRE(item);
    item->setParentItem(window.contentItem());
    item->setSize(window.size());
    window.show();
    QCoreApplication::processEvents();
    const auto click = [&](const QPointF& point) {
        QMouseEvent press(QEvent::MouseButtonPress, point, point, Qt::LeftButton, Qt::LeftButton,
                          Qt::NoModifier);
        QCoreApplication::sendEvent(&window, &press);
        QMouseEvent release(QEvent::MouseButtonRelease, point, point, Qt::LeftButton, Qt::NoButton,
                            Qt::NoModifier);
        QCoreApplication::sendEvent(&window, &release);
        QCoreApplication::processEvents();
    };
    const auto target = [&](const QString& name) -> QQuickItem* {
        const auto find = [&](auto&& self, QQuickItem* parent) -> QQuickItem* {
            if (parent->objectName() == name) {
                return parent;
            }
            for (auto* child : parent->childItems()) {
                if (auto* found = self(self, child)) {
                    return found;
                }
            }
            return nullptr;
        };
        return find(find, item);
    };
    auto* view = target(QStringLiteral("percussionView"));
    auto* kitStyle = target(QStringLiteral("percussionKitStyle"));
    REQUIRE(view);
    CHECK(view->property("count").toInt() == 4);
    REQUIRE(kitStyle);
    CHECK(kitStyle->property("count").toInt() == 3);
    auto* ride = target(QStringLiteral("drumTarget51"));
    INFO(warnings.join(QLatin1Char('\n')).toStdString());
    REQUIRE(ride);
    const auto centre = ride->mapToScene(ride->boundingRect().center());
    click(centre);
    CHECK(item->property("variation").toInt() == 53);
    CHECK(ride->mapToScene(ride->boundingRect().center()) == centre);
    REQUIRE(item->setProperty("mirrored", true));
    auto* pedal = target(QStringLiteral("drumTarget44"));
    REQUIRE(pedal);
    click(pedal->mapToScene(pedal->boundingRect().center()));
    CHECK(item->property("variation").toInt() == 44);
    for (const auto& [key, stroke] : {std::pair{Qt::Key_1, 42}, std::pair{Qt::Key_2, 92},
                                      std::pair{Qt::Key_3, 46}, std::pair{Qt::Key_P, 44}}) {
        QKeyEvent press(QEvent::KeyPress, key, Qt::NoModifier);
        QCoreApplication::sendEvent(&window, &press);
        CHECK(item->property("variation").toInt() == stroke);
    }
    REQUIRE(item->setProperty("mirrored", false));
    // The electronic kit uses the studio kit's perspective. The same
    // point still plays the ride bell after switching between them.
    // All layouts leave the top of the kick clear of the rack toms.
    for (const auto& [index, preset] : {std::pair{0, 0}, std::pair{1, 2}, std::pair{2, 1}}) {
        REQUIRE(QMetaObject::invokeMethod(kitStyle, "activated", Q_ARG(int, index)));
        CHECK(view->property("currentIndex").toInt() == 0);
        CHECK(item->property("preset").toInt() == preset);
        QCoreApplication::processEvents();
        if (preset == 2) {
            for (const int code : {38, 41, 43, 45, 47, 50}) {
                auto* drum = target(QStringLiteral("drumTarget%1").arg(code));
                REQUIRE(drum);
                const double depth = drum->height() - drum->property("faceHeight").toDouble();
                CHECK(depth < drum->width() * 0.16);
            }
            auto* pad = target(QStringLiteral("drumTarget51"));
            REQUIRE(pad);
            CHECK(pad->mapToScene(pad->boundingRect().center()) == centre);
            click(centre);
            CHECK(item->property("variation").toInt() == 53);
            REQUIRE(QMetaObject::invokeMethod(view, "activated", Q_ARG(int, 1)));
            CHECK_FALSE(kitStyle->isVisible());
            REQUIRE(QMetaObject::invokeMethod(view, "activated", Q_ARG(int, 0)));
            CHECK(kitStyle->isVisible());
            CHECK(kitStyle->property("currentIndex").toInt() == index);
        }
        auto* kick = target(QStringLiteral("drumTarget36"));
        REQUIRE(kick);
        REQUIRE_FALSE(kick->property("pedal").toBool());
        // The small mesh kick must not leave the old shell playable.
        if (preset == 2) {
            auto* cymbal = target(QStringLiteral("drumTarget51"));
            REQUIRE(cymbal);
            CHECK(kick->width() < cymbal->width() * 0.6);
        }
        // The two boards slant towards the player. Follow the outer edge
        // from toe to heel, including the space between the pedals.
        for (const bool mirrored : {false, true}) {
            REQUIRE(item->setProperty("mirrored", mirrored));
            QCoreApplication::processEvents();
            for (const int code : {44, 35}) {
                auto* board = target(QStringLiteral("drumTarget%1").arg(code));
                REQUIRE(board);
                const auto centrePoint = board->mapToScene(board->boundingRect().center());
                const double direction = mirrored ? -1.0 : 1.0;
                for (const double end : {-1.0, 1.0}) {
                    const auto point = [&](double across) {
                        return centrePoint +
                               QPointF(across * direction, 0.32) * end * board->height();
                    };
                    const auto inside = point(0.30);
                    CHECK(board->contains(board->mapFromScene(inside)));
                    CHECK_FALSE(board->contains(board->mapFromScene(point(-0.23))));
                    QMouseEvent move(QEvent::MouseMove, inside, inside, Qt::NoButton, Qt::NoButton,
                                     Qt::NoModifier);
                    QCoreApplication::sendEvent(&window, &move);
                    CHECK(board->property("hovered").toBool());
                    click(inside);
                    CHECK(item->property("variation").toInt() == code);
                }
            }
        }
        REQUIRE(item->setProperty("mirrored", false));
        for (const int code : {47, 45}) {
            auto* tom = target(QStringLiteral("drumTarget%1").arg(code));
            REQUIRE(tom);
            const auto hoop = tom->mapToScene({tom->width() * 0.5, tom->height() * 0.94});
            CHECK_FALSE(kick->contains(kick->mapFromScene(hoop)));
            if (code == 47) {
                CHECK(tom->mapToScene({tom->width() * 0.5, tom->height()}).y() <
                      kick->mapToScene({kick->width() * 0.5, 0}).y());
            }
            click(hoop);
            CHECK(item->property("variation").toInt() == code);
        }
        click(kick->mapToScene({kick->width() * 0.5, kick->height() * 0.02}));
        CHECK(item->property("variation").toInt() == 36);
    }
    REQUIRE(item->setProperty("preset", 0));
    PercussionEditor editor;
    editor.setDocument(&score);
    REQUIRE(item->setProperty("editing", false));
    for (const int code : {38, 91, 52, 96, 55, 54, 112, 56, 103, 63, 105, 80, 36}) {
        REQUIRE(QMetaObject::invokeMethod(item, "play", Q_ARG(int, code)));
        QCoreApplication::processEvents();
        CHECK(item->property("variation").toInt() == code);
        CHECK(editor.active().isEmpty());
    }
    REQUIRE(QMetaObject::invokeMethod(item, "play", Q_ARG(int, 92)));
    CHECK(editor.active().isEmpty());
    CHECK(item->property("variation").toInt() == 92);
    REQUIRE(item->setProperty("editing", true));
    REQUIRE(QMetaObject::invokeMethod(item, "preview"));
    CHECK(editor.active().isEmpty());
    REQUIRE(QMetaObject::invokeMethod(item, "play", Q_ARG(int, 92)));
    CHECK(editor.active().contains(92));
    auto* preview = target(QStringLiteral("percussionPreview"));
    REQUIRE(preview);
    click(preview->mapToScene(preview->boundingRect().center()));
    CHECK(editor.active().contains(92));
    for (int layout = 0; layout < 3; ++layout) {
        REQUIRE(item->setProperty("design", layout));
        REQUIRE(item->setProperty("preset", layout));
        for (const auto size : {QSize(1150, 420), QSize(840, 240), QSize(400, 180)}) {
            item->setSize(size);
            QCoreApplication::processEvents();
            CHECK(item->property("variation").toInt() == 92);
        }
    }
    REQUIRE(item->setProperty("position", 0.0));
    REQUIRE(QMetaObject::invokeMethod(item, "play", Q_ARG(int, 44)));
    CHECK_FALSE(editor.active().contains(44));
    INFO(warnings.join(QLatin1Char('\n')).toStdString());
    CHECK(warnings.empty());
}

TEST_CASE("app: percussion tools live in the lower panel tab row", "[app][percussion]") {
    ScoreDocument score;
    score.newSong(QStringLiteral("drum-kit"));
    LowerLanes lanes;
    lanes.syncWithDocument(&score);
    MeterHub meters;
    QQmlEngine engine;
    QQuickWindow window;
    window.resize(1440, 495);
    QQmlComponent component(&engine);
    component.loadFromModule("Ghostnote.App", "LowerPanel");
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());
    std::unique_ptr<QObject> lower(component.createWithInitialProperties(
        {{QStringLiteral("activeTab"), QStringLiteral("instrument")},
         {QStringLiteral("document"), QVariant::fromValue(&score)},
         {QStringLiteral("lanes"), QVariant::fromValue(&lanes)},
         {QStringLiteral("meters"), QVariant::fromValue(&meters)},
         {QStringLiteral("width"), 1440},
         {QStringLiteral("height"), 495}}));
    auto* panel = qobject_cast<QQuickItem*>(lower.get());
    REQUIRE(panel);
    panel->setParentItem(window.contentItem());
    window.show();
    QCoreApplication::processEvents();
    auto* loader = panel->findChild<QQuickItem*>(QStringLiteral("percussionLoader"));
    REQUIRE(loader);
    REQUIRE(loader->property("active").toBool());
    auto* edit = panel->findChild<QQuickItem*>(QStringLiteral("percussionEdit"));
    REQUIRE(edit);
    const auto button = edit->mapToScene(edit->boundingRect().center());
    CHECK(edit->isVisible());
    CHECK(button.y() < loader->y());
    CHECK(button.x() < panel->width());
    panel->setProperty("activeTab", QStringLiteral("piano-roll"));
    QCoreApplication::processEvents();
    CHECK_FALSE(loader->property("active").toBool());
}
