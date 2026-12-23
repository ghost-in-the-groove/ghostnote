// SPDX-License-Identifier: AGPL-3.0-or-later
// The numbers beside an effect's graph follow its scale: they are made again
// when the curve grows past them, and when it shrinks back. Loaded from the
// compiled module, as the window runs it.
#include <ghostnote/core/mix_effects.hpp>

#include "effect_chain_editor.hpp"
#include "score_document.hpp"
#include "songs_to_edit.hpp"
#include <QList>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <catch2/catch_test_macros.hpp>

#include <memory>

namespace {

using ghostnote::app::EffectChainEditor;
using ghostnote::app::testing::SongToEdit;
using ghostnote::core::EffectKind;

void collectTexts(const QQuickItem* item, QStringList& texts) {
    if (const QVariant text = item->property("text"); text.isValid()) {
        texts.append(text.toString());
    }
    const QList<QQuickItem*> children = item->childItems();
    for (const QQuickItem* child : children) {
        collectTexts(child, texts);
    }
}

} // namespace

TEST_CASE("app.effect scales: the compressor's numbers follow its graph's scale",
          "[app][effects]") {
    SongToEdit song("new");
    EffectChainEditor chain;
    chain.setDocument(&song.score);
    REQUIRE(chain.add(QStringLiteral("compressor")));
    chain.setOpenId(chain.currentId());
    const auto makeup = static_cast<int>(
        ghostnote::core::parameterIndex(EffectKind::Compressor, "makeup").value_or(0));

    QQmlEngine engine;
    QQuickWindow window;
    QQmlComponent component(&engine);
    component.loadFromModule("Ghostnote.App", "CompressorView");
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());
    const std::unique_ptr<QObject> made(component.createWithInitialProperties(
        {{QStringLiteral("editor"), QVariant::fromValue(&chain)},
         {QStringLiteral("width"), 640.0},
         {QStringLiteral("height"), 260.0}}));
    auto* view = qobject_cast<QQuickItem*>(made.get());
    REQUIRE(view != nullptr);
    view->setParentItem(window.contentItem());

    const auto texts = [view] {
        QStringList found;
        collectTexts(view, found);
        return found;
    };
    CHECK_FALSE(texts().contains(QStringLiteral("+12")));
    chain.commit(makeup, 24.0);
    CHECK(texts().contains(QStringLiteral("+12")));
    chain.commit(makeup, 0.0);
    CHECK_FALSE(texts().contains(QStringLiteral("+12")));
}
