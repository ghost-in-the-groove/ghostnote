// SPDX-License-Identifier: AGPL-3.0-or-later
// The MIDI pedal's dialog lists the macros of the rig at the caret (ADR-0441):
// each with the controller learned by moving the pedal, a range that inverts,
// the macro's value as a bar, and why a movement does nothing; it loads and
// answers without a QML warning.
#include <ghostnote/audio/pedal.hpp>
#include <ghostnote/core/builtin_rigs.hpp>
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/song.hpp>

#include "pedal_controller.hpp"
#include "score_document.hpp"
#include "songs_to_edit.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QObject>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlExtensionPlugin>
#include <QQuickItem>
#include <QQuickWindow>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QVariant>
#include <QVariantList>
#include <QVariantMap>
#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <utility>

Q_IMPORT_QML_PLUGIN(Ghostnote_AppPlugin)

namespace {

using ghostnote::app::testing::SongToEdit;
namespace core = ghostnote::core;

QStringList& heardWarnings() {
    static QStringList warnings;
    return warnings;
}

QtMessageHandler& previousHandler() {
    static QtMessageHandler handler = nullptr;
    return handler;
}

void collectWarnings(QtMsgType type, const QMessageLogContext& context, const QString& message) {
    // What the headless runner says of its own fonts, theme and animations.
    const bool runnerEnvWarning =
        message.startsWith(QStringLiteral("QFontDatabase: Cannot find font directory")) ||
        message.startsWith(QStringLiteral("Populating font family aliases took")) ||
        message.startsWith(QStringLiteral("OpenThemeData() failed")) ||
        message.startsWith(QStringLiteral("QUnifiedTimer::stopAnimationDriver")) ||
        ((message.contains(QStringLiteral("Scroll.qml")) ||
          message.contains(QStringLiteral("Picker.qml"))) &&
         message.contains(QStringLiteral("does not support customization")));
    if (!runnerEnvWarning &&
        (type == QtWarningMsg || type == QtCriticalMsg || type == QtFatalMsg)) {
        heardWarnings().append(message);
    }
    if (previousHandler() != nullptr) {
        previousHandler()(type, context, message);
    }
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

QQuickItem* visualChild(QQuickItem* parent, const QString& objectName) {
    if (parent == nullptr) {
        return nullptr;
    }
    for (QQuickItem* child : parent->childItems()) {
        if (child->objectName() == objectName) {
            return child;
        }
        if (QQuickItem* nested = visualChild(child, objectName)) {
            return nested;
        }
    }
    return nullptr;
}

void move(PedalController& pedal, const char* text) {
    const auto message = ghostnote::audio::MidiMessage::parse(text);
    REQUIRE(message.has_value());
    pedal.receive(*message);
}

} // namespace

TEST_CASE("Pedal dialog: the macros of the rig at the caret, learned, ranged and shown",
          "[app][pedal][rig]") {
    heardWarnings().clear();
    previousHandler() = qInstallMessageHandler(collectWarnings);
    struct HandlerGuard {
        ~HandlerGuard() { qInstallMessageHandler(previousHandler()); }
    } guard;

    SongToEdit song("new");
    PedalController pedal;
    pedal.setDocument(&song.score);

    QQmlEngine engine;
    QQmlComponent component(&engine);
    component.setData(R"(
        import QtQuick
        import QtQuick.Controls
        import Ghostnote.App

        ApplicationWindow {
            id: win
            width: 900
            height: 760
            visible: true

            required property PedalController pedal

            PedalDialog {
                id: dialog
                objectName: "pedalDialog"
                parent: win.contentItem
                anchors.centerIn: parent
                modal: true
                pedal: win.pedal
            }
            Component.onCompleted: dialog.open()
        }
    )",
                      QUrl());
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());
    std::unique_ptr<QObject> root(component.createWithInitialProperties(
        {{QStringLiteral("pedal"), QVariant::fromValue(&pedal)}}));
    auto* window = qobject_cast<QQuickWindow*>(root.get());
    REQUIRE(window != nullptr);
    auto* dialog = window->findChild<QObject*>(QStringLiteral("pedalDialog"));
    REQUIRE(dialog != nullptr);
    REQUIRE(settle([&] { return dialog->property("opened").toBool(); }));

    // A track with no rig: no macro to list, and the dialog says why.
    auto* problem = window->findChild<QQuickItem*>(QStringLiteral("pedalMacroProblem"));
    REQUIRE(problem != nullptr);
    CHECK(problem->isVisible());
    CHECK_FALSE(problem->property("text").toString().isEmpty());
    auto* list = window->findChild<QQuickItem*>(QStringLiteral("pedalMacroList"));
    REQUIRE(list != nullptr);
    CHECK_FALSE(list->isVisible());

    // The rig that comes with the program has four macros: a line each.
    const auto found = core::findBuiltinRig("crunch");
    REQUIRE(found.has_value());
    auto load = core::loadRig(*song.score.editedSong(), 0, core::builtinRigs()[*found].rig);
    REQUIRE(load != nullptr);
    REQUIRE(song.score.executeEdit(std::move(load)));
    REQUIRE(settle([&] { return list->isVisible() && pedal.macros().size() == 4; }));
    CHECK_FALSE(problem->isVisible());
    QQuickItem* learn = nullptr;
    REQUIRE(settle([&] {
        learn = visualChild(list, QStringLiteral("pedalLearnMacro-1"));
        return learn != nullptr;
    }));
    CHECK(visualChild(list, QStringLiteral("pedalLearnMacro-3")) != nullptr);

    // In a low window the list gives way, and stays over the buttons with its
    // last line in reach.
    window->setHeight(560);
    auto* footer = dialog->property("footer").value<QQuickItem*>();
    REQUIRE(footer != nullptr);
    const auto bottomOf = [](const QQuickItem* item) {
        return item->mapToScene(QPointF(0, item->height())).y();
    };
    CHECK(settle([&] {
        return bottomOf(footer) <= 560.0 &&
               bottomOf(list) <= footer->mapToScene(QPointF(0, 0)).y() && list->height() >= 80.0;
    }));
    CHECK(bottomOf(list) <= footer->mapToScene(QPointF(0, 0)).y());
    window->setHeight(760);
    CHECK(settle([&] { return list->height() == 250.0; }));
    // Learning needs an input to listen to, as the actions do.
    CHECK_FALSE(learn->property("enabled").toBool());

    // Learned from a movement (the input is not needed to read a message).
    pedal.learnMacro(1);
    REQUIRE(settle([&] { return !pedal.learning().isEmpty(); }));
    move(pedal, "B0 4A 20");
    REQUIRE(settle([&] { return pedal.learning().isEmpty(); }));
    auto* clear = visualChild(list, QStringLiteral("pedalClearMacro-1"));
    auto* invert = visualChild(list, QStringLiteral("pedalMacroInvert-1"));
    auto* heel = visualChild(list, QStringLiteral("pedalMacroHeel-1"));
    auto* toe = visualChild(list, QStringLiteral("pedalMacroToe-1"));
    auto* bar = visualChild(list, QStringLiteral("pedalMacroValue-1"));
    REQUIRE(clear != nullptr);
    REQUIRE(invert != nullptr);
    REQUIRE(heel != nullptr);
    REQUIRE(toe != nullptr);
    REQUIRE(bar != nullptr);
    CHECK(clear->property("enabled").toBool());
    CHECK(heel->property("value").toInt() == 0);
    CHECK(toe->property("value").toInt() == 100);
    CHECK_FALSE(invert->property("on").toBool());
    // A slot with no controller has its range out of reach.
    auto* other = visualChild(list, QStringLiteral("pedalMacroHeel-2"));
    REQUIRE(other != nullptr);
    CHECK_FALSE(other->parentItem()->isEnabled());

    // Invert swaps the ends, and the steppers and the chip follow.
    REQUIRE(QMetaObject::invokeMethod(invert, "clicked"));
    CHECK(pedal.macroHeel(1) == 100);
    CHECK(pedal.macroToe(1) == 0);
    REQUIRE(settle([&] { return invert->property("on").toBool(); }));
    CHECK(heel->property("value").toInt() == 100);
    CHECK(toe->property("value").toInt() == 0);

    // The bar follows the pedal: the macro's value, inverted here.
    move(pedal, "B0 4A 00");
    CHECK(pedal.macroValues().at(1).toDouble() > 0.99);
    CHECK(bar->isVisible());
    CHECK(pedal.holds(1));

    // Cleared, the line stays for the rig's macro and loses the controller.
    REQUIRE(QMetaObject::invokeMethod(clear, "clicked"));
    CHECK_FALSE(pedal.holds(1));
    CHECK(pedal.macroHeel(1) == 0);
    REQUIRE(settle([&] {
        clear = visualChild(list, QStringLiteral("pedalClearMacro-1"));
        return clear != nullptr && !clear->property("enabled").toBool();
    }));

    // An audition says it moves nothing.
    pedal.learnMacro(2);
    move(pedal, "B0 4B 10");
    pedal.setAuditioning(true);
    REQUIRE(settle([&] { return problem->isVisible(); }));
    CHECK_FALSE(problem->property("text").toString().isEmpty());
    pedal.setAuditioning(false);
    REQUIRE(settle([&] { return !problem->isVisible(); }));

    REQUIRE(QMetaObject::invokeMethod(dialog, "close"));
    REQUIRE(settle([&] { return !dialog->property("visible").toBool(); }));
    INFO(heardWarnings().join(QStringLiteral("\n")).toStdString());
    CHECK(heardWarnings().isEmpty());
}
