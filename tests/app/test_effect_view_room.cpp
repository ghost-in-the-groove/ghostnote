// SPDX-License-Identifier: AGPL-3.0-or-later
// An effect's view in a short panel: its graph takes no more than the room
// under the header, and the knobs are reached by scrolling.
#include "effect_chain_editor.hpp"
#include "score_document.hpp"
#include "songs_to_edit.hpp"
#include <QList>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QString>
#include <QVariant>
#include <catch2/catch_test_macros.hpp>

#include <memory>

namespace {

using ghostnote::app::EffectChainEditor;
using ghostnote::app::testing::SongToEdit;

QQuickItem* shownItem(QQuickItem* item, const QString& name) {
    if (item->objectName() == name) {
        return item;
    }
    const QList<QQuickItem*> children = item->childItems();
    for (QQuickItem* child : children) {
        if (QQuickItem* found = shownItem(child, name)) {
            return found;
        }
    }
    return nullptr;
}

} // namespace

TEST_CASE("app.effect view: a short view keeps the graph in its room and scrolls to the knobs",
          "[app][effects]") {
    SongToEdit song("new");
    EffectChainEditor chain;
    chain.setDocument(&song.score);
    REQUIRE(chain.add(QStringLiteral("reverb")));
    chain.setOpenId(chain.currentId());

    QQmlEngine engine;
    QQuickWindow window;
    QQmlComponent component(&engine);
    component.loadFromModule("Ghostnote.App", "EffectView");
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());
    const std::unique_ptr<QObject> made(component.createWithInitialProperties(
        {{QStringLiteral("editor"), QVariant::fromValue(&chain)},
         {QStringLiteral("width"), 560.0},
         {QStringLiteral("height"), 170.0}}));
    auto* view = qobject_cast<QQuickItem*>(made.get());
    REQUIRE(view != nullptr);
    view->setParentItem(window.contentItem());

    QQuickItem* header = shownItem(view, QStringLiteral("effectViewHeader"));
    QQuickItem* graph = shownItem(view, QStringLiteral("reverbView"));
    QQuickItem* body = shownItem(view, QStringLiteral("effectViewBody"));
    REQUIRE(header != nullptr);
    REQUIRE(graph != nullptr);
    REQUIRE(body != nullptr);

    CHECK(graph->height() <= view->height() - header->height());
    CHECK(body->height() > 0.0);
    CHECK(body->property("contentHeight").toDouble() > body->height());

    // With room, the graph stands over what scrolls.
    view->setHeight(520.0);
    CHECK(body->y() >= header->height() + graph->height());
}
