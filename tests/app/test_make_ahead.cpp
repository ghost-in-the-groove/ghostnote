// SPDX-License-Identifier: AGPL-3.0-or-later
// What the main window makes of its panels and when: closing one keeps what is
// in it, and what has not been opened yet is made ahead while the person is
// still (ADR-0489, ADR-0494).
#include "chat_controller.hpp"
#include "chat_log.hpp"
#include "document_set.hpp"
#include "panel_layout.hpp"
#include "score_document.hpp"
#include "still_watch.hpp"
#include "symbol_panel.hpp"
#include "window_state.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QList>
#include <QMetaObject>
#include <QObject>
#include <QPointer>
#include <QQmlApplicationEngine>
#include <QQmlExtensionPlugin>
#include <QQuickItem>
#include <QQuickWindow>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>
#include <QUrl>
#include <QVariant>
#include <QWindow>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <vector>

Q_IMPORT_QML_PLUGIN(Ghostnote_AppPlugin)

namespace {

using ghostnote::app::ChatController;
using ghostnote::app::ChatLog;
using ghostnote::app::DocumentSet;
using ghostnote::app::PanelLayout;
using ghostnote::app::ScoreDocument;
using ghostnote::app::StillWatch;
using ghostnote::app::SymbolPanel;
using ghostnote::app::WindowState;

template <typename Done>
bool settle(Done done, int timeoutMs = 10000) {
    QElapsedTimer clock;
    clock.start();
    while (!done() && clock.elapsed() < timeoutMs) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        // Without an event loop of its own, what is let go of would stay.
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }
    return done();
}

// The app's window with a new song of some tracks.
struct App {
    QTemporaryDir dir;
    QQmlApplicationEngine engine;
    QQuickWindow* window = nullptr;
    DocumentSet* documents = nullptr;
    PanelLayout* panels = nullptr;

    explicit App(int tracks = 1) {
        REQUIRE(dir.isValid());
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
        documents = window->findChild<DocumentSet*>(QStringLiteral("documents"));
        REQUIRE(documents != nullptr);
        panels = window->findChild<PanelLayout*>(QStringLiteral("panelLayout"));
        REQUIRE(panels != nullptr);
        newSong();
        for (int i = 1; i < tracks; ++i) {
            documents->current()->addTrack(QStringLiteral("electric-guitar"));
            REQUIRE(settle([this] { return laidOut(); }));
        }
    }

    [[nodiscard]] bool laidOut() const {
        const ScoreDocument* score = documents->current();
        return score->pageCount() > 0 && !score->busy();
    }

    void newSong() const {
        documents->newSong(QStringLiteral("electric-guitar"));
        REQUIRE(settle([this] { return laidOut(); }));
    }

    [[nodiscard]] QObject* named(const char* name) const {
        return window->findChild<QObject*>(QString::fromLatin1(name));
    }

    void makeAhead() const { window->setProperty("makeAhead", true); }
    /// The queue has something left to make.
    [[nodiscard]] bool pending() const { return named("makeAhead")->property("pending").toBool(); }

    /// What the loader called `name` holds, null while it is not made.
    [[nodiscard]] QObject* heldBy(const char* name) const {
        const QObject* loader = named(name);
        return loader != nullptr ? loader->property("item").value<QObject*>() : nullptr;
    }
};

void collect(const QQuickItem* from, const QString& start, std::vector<QQuickItem*>& found) {
    const QList<QQuickItem*> children = from->childItems();
    for (QQuickItem* child : children) {
        if (child->objectName().startsWith(start)) {
            found.push_back(child);
        }
        collect(child, start, found);
    }
}

/// Every item under the one `loader` holds whose name starts with `start`.
std::vector<QQuickItem*> itemsIn(const App& app, const char* loader, const char* start) {
    std::vector<QQuickItem*> found;
    if (const auto* item = qobject_cast<QQuickItem*>(app.heldBy(loader))) {
        collect(item, QString::fromLatin1(start), found);
    }
    return found;
}

/// What the rows of `menu` and of its submenus say, in their order.
QStringList rowsOf(QObject* menu) {
    QStringList rows;
    for (int row = 0; row < menu->property("count").toInt(); ++row) {
        QQuickItem* item = nullptr;
        QMetaObject::invokeMethod(menu, "itemAt", Qt::DirectConnection,
                                  Q_RETURN_ARG(QQuickItem*, item), Q_ARG(int, row));
        if (item == nullptr) {
            continue;
        }
        rows.append(item->property("text").toString());
        if (auto* inner = item->property("subMenu").value<QObject*>(); inner != nullptr) {
            rows.append(rowsOf(inner));
        }
    }
    return rows;
}

