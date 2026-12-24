// SPDX-License-Identifier: AGPL-3.0-or-later
// The presets popup asks before a preset's file is deleted or written over.
#include <ghostnote/core/mix_effects.hpp>

#include "effect_chain_editor.hpp"
#include "effect_preset_store.hpp"
#include "score_document.hpp"
#include "songs_to_edit.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QMetaObject>
#include <QObject>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QString>
#include <QTemporaryDir>
#include <QVariant>
#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <memory>

using ghostnote::app::EffectChainEditor;
using ghostnote::app::EffectPresetStore;
using ghostnote::app::testing::SongToEdit;

namespace {

template <typename Done>
bool settle(Done done, int timeoutMs = 15000) {
    QElapsedTimer clock;
    clock.start();
    while (!done() && clock.elapsed() < timeoutMs) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    return done();
}

} // namespace

TEST_CASE("effect presets: the popup asks before a file is deleted or written over",
          "[app][effects][presets]") {
    const QTemporaryDir folder;
    EffectPresetStore store{std::filesystem::path(folder.path().toStdString())};
    SongToEdit song{"new"};
    EffectChainEditor chain;
    chain.setPresetStore(&store);
    chain.setDocument(&song.score);
    REQUIRE(chain.add(QStringLiteral("compressor")));
    chain.setOpenId(chain.currentId());
    REQUIRE(chain.savePresetAs(QStringLiteral("Mio"), {}));
    const auto file = store.folder() / "Mio.ghostpreset";

    QQmlEngine engine;
    QQuickWindow window;
    window.resize(600, 700);
    QQmlComponent component(&engine);
    component.loadFromModule("Ghostnote.App", "EffectPresetPopup");
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());
    const std::unique_ptr<QObject> popup(component.createWithInitialProperties(
        {{QStringLiteral("parent"), QVariant::fromValue(window.contentItem())},
         {QStringLiteral("editor"), QVariant::fromValue(static_cast<QObject*>(&chain))}}));
    REQUIRE(popup != nullptr);
    window.show();
    REQUIRE(QMetaObject::invokeMethod(popup.get(), "open"));
    QCoreApplication::processEvents();
    REQUIRE(QMetaObject::invokeMethod(popup.get(), "refresh"));
    // The list's rows: Ghostnote's first, the player's last.
    const int last =
        static_cast<int>(store.effectPresets(ghostnote::core::EffectKind::Compressor, {}).size()) -
        1;
    REQUIRE(last >= 0);

    REQUIRE(QMetaObject::invokeMethod(popup.get(), "remove", Q_ARG(int, last)));
    auto* dialog = popup->findChild<QObject*>(QStringLiteral("presetAskDialog"));
    REQUIRE(dialog != nullptr);
    CHECK(std::filesystem::exists(file));
    REQUIRE(QMetaObject::invokeMethod(dialog, "reject"));
    QCoreApplication::processEvents();
    CHECK(std::filesystem::exists(file));

    REQUIRE(QMetaObject::invokeMethod(popup.get(), "remove", Q_ARG(int, last)));
    REQUIRE(QMetaObject::invokeMethod(dialog, "accept"));
    QCoreApplication::processEvents();
    CHECK_FALSE(std::filesystem::exists(file));
}

TEST_CASE("effect presets: the keyboard stays in the popup once a preset is saved or deleted",
          "[app][effects][presets][keyboard]") {
    const QTemporaryDir folder;
    EffectPresetStore store{std::filesystem::path(folder.path().toStdString())};
    SongToEdit song{"new"};
    EffectChainEditor chain;
    chain.setPresetStore(&store);
    chain.setDocument(&song.score);
    REQUIRE(chain.add(QStringLiteral("compressor")));
    chain.setOpenId(chain.currentId());

    QQmlEngine engine;
    QQuickWindow window;
    window.resize(600, 700);
    QQmlComponent component(&engine);
    component.loadFromModule("Ghostnote.App", "EffectPresetPopup");
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());
    const std::unique_ptr<QObject> popup(component.createWithInitialProperties(
        {{QStringLiteral("parent"), QVariant::fromValue(window.contentItem())},
         {QStringLiteral("editor"), QVariant::fromValue(static_cast<QObject*>(&chain))}}));
    REQUIRE(popup != nullptr);
    window.show();
    window.requestActivate();
    REQUIRE(settle([&window] { return QGuiApplication::focusWindow() == &window; }));
    REQUIRE(QMetaObject::invokeMethod(popup.get(), "open"));
    const auto child = [&popup](const char* name) {
        auto* found = popup->findChild<QObject*>(QString::fromLatin1(name));
        REQUIRE(found != nullptr);
        return found;
    };
    const QObject* search = child("presetSearch");
    const auto searching = [search] {
        return search->property("activeFocus").toBool();
    };
    REQUIRE(settle([&] { return popup->property("opened").toBool() && searching(); }));

    REQUIRE(QMetaObject::invokeMethod(child("presetSaveAs"), "click"));
    QObject* name = child("presetName");
    CHECK(settle([name] { return name->property("activeFocus").toBool(); }));
    REQUIRE(name->setProperty("text", QStringLiteral("Mio")));
    REQUIRE(QMetaObject::invokeMethod(child("presetSaveConfirm"), "click"));
    CHECK(std::filesystem::exists(store.folder() / "Mio.ghostpreset"));
    CHECK(settle(searching));

    const int last =
        static_cast<int>(store.effectPresets(ghostnote::core::EffectKind::Compressor, {}).size()) -
        1;
    REQUIRE(QMetaObject::invokeMethod(popup.get(), "remove", Q_ARG(int, last)));
    QObject* dialog = child("presetAskDialog");
    REQUIRE(settle([dialog] { return dialog->property("opened").toBool(); }));
    REQUIRE(QMetaObject::invokeMethod(dialog, "accept"));
    CHECK(settle([dialog] { return !dialog->property("visible").toBool(); }));
    CHECK_FALSE(std::filesystem::exists(store.folder() / "Mio.ghostpreset"));
    CHECK(settle(searching));
}
