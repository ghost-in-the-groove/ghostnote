// SPDX-License-Identifier: AGPL-3.0-or-later
// The menus of the bar (ADR-0502): each row shows what it does beside the list,
// a submenu opens over that drawing, and a row that is changed in place keeps
// its menu open.
#include "command_line.hpp"
#include "document_set.hpp"
#include "key_map.hpp"
#include "menu_picture.hpp"
#include "panel_layout.hpp"
#include "score_document.hpp"
#include "settle.hpp"
#include <QColor>
#include <QCoreApplication>
#include <QGuiApplication>
#include <QImage>
#include <QJSValue>
#include <QKeyEvent>
#include <QKeySequence>
#include <QMetaObject>
#include <QPainter>
#include <QQmlApplicationEngine>
#include <QQmlError>
#include <QQuickItem>
#include <QQuickWindow>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>
#include <QVariant>
#include <QWindow>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <functional>
#include <string>

namespace {

using ghostnote::app::drawableSvg;
using ghostnote::app::KeyMap;
using ghostnote::app::PanelLayout;
using ghostnote::app::ScoreDocument;
using ghostnote::app::testing::settle;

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

TEST_CASE("Menu bar: a tile that cannot be chosen says why", "[app][menu]") {
    App app;
    app.newSong();
    REQUIRE(app.score->caretMeasure() == 0);
    QObject* menu = app.open(QStringLiteral("layout"));
    QObject* tiles = app.named(QStringLiteral("breakTiles"));
    REQUIRE(tiles != nullptr);
    for (int index = 0; index < menu->property("count").toInt(); ++index) {
        if (rowOf(menu, index) == tiles) {
            menu->setProperty("currentIndex", index);
        }
    }
    const auto reason = [&] {
        return drawnIn(menu, "menuPaneReason")->property("text").toString();
    };
    tiles->setProperty("at", 1); // a system, which the first measure starts already
    CHECK_FALSE(reason().isEmpty());
    app.score->caretToMeasure(1);
    CHECK(reason().isEmpty());
}

TEST_CASE("Menu bar: past the ends of a row of tiles the arrows go on in the menu", "[app][menu]") {
    App app;
    app.newSong();
    const auto press = [&](Qt::Key key) {
        QKeyEvent event(QEvent::KeyPress, key, Qt::NoModifier);
        QCoreApplication::sendEvent(app.window, &event);
        QCoreApplication::processEvents();
    };
    QObject* view = app.open(QStringLiteral("view"));
    QQuickItem* tiles = nullptr;
    for (int index = 0; index < view->property("count").toInt(); ++index) {
        QQuickItem* row = rowOf(view, index);
        if (row->isEnabled() && row->property("tiles").toList().size() > 1) {
            tiles = row;
            view->setProperty("currentIndex", index);
            break;
        }
    }
    REQUIRE(tiles != nullptr);
    tiles->forceActiveFocus();
    const int last = static_cast<int>(tiles->property("tiles").toList().size()) - 1;
    tiles->setProperty("at", last - 1);
    press(Qt::Key_Right);
    CHECK(tiles->property("at").toInt() == last);
    CHECK(view->property("opened").toBool());
    press(Qt::Key_Right);
    CHECK(
        settle([&] { return app.named(QStringLiteral("noteMenu"))->property("opened").toBool(); }));
}

TEST_CASE("Menu bar: a panel in a window of its own is empty while no song is open",
          "[app][menu]") {
    App app;
    auto* layout = app.window->findChild<ghostnote::app::PanelLayout*>();
    REQUIRE(layout != nullptr);
    layout->detach(QStringLiteral("song"));
    const auto slot = [] {
        for (const QWindow* window : QGuiApplication::allWindows()) {
            if (auto* found = window->findChild<QQuickItem*>(QStringLiteral("panelWindowSlot"))) {
                return found;
            }
        }
        return static_cast<QQuickItem*>(nullptr);
    };
    REQUIRE(settle([&] { return slot() != nullptr; }));
    CHECK_FALSE(slot()->isVisible());
    app.newSong();
    CHECK(slot()->isVisible());
}

TEST_CASE("Menu bar: no key of the program opens a menu", "[app][menu]") {
    const App app;
    for (const QString& name : ghostnote::app::menuNames()) {
        const QString title =
            app.named(name + QStringLiteral("Menu"))->property("title").toString();
        const QString letter = QKeySequence::mnemonic(title).toString(QKeySequence::PortableText);
        INFO(title.toStdString() << " " << letter.toStdString());
        for (const QString& preset : KeyMap::presets()) {
            for (const QString& command : KeyMap::defaultCommands()) {
                CHECK((letter.isEmpty() || !KeyMap::defaultKeys(command, preset).contains(letter)));
            }
        }
    }
}

TEST_CASE("Menu bar: with several tracks in sight the Track menu is the caret's", "[app][menu]") {
    App app;
    app.newSong();
    app.score->addTrack(QStringLiteral("electric-bass"));
    REQUIRE(settle([&] { return app.score->tracks().size() == 2 && !app.score->busy(); }));
    app.score->showAllTracks();
    REQUIRE(app.score->caretTrack() == 1);
    const auto muted = [&](int track) {
        return app.score->tracks().at(track).toMap().value(QStringLiteral("mute")).toBool();
    };
    REQUIRE(QMetaObject::invokeMethod(app.named(QStringLiteral("muteTrackItem")), "triggered"));
    CHECK(muted(1));
    CHECK_FALSE(muted(0));
    const QString kept = app.score->trackNames().front();
    REQUIRE(QMetaObject::invokeMethod(app.named(QStringLiteral("removeTrackItem")), "triggered"));
    CHECK(app.score->trackNames() == QStringList{kept});
}

TEST_CASE("Menu bar: Rename the track takes the keyboard to its name in a closed panel",
          "[app][menu]") {
    App app;
    app.newSong();
    // Made and not shown yet, as it is ahead of its first opening.
    auto* loader = app.window->findChild<QQuickItem*>(QStringLiteral("trackPaneLoader"));
    REQUIRE(loader != nullptr);
    loader->setProperty("active", true);
    REQUIRE(settle([&] { return loader->property("item").value<QQuickItem*>() != nullptr; }));
    const auto* pane = loader->property("item").value<QQuickItem*>();
    REQUIRE_FALSE(pane->isVisible());
    // From its menu, which gives the keyboard back to the score as it closes.
    QObject* menu = app.open(QStringLiteral("track"));
    auto* row = app.window->findChild<QQuickItem*>(QStringLiteral("renameTrackItem"));
    REQUIRE(row != nullptr);
    for (int index = 0; index < menu->property("count").toInt(); ++index) {
        if (rowOf(menu, index) == row) {
            menu->setProperty("currentIndex", index);
        }
    }
    row->forceActiveFocus();
    QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
    QCoreApplication::sendEvent(app.window, &enter);
    QKeyEvent released(QEvent::KeyRelease, Qt::Key_Return, Qt::NoModifier);
    QCoreApplication::sendEvent(app.window, &released);
    REQUIRE(settle([&] { return !menu->property("visible").toBool() && pane->isVisible(); }));
    CHECK(settle([&] {
        const auto* holder = app.window->activeFocusItem();
        return holder != nullptr && holder->objectName() == QStringLiteral("trackNameField");
    }));
}

TEST_CASE("Menu bar: the palette takes a panel to each of its places", "[app][menu][palette]") {
    App app;
    app.newSong();
    QObject* palette = app.named(QStringLiteral("commandPalette"));
    REQUIRE(palette != nullptr);
    REQUIRE(QMetaObject::invokeMethod(palette, "gather"));
    const QVariantList commands =
        palette->property("commands").value<QJSValue>().toVariant().toList();
    const auto* layout = app.window->findChild<PanelLayout*>(QStringLiteral("panelLayout"));
    REQUIRE(layout != nullptr);
    for (const QString& panel : layout->names()) {
        for (const char* place : {"left", "right", "bottom", "window"}) {
            const QString id = QStringLiteral("/%1/%2").arg(panel, QString::fromLatin1(place));
            INFO(id.toStdString());
            CHECK(std::ranges::count_if(commands, [&](const QVariant& command) {
                      return command.toMap().value(QStringLiteral("id")).toString().endsWith(id);
                  }) == 1);
        }
    }
}

TEST_CASE("Menu bar: the drawings name the song's file and count its tracks", "[app][menu]") {
    App app;
    app.newSong();
    REQUIRE_FALSE(app.score->modified());
    QObject* menu = app.open(QStringLiteral("file"));
    const auto text = [&](const char* name) {
        const QObject* drawn = drawnIn(menu, name);
        REQUIRE(drawn != nullptr);
        return drawn->property("text").toString().toStdString();
    };
    CHECK(text("menuPaneDetail").starts_with("1 tracks") == false);
    CHECK(text("menuPaneDetail").starts_with("1 track"));
    QObject* exports = app.named(QStringLiteral("exportMenu"));
    REQUIRE(QMetaObject::invokeMethod(exports, "open"));
    REQUIRE(settle([&] { return exports->property("opened").toBool(); }));
    menu = exports;
    for (int index = 0; index < menu->property("count").toInt(); ++index) {
        if (rowOf(menu, index)->property("command").toString() ==
            QStringLiteral("file.exportAudioNow")) {
            menu->setProperty("currentIndex", index);
        }
    }
    CHECK(text("menuPaneTitle").ends_with(".wav"));
}

TEST_CASE("Menu bar: a measure's number is over what is written over its staff", "[app][menu]") {
    ScoreDocument score;
    score.newSong(QStringLiteral("electric-guitar"));
    score.caretToMeasure(0);
    ghostnote::app::MeasurePeek peek;
    peek.setSize({290, 140});
    peek.setProperty("ink", QColor(Qt::blue));
    peek.setProperty("staff", QColor(Qt::red));
    peek.setDocument(&score);
    peek.setScene({{QStringLiteral("first"), 0},
                   {QStringLiteral("count"), 1},
                   {QStringLiteral("steps"), QStringList{QStringLiteral("chord C#m7")}}});
    REQUIRE(peek.measures() == 1);
    QImage image(290, 140, QImage::Format_RGB32);
    QPainter painter(&image);
    peek.paint(&painter);
    painter.end();
    // The rows with something of a colour: the number and the staff are red.
    const auto has = [&](int y, bool red) {
        for (int x = 0; x < image.width(); ++x) {
            const QColor at = image.pixelColor(x, y);
            if ((red ? at.blue() : at.red()) < 128) {
                return true;
            }
        }
        return false;
    };
    int y = 0;
    while (y < image.height() && !has(y, true) && !has(y, false)) {
        ++y;
    }
    REQUIRE(has(y, true));
    int rows = 0;
    for (; has(y, true); ++y, ++rows) {
        CHECK_FALSE(has(y, false));
    }
    CHECK(rows >= 4);
    CHECK_FALSE(has(y, false));
}

TEST_CASE("Menu bar: a group of choices is headed by what they choose now", "[app][menu]") {
    App app;
    app.newSong();
    auto* themes = app.engine.singletonInstance<QObject*>("Ghostnote.App", "Themes");
    REQUIRE(themes != nullptr);
    const QVariant was = themes->property("appearance");
    themes->setProperty("appearance", QStringLiteral("dark"));
    REQUIRE(app.open(QStringLiteral("view")) != nullptr);
    QObject* menu = app.named(QStringLiteral("appearanceMenu"));
    REQUIRE(menu != nullptr);
    REQUIRE(QMetaObject::invokeMethod(menu, "open"));
    REQUIRE(settle([&] { return menu->property("opened").toBool(); }));
    const auto headings = [&] {
        QStringList titles;
        for (int index = 0; index < menu->property("count").toInt(); ++index) {
            titles.append(rowOf(menu, index)->property("title").toString());
        }
        return titles;
    };
    CHECK(headings().contains(QStringLiteral("Page in dark themes")));
    themes->setProperty("appearance", QStringLiteral("light"));
    CHECK(headings().contains(QStringLiteral("Page in light themes")));
    CHECK_FALSE(headings().contains(QStringLiteral("Page in dark themes")));
    themes->setProperty("appearance", was);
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