/// The rows of each menu in what `loader` holds.
QList<QStringList> menusIn(const App& app, const char* loader) {
    QList<QStringList> menus;
    const QList<QObject*> held = app.heldBy(loader)->findChildren<QObject*>();
    for (QObject* object : held) {
        if (object->inherits("QQuickMenu")) {
            menus.append(rowsOf(object));
        }
    }
    menus.removeAll(QStringList()); // filled as they open
    std::ranges::sort(menus,
                      [](const QStringList& one, const QStringList& other) { return one < other; });
    return menus;
}

} // namespace

TEST_CASE("Lower panel: closing it and opening it again makes nothing again",
          "[app][lower-panel][performance]") {
    const App app(4);
    // Tall enough for the console to show what each track sends.
    app.named("lowerPanelState")->setProperty("height", 400);
    app.panels->show(QStringLiteral("tracks"));
    REQUIRE(settle([&] { return itemsIn(app, "tracksPaneLoader", "lowerTrackRow").size() == 4; }));
    app.panels->show(QStringLiteral("effects"));
    // A reverb and a delay for each of the four.
    REQUIRE(settle([&] { return itemsIn(app, "effectsPaneLoader", "consoleSend").size() >= 8; }));
    const auto rows = itemsIn(app, "tracksPaneLoader", "lowerTrackRow");
    const auto sends = itemsIn(app, "effectsPaneLoader", "consoleSend");
    auto* panel = qobject_cast<QQuickItem*>(app.heldBy("lowerPanelLoader"));
    REQUIRE(panel != nullptr);
    const double height = panel->height();

    app.panels->hide(QStringLiteral("effects"));
    REQUIRE(settle([&] { return panel->property("folded").toBool(); }));
    CHECK(itemsIn(app, "tracksPaneLoader", "lowerTrackRow") == rows);
    CHECK(itemsIn(app, "effectsPaneLoader", "consoleSend") == sends);

    app.panels->show(QStringLiteral("effects"));
    REQUIRE(settle([&] { return panel->height() == height; }));
    CHECK(itemsIn(app, "tracksPaneLoader", "lowerTrackRow") == rows);
    CHECK(itemsIn(app, "effectsPaneLoader", "consoleSend") == sends);
}

TEST_CASE("Lower panel: closed, its tabs stay and no rail repeats them", "[app][lower-panel]") {
    const App app;
    const auto shown = [&app](const char* name) {
        std::vector<QQuickItem*> found;
        collect(app.window->contentItem(), QString::fromLatin1(name), found);
        return std::ranges::any_of(found, [](const QQuickItem* item) { return item->isVisible(); });
    };
    const auto* state = app.named("lowerPanelState");
    // Never opened: only its tabs, with nothing made of what they show.
    CHECK_FALSE(state->property("open").toBool());
    REQUIRE(settle([&] { return app.heldBy("lowerPanelLoader") != nullptr; }));
    CHECK(shown("lowerTabTracks"));
    CHECK(shown("lowerTabEffects"));
    CHECK(app.heldBy("tracksPaneLoader") == nullptr);
    CHECK_FALSE(shown("tracksRailButton"));
    CHECK_FALSE(shown("effectChainRailButton"));

    // Unfolded by its button it opens, and closed by its command it folds.
    REQUIRE(QMetaObject::invokeMethod(app.heldBy("lowerPanelLoader"), "toggleFold"));
    CHECK(app.panels->bottom()->open());
    CHECK_FALSE(state->property("tucked").toBool());
    app.panels->toggle(app.panels->bottom()->chosen());
    CHECK_FALSE(app.panels->bottom()->open());
    CHECK(state->property("tucked").toBool());
    CHECK(shown("lowerTabTracks"));

    // With the tuner under the score the tabs are gone: the rail has them.
    app.panels->moveTo(QStringLiteral("tuner"), QStringLiteral("bottom"));
    app.panels->show(QStringLiteral("tuner"));
    CHECK(settle([&] { return shown("tracksRailButton"); }));
    CHECK_FALSE(shown("lowerTabTracks"));
}

