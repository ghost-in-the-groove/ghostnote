// SPDX-License-Identifier: AGPL-3.0-or-later
// The presets popup asks before a preset's file is deleted or written over.
#include <ghostnote/core/mix_effects.hpp>

#include "effect_chain_editor.hpp"
#include "effect_preset_store.hpp"
#include "score_document.hpp"
#include "songs_to_edit.hpp"
#include <QCoreApplication>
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
