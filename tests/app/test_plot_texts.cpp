// SPDX-License-Identifier: AGPL-3.0-or-later
// The texts around an effect's displays in a narrow view: the marks of an axis
// that do not fit are left out, and a legend takes another line.
#include <QList>
#include <QMetaObject>
#include <QObject>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QString>
#include <QVariant>
#include <QVariantList>
#include <QVariantMap>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <memory>
#include <vector>

namespace {

std::unique_ptr<QObject> make(QQmlEngine& engine, const char* type, const QVariantMap& given) {
    QQmlComponent component(&engine);
    component.loadFromModule("Ghostnote.App", QString::fromLatin1(type));
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());
    std::unique_ptr<QObject> made(component.createWithInitialProperties(given));
    REQUIRE(made != nullptr);
    return made;
}

// The texts written, from the left.
std::vector<QQuickItem*> textsOf(const QObject& marks) {
    std::vector<QQuickItem*> texts;
    const QList<QQuickItem*> children = qobject_cast<const QQuickItem*>(&marks)->childItems();
    for (QQuickItem* child : children) {
        if (!child->property("text").toString().isEmpty()) {
            texts.push_back(child);
        }
    }
    std::ranges::sort(texts, {}, [](const QQuickItem* text) { return text->x(); });
    return texts;
}

} // namespace

TEST_CASE("effect views: the marks of an axis never touch, and those that do not fit are left out",
          "[app][effects]") {
    QQmlEngine engine;
    QVariantList marks;
    for (int i = 0; i < 8; ++i) {
        marks.push_back(QVariantMap{{QStringLiteral("share"), (i + 0.5) / 8},
                                    {QStringLiteral("text"), QString::number(1000 * (i + 1))}});
    }
    const auto axis = make(engine, "AxisMarks",
                           {{QStringLiteral("marks"), marks}, {QStringLiteral("width"), 800.0}});
    CHECK(textsOf(*axis).size() == 8);

    REQUIRE(axis->setProperty("width", 120.0));
    const std::vector<QQuickItem*> few = textsOf(*axis);
    CHECK(few.size() > 1);
    CHECK(few.size() < 8);
    for (std::size_t i = 1; i < few.size(); ++i) {
        CHECK(few[i - 1]->x() + few[i - 1]->width() <= few[i]->x());
    }
}

TEST_CASE("effect views: a legend takes the lines its width needs", "[app][effects]") {
    QQmlEngine engine;
    QVariantList entries;
    for (const char* name : {"Level", "Fast", "Slow", "Attack", "Sustain"}) {
        entries.push_back(QVariantMap{{QStringLiteral("name"), QString::fromLatin1(name)},
                                      {QStringLiteral("colour"), QStringLiteral("red")}});
    }
    const auto legend = make(engine, "PlotLegend", {{QStringLiteral("entries"), entries}});
    const auto* item = qobject_cast<const QQuickItem*>(legend.get());
    REQUIRE(item != nullptr);
    REQUIRE(QMetaObject::invokeMethod(legend.get(), "forceLayout"));
    const double line = item->implicitHeight();
    REQUIRE(line > 0);
    REQUIRE(legend->setProperty("width", item->implicitWidth() / 2));
    REQUIRE(QMetaObject::invokeMethod(legend.get(), "forceLayout"));
    CHECK(item->implicitHeight() >= 2 * line);
}
