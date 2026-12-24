// SPDX-License-Identifier: AGPL-3.0-or-later
// A label that is cut says its whole text in a tip (PlainLabel); one that fits
// holds nothing for it, and a control with a tip of its own shows only that.
#include <QElapsedTimer>
#include <QList>
#include <QMouseEvent>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlError>
#include <QQuickItem>
#include <QQuickWindow>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QVariant>
#include <catch2/catch_test_macros.hpp>

#include <functional>
#include <memory>
#include <string>

namespace {

const QString kName = QStringLiteral("A <b>name</b> far too long for the room it has");

constexpr const char* kScene = R"(
import QtQuick
import QtQuick.Controls
import Ghostnote.App

Item {
    id: scene

    required property string name

    width: 400
    height: 300

    function shownTip(): string {
        const tip = ToolTip.toolTip;
        return tip && tip.visible ? tip.text : "";
    }

    ToolTipStyle {}
    PlainLabel {
        objectName: "cut"
        width: 80
        height: 20
        elide: Text.ElideRight
        text: scene.name
    }
    PlainLabel {
        objectName: "whole"
        y: 40
        width: 300
        height: 20
        elide: Text.ElideRight
        text: "Short"
    }
    Chip {
        objectName: "chip"
        y: 80
        width: 80
        text: scene.name
        tip: "What the chip does"
    }
    AbstractButton {
        objectName: "button"
        y: 120
        width: 80
        height: 24
        padding: 0
        hoverEnabled: true
        contentItem: PlainLabel {
            elide: Text.ElideRight
            text: scene.name
        }
    }
    TextButton {
        objectName: "words"
        y: 200
        width: 90
        text: scene.name
    }
    Picker {
        objectName: "picker"
        y: 160
        width: 100
        model: [scene.name]
    }
}
)";

bool waitFor(const std::function<bool()>& met) {
    QElapsedTimer clock;
    clock.start();
    while (!met() && clock.elapsed() < 15000) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    return met();
}

struct Scene {
    // First, so that it outlives what may still warn as it goes.
    QStringList warnings;
    QQmlEngine engine;
    QQuickWindow window;
    std::unique_ptr<QQuickItem> root;

    Scene() {
        QObject::connect(&engine, &QQmlEngine::warnings, &engine,
                         [this](const QList<QQmlError>& more) {
                             for (const QQmlError& warning : more) {
                                 // The tests run without qtquickcontrols2.conf, and the
                                 // platform's own style says so of the picker.
                                 if (!warning.description().contains(
                                         QStringLiteral("does not support customization"))) {
                                     warnings.append(warning.toString());
                                 }
                             }
                         });
        QQmlComponent component(&engine);
        component.setData(kScene, QUrl());
        INFO(component.errorString().toStdString());
        REQUIRE(component.isReady());
        std::unique_ptr<QObject> made(
            component.createWithInitialProperties({{QStringLiteral("name"), kName}}));
        REQUIRE(qobject_cast<QQuickItem*>(made.get()) != nullptr);
        root.reset(static_cast<QQuickItem*>(made.release()));
        root->setParentItem(window.contentItem());
        window.resize(400, 300);
        window.show();
    }

    std::string said() const { return warnings.join(u'\n').toStdString(); }

    QQuickItem* item(const char* name) const {
        auto* found = root->findChild<QQuickItem*>(QString::fromLatin1(name));
        REQUIRE(found != nullptr);
        return found;
    }

    void point(const QQuickItem* at) {
        move(at->mapToScene(QPointF(at->width() / 2, at->height() / 2)));
    }

    void move(QPointF at) {
        QMouseEvent event(QEvent::MouseMove, at, at, window.mapToGlobal(at), Qt::NoButton,
                          Qt::NoButton, Qt::NoModifier);
        QCoreApplication::sendEvent(&window, &event);
    }

    QString shownTip() const {
        QString text;
        QMetaObject::invokeMethod(root.get(), "shownTip", Q_RETURN_ARG(QString, text));
        return text;
    }
};

