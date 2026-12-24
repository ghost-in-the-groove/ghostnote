// SPDX-License-Identifier: AGPL-3.0-or-later
// The smoke test's walk over the controls a window shows (ADR-0235): a row a
// view is still making is judged once it is made, not half-way.
#include "../../src/app/src/accessible_controls.hpp"
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQmlIncubationController>
#include <QQmlIncubator>
#include <QQuickItem>
#include <QQuickWindow>
#include <QString>
#include <QUrl>
#include <QVariant>
#include <catch2/catch_test_macros.hpp>

#include <memory>

namespace {

// Makes its object a step at a time, and puts it in `parent` before its
// bindings run, as a list view does with the rows it holds in reserve.
class RowIncubator : public QQmlIncubator {
public:
    explicit RowIncubator(QQuickItem* parent) : QQmlIncubator(Asynchronous), parent_(parent) {}

    bool placed = false;

protected:
    void setInitialState(QObject* object) override {
        if (auto* item = qobject_cast<QQuickItem*>(object)) {
            item->setParentItem(parent_);
        }
        placed = true;
    }

private:
    QQuickItem* parent_;
};

} // namespace

TEST_CASE("Accessible controls: a row still being made is judged once made", "[app][accessible]") {
    QQmlEngine engine;
    // Nothing makes the row on its own: only incubateFor() moves it on.
    QQmlIncubationController controller;
    engine.setIncubationController(&controller);
    QQuickWindow window;

    QQmlComponent component(&engine);
    component.setData(R"(
import QtQuick
Item {
    id: row
    property string word: "Add keys"
    width: 100
    height: 20
    Item {
        objectName: "button"
        width: 50
        height: 20
        activeFocusOnTab: true
        Accessible.role: Accessible.Button
        Accessible.name: row.word
    }
}
)",
                      QUrl());
    REQUIRE(component.isReady());
    RowIncubator incubator(window.contentItem());
    component.create(incubator);
    while (!incubator.placed) {
        controller.incubateFor(0);
    }
    // In the window, its name not given yet.
    REQUIRE(incubator.isLoading());

    ghostnote::app::AccessibleControls controls;
    controls.walk(window.contentItem());
    CHECK(controls.problems().isEmpty());
    CHECK(incubator.isReady());
    CHECK(controls.controls() == 1);
}

TEST_CASE("Accessible controls: a cancelled row with an invalid context is skipped",
          "[app][accessible]") {
    QQmlEngine engine;
    QQuickWindow window;
    QQmlComponent component(&engine);
    component.setData(R"(
import QtQuick
Item {
    activeFocusOnTab: true
    Accessible.role: Accessible.Button
}
)",
                      QUrl());
    REQUIRE(component.isReady());
    const auto makeButton = [&](QQmlContext* context, const QString& name) {
        std::unique_ptr<QQuickItem> item(
            qobject_cast<QQuickItem*>(component.createWithInitialProperties(
                {{QStringLiteral("objectName"), name}}, context)));
        REQUIRE(item != nullptr);
        item->setParentItem(window.contentItem());
        return item;
    };

    // A view can abandon the context of a reserved row before it takes its
    // items out of the window. Their names may never have been bound.
    auto rowContext = std::make_unique<QQmlContext>(engine.rootContext());
    const auto cancelled = makeButton(rowContext.get(), QStringLiteral("cancelled"));
    const auto unnamed = makeButton(engine.rootContext(), QStringLiteral("unnamed"));
    rowContext.reset();
    REQUIRE(cancelled->isVisible());
    REQUIRE(qmlContext(cancelled.get()) != nullptr);
    REQUIRE_FALSE(qmlContext(cancelled.get())->isValid());
    REQUIRE(qmlContext(unnamed.get()) != nullptr);
    REQUIRE(qmlContext(unnamed.get())->isValid());

    ghostnote::app::AccessibleControls controls;
    controls.walk(window.contentItem());
    REQUIRE(controls.problems().size() == 1);
    const QString& problem = controls.problems().front();
    CAPTURE(problem);
    CHECK(problem.contains(QStringLiteral(" unnamed")));
    CHECK(problem.endsWith(QStringLiteral("lacks a name")));
}

TEST_CASE("Accessible controls: the Tab key stops at one of a row of choices",
          "[app][accessible]") {
    QQmlEngine engine;
    QQuickWindow window;
    QQmlComponent component(&engine);
    component.setData(R"(
import QtQuick
import QtQuick.Templates
Row {
    id: row
    property int stop: 0
    Repeater {
        model: 2
        AbstractButton {
            required property int index
            objectName: "choice" + index
            width: 20
            height: 20
            text: objectName
            focusPolicy: index === row.stop ? Qt.TabFocus : Qt.NoFocus
            Accessible.role: Accessible.RadioButton
        }
    }
}
)",
                      QUrl());
    const std::unique_ptr<QQuickItem> row(qobject_cast<QQuickItem*>(component.create()));
    REQUIRE(row != nullptr);
    row->setParentItem(window.contentItem());
    ghostnote::app::AccessibleControls reached;
    reached.walk(window.contentItem());
    CHECK(reached.controls() == 2);
    CHECK(reached.problems().isEmpty());

    row->setProperty("stop", -1); // none of them
    ghostnote::app::AccessibleControls lost;
    lost.walk(window.contentItem());
    CHECK(lost.problems().size() == 2);
}