TEST_CASE("Count-in: its button says the clicks of the measure playback starts in",
          "[app][practice]") {
    const App app;
    const auto* clicks = app.named("countInClicks");
    REQUIRE(clicks != nullptr);
    const auto says = [&](const char* number) {
        return settle([&] {
            return clicks->property("visible").toBool() &&
                   clicks->property("text").toString() == QLatin1String(number);
        });
    };
    CHECK(says("4"));
    app.documents->current()->setTimeSignature(6, 8);
    CHECK(says("2"));
    app.documents->current()->setTimeSignature(3, 4);
    CHECK(says("3"));
    // Another song's, as soon as its tab is the one shown.
    app.newSong();
    CHECK(says("4"));
    app.documents->setCurrentIndex(app.documents->currentIndex() - 1);
    CHECK(says("3"));
}

TEST_CASE("Undo notice: it goes with its song, whose edit its button takes back", "[app][score]") {
    const App app;
    QObject* view = app.named("scoreView");
    REQUIRE(view != nullptr);
    const auto shows = [&](QObject* item) {
        return item->property("visible").toBool();
    };
    REQUIRE(settle([&] { return shows(view); }));
    REQUIRE(QMetaObject::invokeMethod(view, "sayAtCaret",
                                      Q_ARG(QString, QStringLiteral("2 notes deleted")),
                                      Q_ARG(QVariant, true)));
    QObject* tip = app.named("undoTip");
    REQUIRE(tip != nullptr);
    CHECK(shows(tip));
    app.newSong();
    REQUIRE(settle([&] { return shows(view); }));
    CHECK_FALSE(shows(tip));
}

TEST_CASE("Lower panel: the list of tracks stays where it was left", "[app][lower-panel]") {
    const App app(12);
    app.named("lowerPanelState")->setProperty("height", 200);
    app.documents->current()->setCaretTrack(0);
    app.panels->show(QStringLiteral("tracks"));
    REQUIRE(
        settle([&] { return itemsIn(app, "tracksPaneLoader", "lowerTracksList").size() == 1; }));
    QQuickItem* list = itemsIn(app, "tracksPaneLoader", "lowerTracksList").front();
    const auto at = [list] {
        return list->property("contentY").toDouble();
    };
    REQUIRE(settle([&] {
        return list->property("count").toInt() == 12 && list->height() > 0.0 &&
               list->property("contentHeight").toDouble() > list->height() + 40.0;
    }));
    const auto away = [&] {
        app.panels->show(QStringLiteral("effects"));
        REQUIRE(settle([&] { return !list->isVisible(); }));
    };
    const auto back = [&] {
        app.panels->show(QStringLiteral("tracks"));
        REQUIRE(settle([&] { return list->isVisible(); }));
    };

    list->setProperty("contentY", 40.0);
    away();
    back();
    CHECK(at() == 40.0);

    // Unless the caret went to a track that is not in sight.
    away();
    app.documents->current()->setCaretTrack(11);
    back();
    CHECK(settle([&] { return at() > 40.0; }));
}

TEST_CASE("Make ahead: nothing is made ahead unless it is asked for", "[app][make-ahead]") {
    const App app;
    settle([] { return false; }, 1200);
    CHECK(app.heldBy("tracksPaneLoader") == nullptr);
    CHECK(app.heldBy("songPaneLoader") == nullptr);
    CHECK(app.heldBy("preferencesDialogLoader") == nullptr);
}

TEST_CASE("Make ahead: what was not opened is made while the person is still, and stays closed",
          "[app][make-ahead]") {
    const App app(4);
    app.makeAhead();
    REQUIRE(settle([&] { return !app.pending(); }, 60000));
    for (const char* loader : {"lowerPanelLoader", "tracksPaneLoader", "effectsPaneLoader",
                               "songPaneLoader", "trackPaneLoader", "sightPaneLoader",
                               "addTrackDialogLoader", "preferencesDialogLoader"}) {
        INFO(loader);
        CHECK(app.heldBy(loader) != nullptr);
    }
    CHECK(app.heldBy("lowerPanelLoader")->property("folded").toBool());
    CHECK_FALSE(app.heldBy("preferencesDialogLoader")->property("visible").toBool());

    // Another song lets go of the tracks out of sight before they read it, and
    // they are made again. The console stays.
    const QPointer<QObject> pane = app.heldBy("tracksPaneLoader");
    const QPointer<QObject> console = app.heldBy("effectsPaneLoader");
    int gone = 0;
    QObject::connect(app.documents, &DocumentSet::currentLeaving, app.window, [&] {
        if (app.heldBy("tracksPaneLoader") == nullptr) {
            ++gone;
        }
    });
    app.newSong();
    CHECK(gone == 1);
    app.documents->current()->addTrack(QStringLiteral("electric-guitar"));
    REQUIRE(settle(
        [&] {
            const QObject* now = app.heldBy("tracksPaneLoader");
            return !app.pending() && now != nullptr && pane.isNull();
        },
        60000));
    REQUIRE_FALSE(console.isNull());
    CHECK(app.heldBy("effectsPaneLoader") == console);
}

