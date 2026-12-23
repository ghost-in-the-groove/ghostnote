// SPDX-License-Identifier: AGPL-3.0-or-later
// Parts of the window laid out narrow: nothing is drawn over its neighbour or
// pushed out of its bar.
#include "effect_chain_editor.hpp"
#include "score_document.hpp"
#include "songs_to_edit.hpp"
#include <QList>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QRectF>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <memory>

namespace {

using ghostnote::app::EffectChainEditor;
using ghostnote::app::testing::SongToEdit;

QList<QQuickItem*> shownItems(QQuickItem* item, const QString& name) {
    QList<QQuickItem*> found;
    if (item->objectName() == name && item->isVisible()) {
        found.push_back(item);
    }
    const QList<QQuickItem*> children = item->childItems();
    for (QQuickItem* child : children) {
        found += shownItems(child, name);
    }
    return found;
}

void polish(QQuickItem* item) {
    item->ensurePolished();
    const QList<QQuickItem*> children = item->childItems();
    for (QQuickItem* child : children) {
        polish(child);
    }
}

// A window that is never shown arranges its rows only when asked to, and a
// row around another is right once the inner one has its size.
void arrange(QQuickItem* item) {
    polish(item);
    polish(item);
}

QRectF within(const QQuickItem* item, const QQuickItem* box) {
    return item->mapRectToItem(box, QRectF(0.0, 0.0, item->width(), item->height()));
}

std::unique_ptr<QQuickItem> made(QQmlEngine& engine, QQuickWindow& window, const char* type,
                                 const QVariantMap& properties) {
    QQmlComponent component(&engine);
    component.loadFromModule("Ghostnote.App", type);
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());
    std::unique_ptr<QObject> object(component.createWithInitialProperties(properties));
    auto* item = qobject_cast<QQuickItem*>(object.get());
    REQUIRE(item != nullptr);
    item->setParentItem(window.contentItem());
    static_cast<void>(object.release());
    return std::unique_ptr<QQuickItem>(item);
}

// What shows of the header's parts stands side by side, all of it inside.
void checkHeader(QQuickItem* header) {
    arrange(header);
    QList<QRectF> taken;
    for (const char* name :
         {"effectViewPower", "effectViewName", "effectViewPreset", "effectViewAB",
          "effectViewCopyAB", "effectViewReset", "effectViewMore", "effectViewClose"}) {
        for (const QQuickItem* item : shownItems(header, QString::fromLatin1(name))) {
            INFO(name);
            const QRectF rect = within(item, header);
            CHECK(rect.left() >= -0.5);
            CHECK(rect.right() <= header->width() + 0.5);
            for (const QRectF& other : taken) {
                CHECK_FALSE(rect.adjusted(0.5, 0.5, -0.5, -0.5).intersects(other));
            }
            taken.push_back(rect);
        }
    }
}

} // namespace

TEST_CASE("app.narrow: a narrow effect header folds its buttons into a menu", "[app][effects]") {
    SongToEdit song("new");
    EffectChainEditor chain;
    chain.setDocument(&song.score);
    REQUIRE(chain.add(QStringLiteral("reverb")));
    chain.setOpenId(chain.currentId());

    QQmlEngine engine;
    QQuickWindow window;
    const auto view = made(engine, window, "EffectView",
                           {{QStringLiteral("editor"), QVariant::fromValue(&chain)},
                            {QStringLiteral("width"), 260.0},
                            {QStringLiteral("height"), 300.0}});
    const auto headers = shownItems(view.get(), QStringLiteral("effectViewHeader"));
    REQUIRE(headers.size() == 1);
    QQuickItem* header = headers.front();

    checkHeader(header);
    CHECK(shownItems(header, QStringLiteral("effectViewMore")).size() == 1);
    const auto names = shownItems(header, QStringLiteral("effectViewName"));
    REQUIRE(names.size() == 1);
    CHECK(names.front()->width() > 20.0);

    for (const double width : {340.0, 420.0, 500.0}) {
        view->setWidth(width);
        checkHeader(header);
    }
    view->setWidth(900.0);
    checkHeader(header);
    CHECK(shownItems(header, QStringLiteral("effectViewMore")).empty());
    CHECK(shownItems(header, QStringLiteral("effectViewReset")).size() == 1);
    CHECK(shownItems(header, QStringLiteral("effectViewCopyAB")).size() == 1);
}

