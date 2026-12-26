// SPDX-License-Identifier: AGPL-3.0-or-later
// The menus of the bar (ADR-0502): each row shows what it does beside the list,
// a submenu opens over that drawing, and a row that is changed in place keeps
// its menu open.
#include "command_line.hpp"
#include "document_set.hpp"
#include "menu_picture.hpp"
#include "score_document.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QKeyEvent>
#include <QMetaObject>
#include <QQmlApplicationEngine>
#include <QQmlError>
#include <QQuickItem>
#include <QQuickWindow>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>
#include <QVariant>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <functional>
#include <string>

namespace {

using ghostnote::app::drawableSvg;
using ghostnote::app::ScoreDocument;

template <typename Done>
bool settle(Done done, int timeoutMs = 15000) {
    QElapsedTimer clock;
    clock.start();
    while (!done() && clock.elapsed() < timeoutMs) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    return done();
}

struct App {
    QTemporaryDir dir;
    QStringList warnings;
    QQmlApplicationEngine engine;
    QQuickWindow* window = nullptr;
    ScoreDocument* score = nullptr;

    App() {
        REQUIRE(dir.isValid());
        QObject::connect(
            &engine, &QQmlEngine::warnings, &engine, [this](const QList<QQmlError>& errors) {
                for (const QQmlError& error : errors) {
                    // Not the note that a native style gives.
                    if (!error.description().contains(QStringLiteral("current style"))) {
                        warnings.append(error.toString());
                    }
                }
            });
        engine.setInitialProperties({
            {QStringLiteral("rememberSettings"), false},
            {QStringLiteral("windowStateFile"), dir.filePath(QStringLiteral("window.ini"))},
            {QStringLiteral("recoveryFolder"), dir.filePath(QStringLiteral("recovery"))},
        });
        engine.loadFromModule("Ghostnote.App", "Main");
        REQUIRE_FALSE(engine.rootObjects().isEmpty());
        window = qobject_cast<QQuickWindow*>(engine.rootObjects().front());
        REQUIRE(window != nullptr);
        window->resize(1400, 900);
    }

    void newSong() {
        REQUIRE(QMetaObject::invokeMethod(named("documents"), "newSong",
                                          Q_ARG(QString, QStringLiteral("electric-guitar"))));
        score = window->property("score").value<ScoreDocument*>();
        REQUIRE(score != nullptr);
        REQUIRE(settle([this] { return score->pageCount() > 0 && !score->busy(); }));
        auto* view = window->findChild<QQuickItem*>(QStringLiteral("scoreView"));
        REQUIRE(view != nullptr);
        view->forceActiveFocus();
        REQUIRE(settle([this] { return score->caretMeasure() >= 0; }));
    }

    [[nodiscard]] QObject* named(const QString& name) const {
        return window->findChild<QObject*>(name);
    }

    [[nodiscard]] QObject* open(const QString& name) const {
        QObject* menu = named(name + QStringLiteral("Menu"));
        REQUIRE(menu != nullptr);
        auto* title = menu->property("parent").value<QQuickItem*>();
        REQUIRE(title != nullptr);
        REQUIRE(QMetaObject::invokeMethod(title, "triggered"));
        REQUIRE(settle([&] { return menu->property("opened").toBool(); }));
        return menu;
    }
};

QQuickItem* rowOf(QObject* menu, int index) {
    QQuickItem* row = nullptr;
    QMetaObject::invokeMethod(menu, "itemAt", Q_RETURN_ARG(QQuickItem*, row), Q_ARG(int, index));
    return row;
}

/// The one called `name` in what `menu` draws: beside its list or under it.
QObject* drawnIn(QObject* menu, const char* name) {
    const auto* background = menu->property("background").value<QQuickItem*>();
    std::function<QObject*(const QQuickItem*)> find = [&](const QQuickItem* from) -> QObject* {
        for (QQuickItem* child : from->childItems()) {
            if (child->objectName() == QLatin1StringView(name)) {
                return child;
            }
            if (QObject* found = find(child)) {
                return found;
            }
        }
        return nullptr;
    };
    return background != nullptr ? find(background) : nullptr;
}

/// Points at every row of `menu` and of its submenus, and asks each for a title
/// and something drawn.
void lookThrough(QObject* menu, int& looked) {
    QCoreApplication::processEvents();
    const int count = menu->property("count").toInt();
    for (int index = -1; index < count; ++index) {
        QQuickItem* row = index < 0 ? nullptr : rowOf(menu, index);
        if (index >= 0 && (row == nullptr || !row->isVisible() || row->property("text").isNull())) {
            continue;
        }
        const auto look = [&] {
            const QObject* title = drawnIn(menu, "menuPaneTitle");
            INFO(menu->objectName().toStdString()
                 << " / " << (row ? row->property("text").toString().toStdString() : ""));
            REQUIRE(title != nullptr);
            CHECK_FALSE(title->property("text").toString().isEmpty());
            const QString svg = drawnIn(menu, "menuPicture")->property("svg").toString();
            if (svg.isEmpty()) {
                CHECK(drawnIn(menu, "measurePeek")->property("measures").toInt() > 0);
            } else {
                INFO(svg.toStdString());
                CHECK(drawableSvg(svg));
                CHECK_FALSE(svg.contains(QStringLiteral("undefined")));
                CHECK_FALSE(svg.contains(QStringLiteral("NaN")));
            }
            ++looked;
        };
        menu->setProperty("currentIndex", index);
        look();
        const qsizetype tiles = row != nullptr ? row->property("tiles").toList().size() : 0;
        for (int at = 1; at < tiles; ++at) {
            row->setProperty("at", at);
            look();
        }
        auto* inner = row != nullptr ? row->property("subMenu").value<QObject*>() : nullptr;
        if (inner != nullptr && row->isEnabled()) {
            QMetaObject::invokeMethod(inner, "open");
            REQUIRE(settle([&] { return inner->property("opened").toBool(); }));
            lookThrough(inner, looked);
            QMetaObject::invokeMethod(inner, "close");
        }
    }
}

} // namespace