TEST_CASE("Make ahead: nothing closed is begun while the open symbols panel is being made",
          "[app][make-ahead]") {
    const App app;
    const QObject* closed = nullptr;
    REQUIRE(settle([&] { return (closed = app.named("tracksPaneLoader")) != nullptr; }));
    QObject* symbols = app.named("symbolsLoader");
    REQUIRE(symbols != nullptr);
    REQUIRE(settle([&] { return app.heldBy("symbolsLoader") != nullptr; }, 60000));
    // As when the app opens, with the queue ready to begin.
    symbols->setProperty("active", false);
    symbols->setProperty("asynchronous", true);
    symbols->setProperty("active", true);
    REQUIRE(app.heldBy("symbolsLoader") == nullptr);
    app.named("makeAhead")->setProperty("wait", 1);
    app.makeAhead();
    bool begun = false;
    REQUIRE(settle(
        [&] {
            if (app.heldBy("symbolsLoader") != nullptr) {
                return true;
            }
            begun = begun || closed->property("active").toBool();
            return false;
        },
        60000));
    CHECK_FALSE(begun);
    CHECK(settle([&] { return closed->property("active").toBool(); }));
}

TEST_CASE("Make ahead: a tab docked elsewhere is not made in the lower panel too",
          "[app][make-ahead]") {
    App app;
    app.panels->moveTo(QStringLiteral("effects"), QStringLiteral("left"));
    app.makeAhead();
    REQUIRE(settle(
        [&] { return !app.pending() && app.heldBy("preferencesDialogLoader") != nullptr; }, 60000));
    const auto* loader =
        app.heldBy("lowerPanelLoader")->findChild<QObject*>(QStringLiteral("effectsPaneLoader"));
    REQUIRE(loader != nullptr);
    CHECK_FALSE(loader->property("active").toBool());
}

TEST_CASE("Make ahead: a menu is made as it opens, with its rows in the same order either way",
          "[app][make-ahead]") {
    const App app(2);
    app.panels->show(QStringLiteral("piano-roll"));
    QObject* loader = app.named("lowerPanelLoader");
    REQUIRE(loader != nullptr);
    const auto made = [&](bool inSlices) {
        loader->setProperty("active", false);
        loader->setProperty("asynchronous", inSlices);
        loader->setProperty("active", true);
        REQUIRE(settle([&] { return app.heldBy("lowerPanelLoader") != nullptr; }, 60000));
        CHECK(menusIn(app, "lowerPanelLoader").isEmpty());
        const std::vector<QQuickItem*> buttons = itemsIn(app, "lowerPanelLoader", "rollShowButton");
        REQUIRE(buttons.size() == 1);
        REQUIRE(QMetaObject::invokeMethod(buttons.front(), "clicked"));
        return menusIn(app, "lowerPanelLoader");
    };
    const QList<QStringList> atOnce = made(false);
    REQUIRE_FALSE(atOnce.isEmpty());
    CHECK(made(true) == atOnce);
}

