// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/builtin_captures.hpp>

#include "../app/songs_to_edit.hpp"
#include "rig_editor.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QPointF>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QString>
#include <QVariantMap>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace core = ghostnote::core;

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

template <typename Done>
bool settle(Done done) {
    QElapsedTimer clock;
    clock.start();
    while (!done() && clock.elapsed() < 15000) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    return done();
}

// Whether something under `parent` shows `text`.
bool shows(const QQuickItem& parent, const QString& text) {
    return std::ranges::any_of(parent.childItems(), [&](const QQuickItem* child) {
        return (child->isVisible() && child->property("text").toString() == text) ||
               shows(*child, text);
    });
}

// The chip of the snapshot shown, under `parent`.
const QQuickItem* shownChip(const QQuickItem& parent) {
    for (const auto* child : parent.childItems()) {
        if (child->objectName() == QStringLiteral("snapshotChip") &&
            child->property("on").toBool()) {
            return child;
        }
        if (const auto* nested = shownChip(*child)) {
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

TEST_CASE_METHOD(RigSurface, "Free rig amp stays the circuit chosen while its knobs turn",
                 "[rig][surface]") {
    const int amp = editor.surfaceTarget(QStringLiteral("amp"));
    const auto circuit = [&] {
        return editor.surfaceFace(amp).value(QStringLiteral("circuit")).toInt();
    };
    const auto middle = static_cast<int>(ghostnote::core::AmpParameter::kMiddle);
    if (GENERATE(false, true)) {
        editor.pickSnapshot(song.score.song()->track(0).rigs().front().snapshots.front().slot);
    }
    REQUIRE(circuit() == 2); // Crunch comes with Roar
    editor.setOpenId(amp);
    editor.commit(middle, 31.0);
    CHECK(circuit() == 2);

    // B is another amp: each side comes back as its own.
    editor.switchAB();
    REQUIRE(editor.setCircuit(amp, 1));
    editor.commit(middle, 60.0);
    CHECK(circuit() == 1);
    editor.switchAB();
    CHECK(circuit() == 2);
    editor.switchAB();
    CHECK(circuit() == 1);
    song.score.undo();
    song.score.undo();
    song.score.undo();
    CHECK(circuit() == 1);
    song.score.undo();
    CHECK(circuit() == 2);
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

TEST_CASE_METHOD(RigSurface, "The capture library plays an amplifier and a pedal side by side",
                 "[rig][surface]") {
    const auto captures = core::builtinCaptures();
    REQUIRE(editor.captures().size() == static_cast<qsizetype>(captures.size()));
    const auto indexOf = [&](std::string_view name) {
        return static_cast<int>(std::ranges::find(captures, name, &core::BuiltinCapture::name) -
                                captures.begin());
    };
    const auto names = [&] {
        std::vector<std::string> list;
        for (const core::RigBlock& block :
             song.score.editedSong()->track(0).rigs().front().blocks) {
            if (block.effect.kind == core::EffectKind::Capture) {
                list.emplace_back(core::builtinNameOf(*block.files.front()));
            }
        }
        return list;
    };
    // Without the files beside the app nothing changes, and it says so.
    core::setBuiltinCaptureFolder({});
    CHECK_FALSE(editor.chooseCapture(indexOf("british-lead")));
    CHECK(names().empty());
    core::setBuiltinCaptureFolder(GHOSTNOTE_CAPTURE_DIR);
    // It takes the amplifier's place, in one step: not two one after another.
    const int amp = editor.surfaceTarget(QStringLiteral("amp"));
    REQUIRE(amp != 0);
    const int blocks = editor.count();
    REQUIRE(editor.chooseCapture(indexOf("british-lead")));
    CHECK(names() == std::vector<std::string>{"british-lead"});
    CHECK(editor.surfaceTarget(QStringLiteral("capture")) == amp);
    CHECK(editor.currentId() == amp);
    CHECK(editor.count() == blocks);
    song.score.undo();
    CHECK(names().empty());
    CHECK(editor.surfaceTarget(QStringLiteral("amp")) == amp);
    // A circuit takes the capture's place in turn.
    REQUIRE(editor.chooseCapture(indexOf("british-lead")));
    CHECK(editor.ampForCircuit() == amp);
    CHECK(names().empty());
    CHECK(editor.count() == blocks);
    song.score.undo();
    const auto face = editor.surfaceFace(editor.surfaceTarget(QStringLiteral("capture")));
    CHECK(face.value(QStringLiteral("file")) == QStringLiteral("British Lead"));
    CHECK_FALSE(face.value(QStringLiteral("about")).toString().isEmpty());
    CHECK_FALSE(face.value(QStringLiteral("pedal")).toBool());
    // A pedal goes in front of the amplifier; each is changed for one of its sort.
    REQUIRE(editor.chooseCapture(indexOf("pedal-vintage-fuzz")));
    CHECK(names() == std::vector<std::string>{"pedal-vintage-fuzz", "british-lead"});
    REQUIRE(editor.chooseCapture(indexOf("chorus-combo")));
    REQUIRE(editor.chooseCapture(indexOf("pedal-clear-drive")));
    CHECK(names() == std::vector<std::string>{"pedal-clear-drive", "chorus-combo"});
    song.score.undo();
    CHECK(names() == std::vector<std::string>{"pedal-vintage-fuzz", "chorus-combo"});
    CHECK_FALSE(editor.chooseCapture(static_cast<int>(captures.size())));
    core::setBuiltinCaptureFolder({});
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

TEST_CASE_METHOD(RigSurface, "Every view of the rig names the captures that come with the app",
                 "[rig][surface]") {
    core::setBuiltinCaptureFolder(GHOSTNOTE_CAPTURE_DIR);
    const auto choose = [&](std::string_view name) {
        const auto captures = core::builtinCaptures();
        REQUIRE(editor.chooseCapture(static_cast<int>(
            std::ranges::find(captures, name, &core::BuiltinCapture::name) - captures.begin())));
        return editor.currentId();
    };
    const int head = choose("vintage-crunch-1");
    const int pedal = choose("pedal-vintage-fuzz");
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
    for (const auto* view : {"free:0", "quick:0", "board:0"}) {
        CAPTURE(view);
        editor.setView(QString::fromLatin1(view));
        CHECK(settle([&] { return shows(*item, QStringLiteral("Vintage Crunch 1")); }));
        // The pedal's own drawing has its name in capitals.
        CHECK(settle([&] {
            return shows(*item, QStringLiteral("Vintage Fuzz Pedal")) ||
                   shows(*item, QStringLiteral("VINTAGE FUZZ PEDAL"));
        }));
        if (editor.freeView()) {
            const auto* amp = visualChild(*item, QStringLiteral("rigDevice%1").arg(head));
            const auto* box = visualChild(*item, QStringLiteral("rigDevice%1").arg(pedal));
            REQUIRE(amp);
            REQUIRE(box);
            CHECK(amp->width() == 704.0);
            CHECK(box->width() == 138.0);
        }
    }
    INFO(warnings.join(QLatin1Char('\n')).toStdString());
    CHECK(warnings.isEmpty());
    pane.reset();
    core::setBuiltinCaptureFolder({});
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

    // The blocks to add: what is typed finds others, from the first one.
    auto* blocks = item->findChild<QObject*>(QStringLiteral("rigBlocks"));
    REQUIRE(blocks);
    REQUIRE(QMetaObject::invokeMethod(blocks, "open"));
    REQUIRE(settle([&] { return blocks->property("opened").toBool(); }));
    const auto* room = blocks->property("contentItem").value<QQuickItem*>();
    REQUIRE(room);
    QQuickItem* search = nullptr;
    QQuickItem* list = nullptr;
    for (auto* child : room->childItems()) {
        search = child->inherits("QQuickTextInput") || child->inherits("QQuickTextField") ? child
                                                                                          : search;
        list = child->inherits("QQuickListView") ? child : list;
    }
    REQUIRE(search);
    REQUIRE(list);
    const double top = list->property("contentY").toDouble();
    list->setProperty("contentY", 200.0);
    search->setProperty("text", QStringLiteral("e"));
    CHECK(settle([&] { return list->property("contentY").toDouble() == top; }));
    REQUIRE(QMetaObject::invokeMethod(blocks, "close"));
    REQUIRE(settle([&] { return !blocks->property("visible").toBool(); }));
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
        // While it is made it has no size yet: its scale is a number even then.
        const QSizeF size = full->size();
        full->setSize({0, 0});
        CHECK(std::isfinite(full->scale()));
        full->setSize(size);
        CHECK(full->scale() < 1.0);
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

TEST_CASE_METHOD(RigSurface, "Free rig keeps the boxes put by hand while its pane is closed",
                 "[rig][surface]") {
    editor.setView(QStringLiteral("free:0"));
    QQmlEngine engine;
    QQuickWindow window;
    window.resize(1440, 610);
    QQmlComponent component(&engine);
    component.loadFromModule("Ghostnote.App", "RigPane");
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());
    const QString amp =
        QStringLiteral("rigDevice%1").arg(editor.surfaceTarget(QStringLiteral("amp")));
    const auto open = [&] {
        std::unique_ptr<QObject> pane(component.createWithInitialProperties(
            {{QStringLiteral("editor"), QVariant::fromValue(&editor)},
             {QStringLiteral("width"), 1440},
             {QStringLiteral("height"), 610}}));
        auto* item = qobject_cast<QQuickItem*>(pane.get());
        REQUIRE(item);
        item->setParentItem(window.contentItem());
        window.show();
        QCoreApplication::processEvents();
        QCoreApplication::processEvents();
        return pane;
    };

    QPointF moved;
    {
        const auto pane = open();
        auto* surface = pane->findChild<QQuickItem*>(QStringLiteral("rigSurface"));
        REQUIRE(surface);
        auto* head = visualChild(*surface, amp);
        REQUIRE(head);
        const QPointF placed = head->position();
        REQUIRE(QMetaObject::invokeMethod(surface, "nudge",
                                          Q_ARG(int, editor.surfaceTarget(QStringLiteral("amp"))),
                                          Q_ARG(double, 48.0), Q_ARG(double, 24.0)));
        moved = head->position();
        REQUIRE(moved != placed);
    }

    const auto pane = open();
    auto* surface = pane->findChild<QQuickItem*>(QStringLiteral("rigSurface"));
    REQUIRE(surface);
    auto* head = visualChild(*surface, amp);
    REQUIRE(head);
    CHECK(head->position() == moved);
}

TEST_CASE_METHOD(RigSurface, "Free rig puts a new path around its block after a move by hand",
                 "[rig][surface]") {
    editor.setView(QStringLiteral("free:0"));
    QQmlEngine engine;
    QQuickWindow window;
    window.resize(1440, 610);
    QQmlComponent component(&engine);
    component.loadFromModule("Ghostnote.App", "RigPane");
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());
    const std::unique_ptr<QObject> pane(component.createWithInitialProperties(
        {{QStringLiteral("parent"), QVariant::fromValue(window.contentItem())},
         {QStringLiteral("editor"), QVariant::fromValue(&editor)},
         {QStringLiteral("width"), 1440},
         {QStringLiteral("height"), 610}}));
    REQUIRE(pane);
    window.show();
    QCoreApplication::processEvents();
    auto* surface = pane->findChild<QQuickItem*>(QStringLiteral("rigSurface"));
    REQUIRE(surface);
    const auto middle = [&](const QString& kind) {
        const auto* device =
            visualChild(*surface, QStringLiteral("rigDevice%1").arg(editor.surfaceTarget(kind)));
        REQUIRE(device);
        return device->x() + (device->width() / 2);
    };
    const int amp = editor.surfaceTarget(QStringLiteral("amp"));
    REQUIRE(QMetaObject::invokeMethod(surface, "nudge", Q_ARG(int, amp), Q_ARG(double, 48.0),
                                      Q_ARG(double, 24.0)));
    editor.setOpenId(amp);
    editor.setCurrent(editor.open());
    REQUIRE(editor.addPathAroundCurrent());
    QCoreApplication::processEvents();
    CHECK(middle(QStringLiteral("split")) < middle(QStringLiteral("amp")));
    CHECK(middle(QStringLiteral("amp")) < middle(QStringLiteral("mix")));
}

TEST_CASE_METHOD(RigSurface, "Free rig lights the setting in force on the device",
                 "[rig][surface]") {
    editor.setView(QStringLiteral("free:0"));
    QQmlEngine engine;
    QQuickWindow window;
    window.resize(1440, 610);
    QQmlComponent component(&engine);
    component.loadFromModule("Ghostnote.App", "RigPane");
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());
    const std::unique_ptr<QObject> pane(component.createWithInitialProperties(
        {{QStringLiteral("parent"), QVariant::fromValue(window.contentItem())},
         {QStringLiteral("editor"), QVariant::fromValue(&editor)},
         {QStringLiteral("width"), 1440},
         {QStringLiteral("height"), 610}}));
    REQUIRE(pane);
    window.show();
    QCoreApplication::processEvents();
    const int amp = editor.surfaceTarget(QStringLiteral("amp"));
    auto* surface = pane->findChild<QQuickItem*>(QStringLiteral("rigSurface"));
    REQUIRE(surface);
    auto* head = visualChild(*surface, QStringLiteral("rigDevice%1").arg(amp));
    REQUIRE(head);

    editor.setOpenId(amp);
    CHECK_FALSE(head->property("sideB").toBool());
    editor.switchAB();
    CHECK(head->property("sideB").toBool());
    REQUIRE(editor.setCircuit(amp, 3)); // an edit on B
    CHECK(head->property("sideB").toBool());
    editor.switchAB();
    CHECK_FALSE(head->property("sideB").toBool());
    song.score.undo();
    CHECK(head->property("sideB").toBool());
}

TEST_CASE_METHOD(RigSurface, "Free rig takes undo only while it has a move of its own",
                 "[rig][surface]") {
    editor.setView(QStringLiteral("free:0"));
    QQmlEngine engine;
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
    auto* item = qobject_cast<QQuickItem*>(pane.get());
    REQUIRE(item);
    item->setParentItem(window.contentItem());
    window.show();
    QCoreApplication::processEvents();
    QCoreApplication::processEvents();
    auto* surface = item->findChild<QQuickItem*>(QStringLiteral("rigSurface"));
    REQUIRE(surface);
    // Whether the view keeps the undo keys from the window.
    const auto claims = [&] {
        QKeyEvent event(QEvent::ShortcutOverride, Qt::Key_Z, Qt::ControlModifier);
        event.ignore();
        QCoreApplication::sendEvent(surface, &event);
        return event.isAccepted();
    };
    CHECK_FALSE(claims());
    const int amp = editor.surfaceTarget(QStringLiteral("amp"));
    REQUIRE(QMetaObject::invokeMethod(surface, "nudge", Q_ARG(int, amp), Q_ARG(double, 48.0),
                                      Q_ARG(double, 0.0)));
    CHECK(claims());
    // An edit of the rig that moves nothing keeps the move undoable.
    REQUIRE(editor.setCircuit(amp, 0));
    QCoreApplication::processEvents();
    CHECK(claims());
    REQUIRE(QMetaObject::invokeMethod(surface, "history", Q_ARG(bool, true)));
    CHECK_FALSE(claims());
}

TEST_CASE_METHOD(RigSurface, "Free rig gives the keyboard to the block pressed", "[rig][surface]") {
    editor.setView(QStringLiteral("free:0"));
    QQmlEngine engine;
    QQuickWindow window;
    window.resize(1440, 610);
    QQmlComponent component(&engine);
    component.loadFromModule("Ghostnote.App", "RigPane");
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());
    const std::unique_ptr<QObject> pane(component.createWithInitialProperties(
        {{QStringLiteral("parent"), QVariant::fromValue(window.contentItem())},
         {QStringLiteral("editor"), QVariant::fromValue(&editor)},
         {QStringLiteral("width"), 1440},
         {QStringLiteral("height"), 610}}));
    REQUIRE(pane);
    window.show();
    QCoreApplication::processEvents();
    auto* surface = pane->findChild<QQuickItem*>(QStringLiteral("rigSurface"));
    REQUIRE(surface);
    const int amp = editor.surfaceTarget(QStringLiteral("amp"));
    auto* head = visualChild(*surface, QStringLiteral("rigDevice%1").arg(amp));
    REQUIRE(head);
    REQUIRE(QMetaObject::invokeMethod(surface, "beginMove",
                                      Q_ARG(QVariant, QVariant::fromValue(head)),
                                      Q_ARG(QPointF, QPointF(10, 10))));
    REQUIRE(QMetaObject::invokeMethod(surface, "endMove"));
    REQUIRE(window.activeFocusItem() == head);

    const auto press = [&](int key, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
        QKeyEvent event(QEvent::KeyPress, key, modifiers);
        QCoreApplication::sendEvent(&window, &event);
        QCoreApplication::processEvents();
    };
    // As the window asks before it undoes in the song.
    const auto claims = [&] {
        QKeyEvent event(QEvent::ShortcutOverride, Qt::Key_Z, Qt::ControlModifier);
        event.ignore();
        QCoreApplication::sendEvent(window.focusObject(), &event);
        return event.isAccepted();
    };
    const double left = head->x();
    CHECK_FALSE(claims());
    press(Qt::Key_Right);
    CHECK(head->x() > left);
    CHECK(claims());
    press(Qt::Key_Z, Qt::ControlModifier);
    CHECK(head->x() == left);
    CHECK_FALSE(claims());

    const int count = editor.count();
    press(Qt::Key_Delete);
    CHECK(editor.count() == count - 1);
}

TEST_CASE_METHOD(RigSurface, "A rig file's card puts its fields one under another",
                 "[rig][surface]") {
    QQmlEngine engine;
    QQuickWindow window;
    window.resize(600, 600);
    QQmlComponent component(&engine);
    component.loadFromModule("Ghostnote.App", "FileCard");
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());
    const QVariantMap file{{QStringLiteral("name"), QStringLiteral("Cabinet")},
                           {QStringLiteral("author"), QStringLiteral("Someone")},
                           {QStringLiteral("licence"), QStringLiteral("CC0")},
                           {QStringLiteral("state"), QStringLiteral("ready")},
                           {QStringLiteral("missing"), false}};
    std::unique_ptr<QObject> card(
        component.createWithInitialProperties({{QStringLiteral("files"), editor.property("files")},
                                               {QStringLiteral("file"), file},
                                               {QStringLiteral("slot"), 0},
                                               {QStringLiteral("width"), 360}}));
    auto* item = qobject_cast<QQuickItem*>(card.get());
    REQUIRE(item);
    item->setParentItem(window.contentItem());
    window.show();
    auto* name = visualChild(*item, QStringLiteral("fileCard_name"));
    auto* author = visualChild(*item, QStringLiteral("fileCard_author"));
    auto* licence = visualChild(*item, QStringLiteral("fileCard_licence"));
    REQUIRE(name);
    REQUIRE(author);
    REQUIRE(licence);
    const auto at = [&](const QQuickItem* field) {
        return field->mapToItem(item, QPointF());
    };
    CHECK(
        settle([&] { return at(licence).y() > at(author).y() && at(author).y() > at(name).y(); }));
    CHECK(at(author).x() == at(name).x());
    CHECK(at(author).x() + author->width() <= item->width());

    // Escape gives back the name the song has, and then is not the field's.
    window.requestActivate();
    REQUIRE(settle([&] { return QGuiApplication::focusWindow() == &window; }));
    name->forceActiveFocus();
    REQUIRE(name->setProperty("text", QStringLiteral("Cabinet X")));
    QKeyEvent first(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QCoreApplication::sendEvent(&window, &first);
    CHECK(name->property("text").toString() == QStringLiteral("Cabinet"));
    CHECK(name->hasActiveFocus());
}

TEST_CASE_METHOD(RigSurface, "The snapshot shown and the store button stay in sight",
                 "[rig][surface]") {
    QQmlEngine engine;
    QQuickWindow window;
    window.resize(600, 200);
    QQmlComponent component(&engine);
    component.loadFromModule("Ghostnote.App", "RigSnapshots");
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());
    std::unique_ptr<QObject> row(component.createWithInitialProperties(
        {{QStringLiteral("editor"), QVariant::fromValue(&editor)},
         {QStringLiteral("width"), 260}}));
    auto* item = qobject_cast<QQuickItem*>(row.get());
    REQUIRE(item);
    item->setParentItem(window.contentItem());
    window.show();
    for (int stored = 0; stored < 16 && editor.property("canStore").toBool(); ++stored) {
        editor.storeSnapshot();
        QCoreApplication::processEvents();
    }
    auto* strip = visualChild(*item, QStringLiteral("snapshotStrip"));
    auto* store = visualChild(*item, QStringLiteral("snapshotStore"));
    REQUIRE(strip);
    REQUIRE(store);
    const auto shownInSight = [&] {
        const auto* shown = shownChip(*strip);
        if (shown == nullptr) {
            return false;
        }
        const double left = shown->mapToItem(strip, QPointF()).x();
        return left >= -0.5 && left + shown->width() <= strip->width() + 0.5;
    };
    CHECK(settle(shownInSight));
    REQUIRE(strip->property("contentWidth").toDouble() > strip->width());
    CHECK(store->mapToItem(item, QPointF()).x() + store->width() <= item->width() + 0.5);
}