QObject* teller(const QQuickItem* label) {
    return label->property("teller").value<QObject*>();
}

QQuickItem* contentOf(const QQuickItem* control) {
    auto* content = control->property("contentItem").value<QQuickItem*>();
    REQUIRE(content != nullptr);
    return content;
}

// The visible texts under `item` that read `text`, those of an open tip among them.
QList<QQuickItem*> textsReading(QQuickItem* item, const QString& text) {
    QList<QQuickItem*> found;
    if (item->inherits("QQuickText") && item->isVisible() &&
        item->property("text").toString() == text) {
        found.push_back(item);
    }
    const QList<QQuickItem*> children = item->childItems();
    for (QQuickItem* child : children) {
        found += textsReading(child, text);
    }
    return found;
}

} // namespace

TEST_CASE("app.cut label: only a cut one holds what tells it", "[app]") {
    Scene scene;
    QQuickItem* cut = scene.item("cut");
    QQuickItem* whole = scene.item("whole");
    CHECK(teller(cut) != nullptr);
    CHECK(teller(whole) == nullptr);
    CHECK(whole->childItems().isEmpty());

    // Room for the whole name, whatever the font of the machine.
    cut->setWidth(cut->implicitWidth() + 10.0);
    CHECK(teller(cut) == nullptr);
    cut->setWidth(80.0);
    CHECK(teller(cut) != nullptr);
    INFO(scene.said());
    CHECK(scene.warnings.isEmpty());
}

TEST_CASE("app.cut label: the pointer on a cut one shows the whole text, as plain text", "[app]") {
    Scene scene;
    const qsizetype labels = textsReading(scene.window.contentItem(), kName).size();
    scene.point(scene.item("cut"));
    CHECK(waitFor([&scene] { return scene.shownTip() == kName; }));
    // The labels and the tip that repeats one, none reading the markup.
    REQUIRE(waitFor([&scene, labels] {
        return textsReading(scene.window.contentItem(), kName).size() > labels;
    }));
    for (const QQuickItem* text : textsReading(scene.window.contentItem(), kName)) {
        CHECK(text->property("textFormat").toInt() == Qt::PlainText);
    }

    scene.move(QPointF(390, 290));
    CHECK(waitFor([&scene] { return scene.shownTip().isEmpty(); }));

    // A button around a cut name stays hovered while the name tells itself.
    QQuickItem* button = scene.item("button");
    scene.point(button);
    CHECK(waitFor([&scene] { return scene.shownTip() == kName; }));
    CHECK(button->property("hovered").toBool());
    INFO(scene.said());
    CHECK(scene.warnings.isEmpty());
}

TEST_CASE("app.cut label: a button held narrower than its words cuts them", "[app]") {
    Scene scene;
    QQuickItem* words = scene.item("words");
    CHECK(words->property("cut").toBool());
    words->setWidth(words->implicitWidth());
    CHECK_FALSE(words->property("cut").toBool());
    INFO(scene.said());
    CHECK(scene.warnings.isEmpty());
}

TEST_CASE("app.cut label: a control with its own tip shows that one alone", "[app]") {
    Scene scene;
    QQuickItem* chip = scene.item("chip");
    CHECK(teller(contentOf(chip)) == nullptr);
    // Again until it is noticed: the window says where the pointer is as it opens.
    const bool shown = waitFor([&scene, chip] {
        if (!chip->property("hovered").toBool()) {
            scene.point(chip);
        }
        return scene.shownTip() == QStringLiteral("What the chip does");
    });
    // Not hovered, another tip or none.
    CAPTURE(chip->property("hovered").toBool(), scene.shownTip().toStdString(),
            contentOf(chip)->childItems().size(), chip->width(), chip->height());
    CHECK(shown);

    // A picker says whether the name it shows tells itself, for its own tip to
    // give way.
    CHECK(scene.item("picker")->property("nameCut").toBool());
    INFO(scene.said());
    CHECK(scene.warnings.isEmpty());
}