TEST_CASE("Make ahead: nothing closed is begun while the pictures of Settings are being made",
          "[app][make-ahead]") {
    const App app;
    const QObject* closed = nullptr;
    REQUIRE(settle([&] { return (closed = app.named("tracksPaneLoader")) != nullptr; }));
    app.named("preferencesDialogLoader")->setProperty("active", true);
    QObject* dialog = app.heldBy("preferencesDialogLoader");
    REQUIRE(dialog != nullptr);
    REQUIRE(QMetaObject::invokeMethod(dialog, "open"));
    REQUIRE(settle([&] { return dialog->property("opened").toBool(); }));
    // How many are there, and how many of them are not made yet.
    std::size_t shown = 0;
    const auto left = [&] {
        std::vector<QQuickItem*> pictures;
        collect(app.window->contentItem(), QStringLiteral("preferenceArt"), pictures);
        shown = pictures.size();
        return std::ranges::count_if(pictures, [](const QQuickItem* picture) {
            return picture->property("item").value<QObject*>() == nullptr;
        });
    };
    dialog->setProperty("category", QStringLiteral("panels"));
    REQUIRE(settle([&] { return left() > 0; }));
    app.named("makeAhead")->setProperty("wait", 1);
    app.makeAhead();
    bool begun = false;
    REQUIRE(settle(
        [&] {
            if (left() == 0) {
                return true;
            }
            begun = begun || closed->property("active").toBool();
            return false;
        },
        60000));
    CHECK(shown > 1);
    CHECK_FALSE(begun);
    CHECK(settle([&] { return closed->property("active").toBool(); }));
}

TEST_CASE("Make ahead: Settings made ahead has its choices as wide as made at once",
          "[app][make-ahead]") {
    const App app;
    const std::vector<const char*> choices = {"prefControl-startWith", "prefControl-rowDensity"};
    const auto widths = [&] {
        QObject* dialog = app.heldBy("preferencesDialogLoader");
        REQUIRE(dialog != nullptr);
        REQUIRE(QMetaObject::invokeMethod(dialog, "open"));
        REQUIRE(settle([&] { return dialog->property("opened").toBool(); }));
        std::vector<double> found;
        for (const char* name : choices) {
            std::vector<QQuickItem*> controls;
            collect(app.window->contentItem(), QString::fromLatin1(name), controls);
            INFO(name);
            REQUIRE(controls.size() == 1);
            found.push_back(controls.front()->implicitWidth());
        }
        return found;
    };
    app.makeAhead();
    REQUIRE(settle([&] { return !app.pending(); }, 60000));
    const std::vector<double> ahead = widths();

    QObject* loader = app.named("preferencesDialogLoader");
    const QPointer<QObject> first = app.heldBy("preferencesDialogLoader");
    app.window->setProperty("makeAhead", false);
    loader->setProperty("active", false);
    REQUIRE(settle([&] { return first.isNull(); }));
    loader->setProperty("asynchronous", false);
    loader->setProperty("active", true);
    const std::vector<double> atOnce = widths();
    CHECK(atOnce.front() > 100.0);
    CHECK(ahead == atOnce);
}

