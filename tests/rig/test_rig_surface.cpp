// SPDX-License-Identifier: AGPL-3.0-or-later
#include "../app/songs_to_edit.hpp"
#include "rig_editor.hpp"
#include <QCoreApplication>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QString>
#include <QVariantMap>
#include <catch2/catch_test_macros.hpp>

#include <memory>

namespace {

// Walk the visual tree to include delegates created by the repeater.
QQuickItem* visualChild(QQuickItem& parent, const QString& name) {
    for (auto* child : parent.childItems()) {
        if (child->objectName() == name) {
            return child;
        }
        if (auto* nested = visualChild(*child, name)) {
            return nested;
        }
    }
    return nullptr;
}

struct RigSurface {
    ghostnote::app::testing::SongToEdit song{"new"};
    ghostnote::app::RigEditor editor;

    RigSurface() {
        editor.setDocument(&song.score);
        REQUIRE(editor.loadBuiltin(QStringLiteral("crunch")));
    }
};

TEST_CASE_METHOD(RigSurface, "Free rig inserts a pedal on a cable and undoes the edit",
                 "[rig][surface]") {
    const auto cables = editor.surfaceCables();
    REQUIRE_FALSE(cables.empty());
    const int count = editor.count();
    CHECK_FALSE(editor.patchCable(-1, QStringLiteral("delay"), 0));
    CHECK_FALSE(editor.patchCable(0, QStringLiteral("unknown"), 0));
    REQUIRE(editor.patchCable(0, QStringLiteral("delay"), 0));
    CHECK(editor.count() == count + 1);
    CHECK(editor.surfaceCables().size() == cables.size() + 1);
    song.score.undo();
    CHECK(editor.surfaceCables() == cables);
}

TEST_CASE_METHOD(RigSurface, "Free rig amp uses real controls and one undo for a circuit",
                 "[rig][surface]") {
    int amp = 0;
    for (int i = 0; i < editor.count(); ++i) {
        const auto row = editor.index(i);
        if (editor.data(row, editor.KindRole).toString() == QStringLiteral("amp")) {
            amp = editor.data(row, editor.EffectIdRole).toInt();
        }
    }
    REQUIRE(amp > 0);
    const auto before = editor.surfaceFace(amp);
    REQUIRE(before.value(QStringLiteral("controls")).toList().size() == 6);
    CHECK_FALSE(editor.setCircuit(amp, -1));
    for (const int which : {0, 1, 3, 4}) {
        REQUIRE(editor.setCircuit(amp, which));
        CHECK(editor.surfaceFace(amp).value(QStringLiteral("circuit")).toInt() == which);
        song.score.undo();
        CHECK(editor.surfaceFace(amp) == before);
    }
    CHECK(editor.surfaceFace(-1).isEmpty());
}

TEST_CASE_METHOD(RigSurface, "Free rig cabinet library changes the selected response and undoes it",
                 "[rig][surface]") {
    const auto choices = editor.cabinets();
    REQUIRE(choices.size() > 1);
    const int block = editor.surfaceTarget(QStringLiteral("cabinet"));
    REQUIRE(block > 0);
    const auto before = editor.surfaceFace(block);
    const auto first = choices.first().toMap().value(QStringLiteral("title"));
    const int index = before.value(QStringLiteral("file")) == first ? 1 : 0;
    REQUIRE(editor.chooseCabinet(index));
    CHECK(editor.surfaceFace(block).value(QStringLiteral("file")) ==
          choices[index].toMap().value(QStringLiteral("title")));
    song.score.undo();
    CHECK(editor.surfaceFace(block) == before);
}

TEST_CASE_METHOD(RigSurface, "Free rig DI restores the picked snapshot without editing the song",
                 "[rig][surface]") {
    AudioController audio;
    audio.setDocument(&song.score);
    editor.setAudio(&audio);
    const auto history = song.score.undoName();
    editor.pickSnapshot(1);
    REQUIRE(audio.auditioning());
    editor.setDirect(true);
    REQUIRE(audio.auditionAsked());
    CHECK(audio.auditionAsked()->rig.blocks.empty());
    CHECK_FALSE(audio.auditionAsked()->snapshot);
    editor.setDirect(false);
    REQUIRE(audio.auditionAsked());
    CHECK_FALSE(audio.auditionAsked()->rig.blocks.empty());
    CHECK(audio.auditionAsked()->snapshot == 1);
    CHECK(song.score.undoName() == history);
    editor.setAudio(nullptr);
}

TEST_CASE_METHOD(RigSurface, "Free rig restores its view and exposes named icon controls",
                 "[rig][surface]") {
    editor.setView(QStringLiteral("free:0"));
    REQUIRE(editor.freeView());
    CHECK_FALSE(editor.board());
    CHECK(editor.view() == QStringLiteral("free:0"));

    REQUIRE(editor.add(QStringLiteral("compressor"), 1));
    REQUIRE(editor.add(QStringLiteral("overdrive"), 1));
    REQUIRE(editor.add(QStringLiteral("delay"), 4));
    QStringList warnings;
    QQmlEngine engine;
    QObject::connect(&engine, &QQmlEngine::warnings, &engine,
                     [&](const QList<QQmlError>& messages) {
                         for (const auto& warning : messages) {
                             if (warning.url().fileName().startsWith(QStringLiteral("Rig"))) {
                                 warnings.push_back(warning.toString());
                             }
                         }
                     });
    QQuickWindow window;
    window.resize(1440, 610);
    QQmlComponent component(&engine);
    component.loadFromModule("Ghostnote.App", "RigPane");
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());
    std::unique_ptr<QObject> pane(component.createWithInitialProperties(
        {{QStringLiteral("editor"), QVariant::fromValue(&editor)},
         {QStringLiteral("width"), 1440},
         {QStringLiteral("height"), 610}}));
    REQUIRE(pane);
    auto* item = qobject_cast<QQuickItem*>(pane.get());
    REQUIRE(item);
    item->setParentItem(window.contentItem());
    window.show();
    QCoreApplication::processEvents();
    auto* catalog = item->findChild<QQuickItem*>(QStringLiteral("rigCatalog"));
    REQUIRE(catalog);
    REQUIRE(QMetaObject::invokeMethod(catalog, "clicked"));
    QCoreApplication::processEvents();
    auto* gallery = item->findChild<QObject*>(QStringLiteral("rigLibrary"));
    REQUIRE(gallery);
    for (int page = 1; page <= 3; ++page) {
        REQUIRE(gallery->setProperty("page", page));
        QCoreApplication::processEvents();
    }
    REQUIRE(QMetaObject::invokeMethod(gallery, "close"));
    for (const auto* name : {"rigCatalog", "rigArrange", "rigRestore", "rigGrid", "rigFreeButton",
                             "rigQuickButton", "rigBoardButton"}) {
        CAPTURE(name);
        const auto* button = item->findChild<QQuickItem*>(QString::fromLatin1(name));
        REQUIRE(button);
        CHECK(button->property("text").toString().isEmpty());
        CHECK_FALSE(button->property("tip").toString().isEmpty());
        CHECK_FALSE(button->property("path").toString().isEmpty());
    }
    auto* surface = item->findChild<QQuickItem*>(QStringLiteral("rigSurface"));
    REQUIRE(surface);
    CHECK(surface->property("zoom").toDouble() > 0);
    const int amp = editor.surfaceTarget(QStringLiteral("amp"));
    auto* head = visualChild(*surface, QStringLiteral("rigDevice%1").arg(amp));
    REQUIRE(head);
    CHECK(head->width() == 704.0);
    CHECK(head->height() == 191.0);
    const auto origin = head->position();
    const auto history = song.score.undoName();
    REQUIRE(QMetaObject::invokeMethod(surface, "nudge", Q_ARG(int, amp), Q_ARG(double, 24.0),
                                      Q_ARG(double, 0.0)));
    CHECK(head->x() == origin.x() + 24.0);
    CHECK(song.score.undoName() == history);
    REQUIRE(QMetaObject::invokeMethod(head, "toggle"));
    CHECK(editor.currentBypassed());
    song.score.undo();
    CHECK_FALSE(editor.currentBypassed());
    surface->setProperty("grid", false);
    surface->setProperty("zoom", 1.8);
    REQUIRE(QMetaObject::invokeMethod(surface, "arrange"));
    CHECK(surface->property("zoom").toDouble() == 1.8);
    REQUIRE(QMetaObject::invokeMethod(surface, "restore"));
    CHECK(surface->property("grid").toBool());
    CHECK(surface->property("zoom").toDouble() < 1.8);
    CHECK(head->position() == origin);
    editor.setOpenId(amp);
    editor.setCurrent(editor.open());
    window.resize(966, 370);
    item->setSize(window.size());
    for (bool board : {true, false}) {
        editor.setBoard(board);
        CHECK_FALSE(editor.freeView());
        QCoreApplication::processEvents();
        const auto* device = visualChild(*item, board ? QStringLiteral("rigBoardPortrait")
                                                      : QStringLiteral("rigQuickFace"));
        REQUIRE(device);
        CHECK(device->isVisible());
        CHECK(device->width() > 0);
        if (board) {
            const auto* cables = visualChild(*item, QStringLiteral("rigCables"));
            REQUIRE(cables);
            const auto paths = cables->property("paths").toList();
            REQUIRE_FALSE(paths.isEmpty());
            CHECK(paths.size() >= editor.surfaceCables().size());
            for (const auto& path : paths) {
                CHECK(path.toMap().value(QStringLiteral("points")).toList().size() >= 2);
            }
            // Shrink only the height. The input stays in its cell but the centre of its
            // socket (and hence the first point of the lead) moves up.
            const auto firstPin = [&] {
                const auto leads = cables->property("paths").toList();
                REQUIRE_FALSE(leads.empty());
                const auto points = leads.front().toMap().value(QStringLiteral("points")).toList();
                REQUIRE_FALSE(points.empty());
                return points.front().toPointF();
            };
            const auto before = firstPin();
            item->setHeight(270);
            QCoreApplication::processEvents();
            CHECK(firstPin().y() < before.y());
            item->setHeight(370);
            QCoreApplication::processEvents();
            CHECK(firstPin() == before);
        }
        auto* panel = visualChild(*item, QStringLiteral("rigInspector"));
        REQUIRE(panel);
        CHECK(panel->isVisible());
        CHECK(panel->y() > 0);
        CHECK(panel->y() + panel->height() <= item->height());
        CHECK_FALSE(visualChild(*item, QStringLiteral("effectCard")));
        CHECK_FALSE(visualChild(*item, QStringLiteral("rigBoardCostText")));
        const auto click = [&](const char* name) {
            CAPTURE(name);
            auto* control = visualChild(*panel, QString::fromLatin1(name));
            REQUIRE(control);
            REQUIRE(control->isVisible());
            REQUIRE(QMetaObject::invokeMethod(control, "clicked"));
            QCoreApplication::processEvents();
        };
        auto* full = visualChild(*panel, QStringLiteral("rigInspectorHead"));
        REQUIRE(full);
        CHECK(full->width() == 704.0);
        CHECK(full->height() == 191.0);
        const auto body = full->mapRectToItem(panel, full->boundingRect());
        CHECK(panel->boundingRect().contains(body));
        const auto skin = full->property("skin").toString();
        CHECK_FALSE(skin.isEmpty());
        click("rigNextAmp");
        CHECK(full->property("skin").toString() != skin);
        song.score.undo();
        CHECK(full->property("skin").toString() == skin);
        click("rigPresentation");
        CHECK(panel->property("sliders").toBool());
        CHECK_FALSE(visualChild(*panel, QStringLiteral("rigInspectorHead")));
        click("rigPresentation");
        click("rigFold");
        CHECK(panel->property("closed").toBool());
        click("rigFold");
        CHECK_FALSE(panel->property("closed").toBool());
    }
    QCoreApplication::processEvents();
    INFO(warnings.join(QLatin1Char('\n')).toStdString());
    CHECK(warnings.empty());
}

} // namespace
