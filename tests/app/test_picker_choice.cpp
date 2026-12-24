// SPDX-License-Identifier: AGPL-3.0-or-later
// A picker goes on naming the choice its owner has when its list is made again.
#include <QCoreApplication>
#include <QMetaObject>
#include <QObject>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QVariant>
#include <catch2/catch_test_macros.hpp>

#include <initializer_list>
#include <memory>

namespace {

// Pickers bound to a value and to a list the value is not part of.
constexpr const char* kOwner = R"(
    import QtQuick
    import Ghostnote.App
    Item {
        id: owner
        property int value: 2
        property list<string> names: ["a", "b", "c"]
        Picker {
            objectName: "bound"
            model: owner.names.map(name => name + "!")
            currentIndex: owner.value
        }
        PopupComboBox {
            objectName: "wide"
            model: owner.names.map(name => name + "!")
            currentIndex: owner.value
        }
        PopupComboBox {
            objectName: "suggestions"
            keepsChoice: false
            model: owner.names
        }
    }
)";

std::unique_ptr<QObject> made(QQmlEngine& engine) {
    QQmlComponent component(&engine);
    component.setData(kOwner, QUrl());
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());
    std::unique_ptr<QObject> owner(component.create());
    REQUIRE(owner != nullptr);
    return owner;
}

QObject* part(const QObject* owner, const char* name) {
    auto* found = owner->findChild<QObject*>(QString::fromLatin1(name));
    REQUIRE(found != nullptr);
    return found;
}

QString shown(const QObject* picker) {
    return picker->property("displayText").toString();
}

} // namespace

TEST_CASE("app.picker: a new list keeps the choice its owner has", "[app]") {
    QQmlEngine engine;
    const auto owner = made(engine);
    for (const char* name : {"bound", "wide"}) {
        INFO(name);
        const QObject* picker = part(owner.get(), name);
        owner->setProperty("value", 2);
        owner->setProperty("names", QStringList{"a", "b", "c"});
        REQUIRE(shown(picker) == QStringLiteral("c!"));

        owner->setProperty("names", QStringList{"d", "e", "f"});
        CHECK(shown(picker) == QStringLiteral("f!"));

        // The binding is still there.
        owner->setProperty("value", 1);
        CHECK(shown(picker) == QStringLiteral("e!"));
        owner->setProperty("names", QStringList{"g", "h", "i"});
        CHECK(shown(picker) == QStringLiteral("h!"));

        // Empty for a moment, as while a song is read.
        owner->setProperty("names", QStringList());
        owner->setProperty("names", QStringList{"j", "k", "l"});
        CHECK(shown(picker) == QStringLiteral("k!"));
    }
}

TEST_CASE("app.picker: what the player chose stays across a new list, unless told not to",
          "[app]") {
    QQmlEngine engine;
    const auto owner = made(engine);
    QObject* bound = part(owner.get(), "bound");
    QObject* suggestions = part(owner.get(), "suggestions");
    // As a key does it: the binding stays, its value is another.
    REQUIRE(QMetaObject::invokeMethod(bound, "decrementCurrentIndex"));
    REQUIRE(QMetaObject::invokeMethod(suggestions, "incrementCurrentIndex"));
    REQUIRE(bound->property("currentIndex").toInt() == 1);
    REQUIRE(suggestions->property("currentIndex").toInt() == 1);

    owner->setProperty("names", QStringList{"d", "e", "f"});
    CHECK(bound->property("currentIndex").toInt() == 1);
    CHECK(suggestions->property("currentIndex").toInt() == 0);
}

TEST_CASE("app.picker: the key signature keeps its sharps when the mode changes", "[app]") {
    QQmlEngine engine;
    QQmlComponent component(&engine);
    component.setData(R"(
        import QtQuick
        import Ghostnote.App
        SignatureFields { numerator: 4; denominator: 4; fifths: 2; minor: false }
    )",
                      QUrl());
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());
    const std::unique_ptr<QObject> fields(component.create());
    REQUIRE(fields != nullptr);
    const QObject* key = part(fields.get(), "keySignature");
    const QString major = shown(key);
    REQUIRE(key->property("currentIndex").toInt() == 9);

    fields->setProperty("minor", true);
    CHECK(key->property("currentIndex").toInt() == 9);
    CHECK(shown(key) != major);
    fields->setProperty("minor", false);
    CHECK(shown(key) == major);
}

TEST_CASE("app.picker: major and minor stay inside the fields however wide they are", "[app]") {
    QQuickWindow window;
    QQmlEngine engine;
    QQmlComponent component(&engine);
    component.setData("import Ghostnote.App\nSignatureFields {}", QUrl());
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());
    const std::unique_ptr<QObject> made(component.create());
    auto* fields = qobject_cast<QQuickItem*>(made.get());
    REQUIRE(fields != nullptr);
    fields->setParentItem(window.contentItem());
    auto* mode = fields->findChild<QQuickItem*>(QStringLiteral("modeBesideKey"));
    REQUIRE(mode != nullptr);
    // As in another language, or in a system whose letters are wider.
    mode->setProperty("labels", QStringList{"Major, wider", "Minor, wider"});
    window.resize(700, 200);
    window.show();
    bool beside = false;
    for (int width = 240; width <= 600; width += 5) {
        fields->setWidth(width);
        QCoreApplication::processEvents();
        QCoreApplication::processEvents();
        if (mode->isVisible()) {
            beside = true;
            INFO("width " << width);
            CHECK(mode->mapToItem(fields, {mode->width(), 0}).x() <= width + 0.5);
        }
    }
    CHECK(beside);
}