TEST_CASE("Make ahead: it waits for a key and goes on after it", "[app][make-ahead]") {
    const App app(4);
    app.makeAhead();
    // Typing without a pause: nothing new is begun.
    QElapsedTimer clock;
    clock.start();
    while (clock.elapsed() < 1500) {
        QKeyEvent press(QEvent::KeyPress, Qt::Key_Shift, Qt::NoModifier);
        QCoreApplication::sendEvent(app.window, &press);
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    CHECK(app.pending());
    CHECK(app.heldBy("tracksPaneLoader") == nullptr);
    REQUIRE(settle([&] { return !app.pending(); }, 60000));
    CHECK(app.heldBy("tracksPaneLoader") != nullptr);
}

TEST_CASE("Make ahead: what is asked for while it is half made is finished at once",
          "[app][make-ahead]") {
    const App app(4);
    app.makeAhead();
    const QObject* loader = app.named("lowerPanelLoader");
    REQUIRE(loader != nullptr);
    // As soon as it is begun: the first of the steps that make it is still to come.
    REQUIRE(settle([&] { return loader->property("active").toBool(); }));
    app.panels->show(QStringLiteral("tracks"));
    const auto* panel = qobject_cast<QQuickItem*>(app.heldBy("lowerPanelLoader"));
    REQUIRE(panel != nullptr);
    REQUIRE(settle([&] { return panel->isVisible(); }));
    CHECK(app.heldBy("tracksPaneLoader") != nullptr);
    REQUIRE(settle([&] { return itemsIn(app, "tracksPaneLoader", "lowerTrackRow").size() == 4; }));
}

TEST_CASE("Panel windows: closed it goes back hidden, and quitting leaves it for the next run",
          "[app][panels]") {
    const App app;
    const auto song = QStringLiteral("song");
    const auto ownWindow = [&]() -> QWindow* {
        for (QWindow* each : QGuiApplication::topLevelWindows()) {
            if (each->property("panel").toString() == song && each->isVisible()) {
                return each;
            }
        }
        return nullptr;
    };
    app.panels->detach(song);
    REQUIRE(settle([&] { return ownWindow() != nullptr; }));
    ownWindow()->close();
    CHECK(app.panels->detachedPanels().isEmpty());

    app.panels->detach(song);
    REQUIRE(settle([&] { return ownWindow() != nullptr; }));
    QWindow* own = ownWindow();
    // As the app quits: every window in turn, the main one first.
    app.window->close();
    REQUIRE_FALSE(app.window->isVisible());
    own->close();
    CHECK(app.panels->detachedPanels() == QStringList{song});
}

TEST_CASE("Panel windows: a tab's window shows before what is in it is made", "[app][panels]") {
    const App app;
    app.panels->detach(QStringLiteral("rig"));
    const QWindow* own = nullptr;
    for (const QWindow* each : QGuiApplication::topLevelWindows()) {
        if (each->property("panel").toString() == QStringLiteral("rig")) {
            own = each;
        }
    }
    REQUIRE(own != nullptr);
    CHECK(own->isVisible());
    const auto* loader = own->findChild<QObject*>(QStringLiteral("panelWindowLower"));
    REQUIRE(loader != nullptr);
    CHECK(loader->property("item").value<QObject*>() == nullptr);
    REQUIRE(settle([&] { return loader->property("item").value<QObject*>() != nullptr; }));
    CHECK(loader->property("item").value<QQuickItem*>()->isVisible());
}

// Opens a file of the corpus copied as `name`, laid out.
QUrl opened(const App& app, const char* corpus, const char* name) {
    const QString file = app.dir.filePath(QString::fromLatin1(name));
    REQUIRE(QFile::copy(QStringLiteral(GHOSTNOTE_CORPUS_DIR "/gp/") + QString::fromLatin1(corpus),
                        file));
    const QUrl url = QUrl::fromLocalFile(file);
    app.documents->open({url});
    REQUIRE(settle([&] { return app.documents->current()->source() == url && app.laidOut(); }));
    return url;
}

TEST_CASE("Main window: the last song opens where it was left, and only that one goes there",
          "[app][start]") {
    const App app;
    auto* state = app.window->findChild<WindowState*>();
    REQUIRE(state != nullptr);
    state->setStartWith(QStringLiteral("last"));
    const QUrl last = opened(app, "band.gp", "last.gp");
    app.documents->current()->caretToMeasure(1);
    REQUIRE(app.documents->current()->caretMeasure() == 1);
    app.documents->close(app.documents->currentIndex());
    REQUIRE(app.documents->current()->source() != last);

    REQUIRE(QMetaObject::invokeMethod(app.window, "startAsChosen"));
    REQUIRE(settle([&] { return app.documents->current()->source() == last && app.laidOut(); }));
    CHECK(app.documents->current()->caretMeasure() == 1);

    // It cannot be read any more: another opened by hand stays at its start.
    app.documents->close(app.documents->currentIndex());
    QFile file(last.toLocalFile());
    REQUIRE(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    file.write("no song");
    file.close();
    int failed = 0;
    QObject::connect(app.documents, &DocumentSet::failed, app.window, [&failed] { ++failed; });
    REQUIRE(QMetaObject::invokeMethod(app.window, "startAsChosen"));
    REQUIRE(settle([&] { return failed > 0; }));
    opened(app, "band.gp", "other.gp");
    CHECK(app.documents->current()->caretMeasure() == 0);
}

TEST_CASE("Main window: the last song is the one shown as it is asked to close", "[app][start]") {
    const App app;
    const auto* state = app.window->findChild<WindowState*>();
    REQUIRE(state != nullptr);
    opened(app, "band.gp", "first.gp");
    const QUrl shown = opened(app, "band.gp", "shown.gp");
    app.documents->current()->caretToMeasure(1);
    app.documents->current()->setSongTitle(QStringLiteral("Changed"));
    REQUIRE(settle([&] { return app.laidOut(); }));
    app.window->close();
    REQUIRE(app.window->isVisible());
    app.documents->discardClosing();
    CHECK(settle([&] { return !app.window->isVisible(); }));
    CHECK(state->property("lastSong").toString() == shown.toString());
    CHECK(state->property("lastMeasure").toInt() == 1);
}

// A window asked for another size says so at once and is laid out for it a
// moment later, so what changes the header in between lays it out again.
TEST_CASE("Main window: the header fits its tools when it changes as the window narrows",
          "[app][start]") {
    const App app;
    const auto* tools = qobject_cast<QQuickItem*>(app.named("toolRow"));
    REQUIRE(tools != nullptr);
    const QQuickItem* header = tools->parentItem();
    REQUIRE(settle([header] { return header->width() == 1400; }));
    const double tall = tools->height();

    app.window->resize(760, 480);
    app.named("songString")->setProperty("compact", false);
    REQUIRE(settle([tools, tall] { return tools->height() < tall; }));
    CHECK(header->height() == tools->y() + tools->height());
}

TEST_CASE("Still watch: still after a moment without input, and never while busy",
          "[app][make-ahead]") {
    StillWatch watch;
    QObject target;
    watch.setProperty("wait", 60);
    settle([] { return false; }, 150);
    CHECK_FALSE(watch.isStill()); // it is not watching

    watch.setProperty("watching", true);
    CHECK_FALSE(watch.isStill());
    REQUIRE(settle([&] { return watch.isStill(); }));

    // A key, and one that a command takes before it is pressed for anything else.
    for (const QEvent::Type type : {QEvent::KeyPress, QEvent::ShortcutOverride}) {
        QKeyEvent press(type, Qt::Key_A, Qt::NoModifier);
        QCoreApplication::sendEvent(&target, &press);
        CHECK_FALSE(watch.isStill());
        REQUIRE(settle([&] { return watch.isStill(); }));
    }

    watch.setProperty("busy", true);
    CHECK_FALSE(watch.isStill());
    settle([] { return false; }, 150);
    CHECK_FALSE(watch.isStill());
    watch.setProperty("busy", false);
    REQUIRE(settle([&] { return watch.isStill(); }));

    watch.setProperty("watching", false);
    CHECK_FALSE(watch.isStill());
}

TEST_CASE("Symbols panel: its key finds the field before the symbols are made",
          "[app][make-ahead]") {
    const App app;
    QObject* loader = app.named("symbolsLoader");
    const QObject* panel = app.named("effectsPanel");
    REQUIRE(loader != nullptr);
    REQUIRE(panel != nullptr);
    REQUIRE(settle([&] { return panel->property("ready").toBool(); }));

    // As when the panel first shows: begun and not finished.
    loader->setProperty("active", false);
    loader->setProperty("asynchronous", true);
    loader->setProperty("active", true);
    REQUIRE_FALSE(panel->property("ready").toBool());
    CHECK_FALSE(loader->property("visible").toBool()); // nor used by halves
    REQUIRE(QMetaObject::invokeMethod(app.window, "findSymbol"));
    REQUIRE(settle([&] {
        const QQuickItem* now = app.window->activeFocusItem();
        return now != nullptr && now->objectName() == QStringLiteral("findSymbol");
    }));
    CHECK(panel->property("ready").toBool());
}

TEST_CASE("Symbols panel: another instrument, or hiding it, makes no symbol again",
          "[app][make-ahead]") {
    const App app;
    ScoreDocument* score = app.documents->current();
    score->addTrack(QStringLiteral("electric-bass"));
    score->showAllTracks();
    REQUIRE(settle([&] { return app.laidOut() && app.heldBy("symbolsLoader") != nullptr; }));
    auto* symbols = app.named("effectsPanel")->findChild<SymbolPanel*>();
    REQUIRE(symbols != nullptr);
    const auto shown = [&] {
        const bool all = symbols->view() == QLatin1String("all");
        auto cards = itemsIn(app, "symbolsLoader", all ? "all-" : "symbol-");
        std::erase_if(cards, [](const QQuickItem* card) { return !card->isVisible(); });
        return cards;
    };
    const auto of = [&](int track) {
        score->focusTrack(track);
        std::vector<QQuickItem*> cards;
        REQUIRE(settle([&] {
            const auto now = shown();
            const bool same = !now.empty() && now == cards;
            cards = now;
            return same;
        }));
        return cards;
    };
    // Those under them may be made meanwhile.
    const auto kept = [](const std::vector<QQuickItem*>& first,
                         const std::vector<QQuickItem*>& now) {
        return std::ranges::all_of(
            first, [&now](QQuickItem* card) { return std::ranges::find(now, card) != now.end(); });
    };
    for (const char* view : {"all", "list", "cards"}) {
        CAPTURE(view);
        symbols->setView(QString::fromLatin1(view));
        const auto guitar = of(0);
        const auto bass = of(1);
        CHECK(guitar != bass);
        CHECK(kept(guitar, of(0)));
        CHECK(kept(bass, of(1)));
    }

    // The page out of sight keeps its cards as the view changes, and the forms
    // of a symbol do not stay open for the other instrument.
    QObject* body = app.heldBy("symbolsLoader");
    std::vector<QPointer<QQuickItem>> out;
    for (QQuickItem* card : of(0)) {
        out.emplace_back(card);
    }
    body->setProperty("unfolded", QStringLiteral("bend"));
    of(1);
    CHECK(body->property("unfolded").toString().isEmpty());
    symbols->setView(QStringLiteral("list"));
    of(1);
    CHECK(std::ranges::none_of(out, [](const auto& card) { return card.isNull(); }));

    // The sign that stands for a symbol with no sample is not made for every
    // card as they hide.
    symbols->setView(QStringLiteral("cards"));
    const std::vector<QQuickItem*> cards = of(1);
    const auto parts = [&cards] {
        std::vector<QQuickItem*> found;
        for (const QQuickItem* card : cards) {
            collect(card, QString(), found);
        }
        return found.size();
    };
    const std::size_t before = parts();
    app.panels->hide(QStringLiteral("note-effects"));
    CHECK(settle([&] { return shown().empty(); }));
    CHECK(parts() == before);
}

TEST_CASE("Side panels: one is not laid out for the width of another", "[app][make-ahead]") {
    const App app;
    auto* symbols = qobject_cast<QQuickItem*>(app.named("effectsPanel"));
    REQUIRE(symbols != nullptr);
    REQUIRE(settle([&] { return symbols->isVisible() && symbols->width() > 0; }));
    int widths = 0;
    QObject::connect(symbols, &QQuickItem::widthChanged, app.window, [&widths] { ++widths; });
    app.panels->show(QStringLiteral("sight"));
    REQUIRE(settle([&] { return app.heldBy("sightPaneLoader") != nullptr; }));
    const auto* sight = qobject_cast<QQuickItem*>(app.heldBy("sightPaneLoader"));
    CHECK(sight->isVisible());
    CHECK_FALSE(symbols->isVisible());
    CHECK(sight->width() == app.panels->left()->width());
    CHECK(sight->width() != symbols->width());
    app.panels->show(QStringLiteral("note-effects"));
    REQUIRE(settle([&] { return symbols->isVisible(); }));
    CHECK(widths == 0);
    CHECK(symbols->width() == app.panels->left()->width());
}

TEST_CASE("Chat: its panel is kept closed, and closing it ends the conversation", "[app][chat]") {
    const App app;
    app.panels->show(QStringLiteral("chat"));
    REQUIRE(settle([&] { return app.heldBy("chatPaneLoader") != nullptr; }));
    const QPointer<QQuickItem> pane = qobject_cast<QQuickItem*>(app.heldBy("chatPaneLoader"));
    REQUIRE(settle([&] { return pane->isVisible(); }));
    auto* controller = app.window->findChild<ChatController*>(QStringLiteral("chatController"));
    REQUIRE(controller != nullptr);
    auto* log = static_cast<ChatLog*>(controller->messages());
    log->isolate(app.dir.filePath(QStringLiteral("chat")));
    log->append(QStringLiteral("notice"), QStringLiteral("Said before it closed"));
    REQUIRE(log->rowCount() == 1);
    const auto* history = pane->findChild<QObject*>(QStringLiteral("chatHistory"));
    REQUIRE(history != nullptr);
    REQUIRE(QMetaObject::invokeMethod(pane.data(), "run",
                                      Q_ARG(QString, QStringLiteral("chat.history"))));
    REQUIRE(settle([&] { return history->property("opened").toBool(); }));

    app.panels->hide(QStringLiteral("chat"));
    REQUIRE(settle([&] { return pane.isNull() || !pane->isVisible(); }));
    REQUIRE_FALSE(pane.isNull());
    CHECK(log->rowCount() == 0);
    CHECK_FALSE(controller->busy());
    CHECK(settle([&] { return !history->property("visible").toBool(); }));

    app.panels->show(QStringLiteral("chat"));
    REQUIRE(settle([&] { return pane->isVisible(); }));
    CHECK(app.heldBy("chatPaneLoader") == pane.data());
}