TEST_CASE("Menu bar: every row of every menu shows what it does", "[app][menu]") {
    App app;
    app.newSong();
    int looked = 0;
    for (const QString& name : ghostnote::app::menuNames()) {
        QObject* menu = app.open(name);
        lookThrough(menu, looked);
        QMetaObject::invokeMethod(menu, "close");
    }
    CHECK(looked > 200);
    CHECK(app.warnings.join('\n').toStdString() == std::string());
}

TEST_CASE("Menu bar: with no song a row says why it cannot run", "[app][menu]") {
    const App app;
    QObject* menu = app.open(QStringLiteral("measure"));
    int looked = 0;
    lookThrough(menu, looked);
    CHECK(looked > 5);
    QQuickItem* row = nullptr;
    for (int index = 0; index < menu->property("count").toInt(); ++index) {
        row = rowOf(menu, index);
        if (row->property("command").toString() == QStringLiteral("edit.insertMeasure")) {
            menu->setProperty("currentIndex", index);
            break;
        }
    }
    REQUIRE(row != nullptr);
    CHECK_FALSE(row->isEnabled());
    CHECK_FALSE(drawnIn(menu, "menuPaneReason")->property("text").toString().isEmpty());
    CHECK(app.warnings.join('\n').toStdString() == std::string());
}

TEST_CASE("Menu bar: a submenu opens over the drawing of its row", "[app][menu]") {
    App app;
    app.newSong();
    QObject* menu = app.open(QStringLiteral("file"));
    const auto* list = menu->property("contentItem").value<QQuickItem*>();
    REQUIRE(list != nullptr);
    QObject* inner = app.named(QStringLiteral("exportMenu"));
    REQUIRE(inner != nullptr);
    // From its row, as the pointer and the keys do: that is what places it.
    auto* row = inner->property("parent").value<QObject*>();
    REQUIRE(row != nullptr);
    QMetaObject::invokeMethod(row, "triggered");
    REQUIRE(settle([&] { return inner->property("opened").toBool(); }));
    // Where the menu itself starts: a style's background may stand out of it.
    const auto corner = [](const QObject* of) {
        const auto* content = of->property("contentItem").value<QQuickItem*>();
        return content->mapToScene(-QPointF(of->property("leftPadding").toDouble(),
                                            of->property("topPadding").toDouble()));
    };
    const double listEnd = list->mapToScene(QPointF(list->width(), 0)).x();
    CHECK(std::abs(corner(inner).x() - listEnd) < 12.0);
    CHECK(std::abs(corner(inner).y() - corner(menu).y()) < 2.0);
    CHECK(inner->property("height").toDouble() >= menu->property("height").toDouble() - 1.0);
}

TEST_CASE("Menu bar: the arrows go from row to row in sight", "[app][menu]") {
    App app;
    app.newSong();
    const auto press = [&](Qt::Key key) {
        QKeyEvent event(QEvent::KeyPress, key, Qt::NoModifier);
        QCoreApplication::sendEvent(app.window, &event);
    };
    for (const QString& name : ghostnote::app::menuNames()) {
        QObject* menu = app.open(name);
        INFO(name.toStdString());
        int last = -1;
        int steps = 0;
        for (; steps < 60; ++steps) {
            press(Qt::Key_Down);
            const int now = menu->property("currentIndex").toInt();
            const QQuickItem* row = rowOf(menu, now);
            REQUIRE(row != nullptr);
            CHECK(row->isVisible());
            if (now < last) {
                break;
            }
            // In a row of names the arrows go through them first.
            last = now;
        }
        CHECK(last > 4);
        QMetaObject::invokeMethod(menu, "close");
    }
}

TEST_CASE("Menu bar: a row changed in place keeps its menu open", "[app][menu]") {
    App app;
    app.newSong();
    QObject* menu = app.open(QStringLiteral("sound"));
    for (int index = 0; index < menu->property("count").toInt(); ++index) {
        QQuickItem* row = rowOf(menu, index);
        if (row->property("command").toString() != QStringLiteral("sound.metronome")) {
            continue;
        }
        const bool was = row->property("chosen").toBool();
        REQUIRE(row->property("stays").toBool());
        menu->setProperty("currentIndex", index);
        row->forceActiveFocus();
        QKeyEvent press(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
        QCoreApplication::sendEvent(app.window, &press);
        CHECK(row->property("chosen").toBool() != was);
        CHECK(menu->property("opened").toBool());
        // From its key or the palette it runs as any other.
        QMetaObject::invokeMethod(row, "triggered");
        CHECK(row->property("chosen").toBool() == was);
        return;
    }
    FAIL("no metronome in the Sound menu");
}