TEST_CASE("app.narrow: the levels across a small compressor curve stand apart", "[app][effects]") {
    SongToEdit song("new");
    EffectChainEditor chain;
    chain.setDocument(&song.score);
    REQUIRE(chain.add(QStringLiteral("compressor")));
    chain.setOpenId(chain.currentId());

    QQmlEngine engine;
    QQuickWindow window;
    const auto view = made(engine, window, "EffectView",
                           {{QStringLiteral("editor"), QVariant::fromValue(&chain)},
                            {QStringLiteral("width"), 300.0},
                            {QStringLiteral("height"), 300.0}});
    for (const double width : {300.0, 900.0}) {
        view->setWidth(width);
        arrange(view.get());
        QList<QQuickItem*> levels = shownItems(view.get(), QStringLiteral("compressorAcross"));
        REQUIRE(levels.size() >= 2);
        std::sort(levels.begin(), levels.end(), [](const QQuickItem* one, const QQuickItem* other) {
            return one->x() < other->x();
        });
        for (qsizetype at = 1; at < levels.size(); ++at) {
            CHECK(levels[at - 1]->x() + levels[at - 1]->width() <= levels[at]->x());
        }
    }
}

TEST_CASE("app.narrow: a picker with no room for its name keeps it inside", "[app]") {
    QQmlEngine engine;
    QQuickWindow window;
    const auto picker =
        made(engine, window, "Picker",
             {{QStringLiteral("model"), QStringList{QStringLiteral("Electric Guitar")}},
              {QStringLiteral("icons"), QStringList{QStringLiteral("M4 4 L20 20")}},
              {QStringLiteral("width"), 40.0},
              {QStringLiteral("height"), 28.0}});
    arrange(picker.get());
    for (const QQuickItem* name : shownItems(picker.get(), QStringLiteral("pickerChosen"))) {
        CHECK(name->width() > 0.0);
        CHECK(within(name, picker.get()).right() <= picker->width());
    }
    picker->setWidth(180.0);
    arrange(picker.get());
    CHECK(shownItems(picker.get(), QStringLiteral("pickerChosen")).size() == 1);
}

TEST_CASE("app.narrow: the status bar cuts the caret's place and keeps the zoom inside", "[app]") {
    SongToEdit song("new");
    QQmlEngine engine;
    QQuickWindow window;
    const auto score = made(engine, window, "ScoreView",
                            {{QStringLiteral("document"), QVariant::fromValue(&song.score)},
                             {QStringLiteral("editor"), QVariant::fromValue(&song.editor)},
                             {QStringLiteral("fit"), QString()},
                             {QStringLiteral("width"), 600.0},
                             {QStringLiteral("height"), 400.0}});
    const auto bar =
        made(engine, window, "StatusBar",
             {{QStringLiteral("document"), QVariant::fromValue(&song.score)},
              {QStringLiteral("editor"), QVariant::fromValue(&song.editor)},
              {QStringLiteral("view"), QVariant::fromValue(static_cast<QObject*>(score.get()))},
              {QStringLiteral("width"), 560.0},
              {QStringLiteral("height"), 30.0}});
    arrange(bar.get());

    const auto zoom = shownItems(bar.get(), QStringLiteral("statusZoom"));
    REQUIRE(zoom.size() == 1);
    CHECK(within(zoom.front(), bar.get()).right() <= bar->width());
    const auto caret = shownItems(bar.get(), QStringLiteral("caretStatus"));
    REQUIRE(caret.size() == 1);
    CHECK(caret.front()->width() < caret.front()->implicitWidth());

    bar->setWidth(1400.0);
    arrange(bar.get());
    CHECK(caret.front()->width() >= caret.front()->implicitWidth() - 1.0);
}
