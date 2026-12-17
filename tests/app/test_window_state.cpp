// SPDX-License-Identifier: AGPL-3.0-or-later
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QRect>
#include <QSettings>
#include <QTemporaryDir>
#include <QWindow>
#include <catch2/catch_test_macros.hpp>
#include <window_state.hpp>

#include <array>
#include <functional>

using ghostnote::app::WindowState;

namespace {

// Runs the event loop until `done` holds, for at most two seconds.
bool waitFor(const std::function<bool()>& done) {
    QElapsedTimer clock;
    clock.start();
    while (!done() && clock.elapsed() < 2000) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    return done();
}

} // namespace

TEST_CASE("Window state: nothing is read or written until it remembers", "[app][window]") {
    const QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const QString file = dir.filePath(QStringLiteral("settings.ini"));
    WindowState state;
    state.setSettingsFile(file);
    // The window as it first opens.
    CHECK(state.panels().isEmpty());
    CHECK(state.property("interfaceScale").toInt() == 100);
    CHECK(state.zoomFit() == QStringLiteral("page"));
    CHECK(state.appearance() == QStringLiteral("system"));
    CHECK(state.lightTheme().isEmpty());
    CHECK(state.darkTheme().isEmpty());
    CHECK(state.lightThemePage().isEmpty());
    CHECK(state.darkThemePage().isEmpty());
    CHECK_FALSE(state.continuous());
    CHECK_FALSE(state.layoutMarks());
    CHECK(state.tracksRowHeight() == WindowState::kTracksRowHeight);
    CHECK(state.secondDigit() == 700);
    CHECK(state.lowerPanelHeight() == WindowState::kLowerPanelHeight);
    CHECK_FALSE(state.property("lowerPanelFullWidth").toBool());
    CHECK(state.lowerLanes().isEmpty());
    CHECK(state.lowerEffect().isEmpty());
    CHECK_FALSE(state.geometry().isValid());

    state.setProperty("panels", QStringLiteral("{}"));
    state.save();
    CHECK_FALSE(QFile::exists(file));

    // A first start finds nothing kept, and changes nothing.
    state.setRemember(true);
    CHECK_FALSE(state.restored());
    CHECK(state.panels() == QStringLiteral("{}"));
    CHECK_FALSE(state.geometry().isValid());
}

TEST_CASE("Window state: the panels, the zoom, the page and the view come back", "[app][window]") {
    const QTemporaryDir dir;
    const QString file = dir.filePath(QStringLiteral("settings.ini"));
    {
        WindowState state;
        state.setSettingsFile(file);
        state.setRemember(true);
        state.setProperty("panels", QStringLiteral(R"({"windows":["tuner"]})"));
        state.setZoomFit(QString());
        state.setProperty("zoom", 1.75);
        REQUIRE(state.setProperty("interfaceScale", 120));
        state.setAppearance(QStringLiteral("dark"));
        state.setProperty("lightTheme", QStringLiteral("sepia"));
        state.setProperty("darkTheme", QStringLiteral("high-contrast"));
        state.setProperty("lightThemePage", QStringLiteral("black"));
        state.setProperty("darkThemePage", QStringLiteral("white"));
        state.setProperty("continuous", true);
        state.setProperty("layoutMarks", true);
        state.setProperty("tracksRowHeight", 58);
        state.setProperty("secondDigit", 0);
        state.setProperty("lowerPanelHeight", 420);
        state.setProperty("lowerPanelFullWidth", true);
        state.setProperty("lowerLanes", QStringLiteral("notes 1 150,pan 1 80"));
        state.setProperty("lowerEffect", QStringLiteral("master:4"));
        state.save();
    }
    WindowState next;
    next.setSettingsFile(file);
    next.setRemember(true);
    CHECK(next.restored());
    CHECK(next.panels() == QStringLiteral(R"({"windows":["tuner"]})"));
    CHECK(next.zoomFit().isEmpty());
    CHECK(next.zoom() == 1.75);
    CHECK(next.property("interfaceScale").toInt() == 120);
    CHECK(next.appearance() == QStringLiteral("dark"));
    CHECK(next.lightTheme() == QStringLiteral("sepia"));
    CHECK(next.darkTheme() == QStringLiteral("high-contrast"));
    CHECK(next.lightThemePage() == QStringLiteral("black"));
    CHECK(next.darkThemePage() == QStringLiteral("white"));
    CHECK(next.continuous());
    CHECK(next.layoutMarks());
    CHECK(next.tracksRowHeight() == 58);
    CHECK(next.secondDigit() == 0);
    CHECK(next.lowerPanelHeight() == 420);
    CHECK(next.property("lowerPanelFullWidth").toBool());
    CHECK(next.lowerLanes() == QStringLiteral("notes 1 150,pan 1 80"));
    CHECK(next.lowerEffect() == QStringLiteral("master:4"));
}

TEST_CASE("Window state: the zoom follows only what it knows", "[app][window]") {
    const QTemporaryDir dir;
    const QString file = dir.filePath(QStringLiteral("settings.ini"));
    WindowState state;
    state.setZoomFit(QStringLiteral("width"));
    state.setZoomFit(QStringLiteral("sideways"));
    CHECK(state.zoomFit() == QStringLiteral("width"));
    state.setAppearance(QStringLiteral("light"));
    state.setAppearance(QStringLiteral("dim"));
    CHECK(state.appearance() == QStringLiteral("light"));

    // A value it does not know, read back, is the default.
    {
        QSettings settings(file, QSettings::IniFormat);
        settings.setValue(QStringLiteral("window/appearance"), QStringLiteral("dim"));
        settings.setValue(QStringLiteral("window/zoomFit"), QStringLiteral("sideways"));
        settings.setValue(QStringLiteral("window/secondDigit"), 900);
        settings.setValue(QStringLiteral("window/interfaceScale"), 999);
        settings.setValue(QStringLiteral("window/lowerPanelHeight"), 20);
        settings.setValue(QStringLiteral("window/tracksRowHeight"), 5);
    }
    WindowState read;
    read.setSettingsFile(file);
    read.setRemember(true);
    CHECK(read.property("interfaceScale").toInt() == 100);
    CHECK(read.zoomFit() == QStringLiteral("page"));
    CHECK(read.appearance() == QStringLiteral("system"));
    CHECK(read.secondDigit() == 700);                            // a time the menu does not offer
    CHECK(read.lowerPanelHeight() == WindowState::kLowestPanel); // no lower than it can be
    CHECK(read.tracksRowHeight() == WindowState::kMinTracksRowHeight);
}

TEST_CASE("Window state: the dark page turned off is the white page in the dark themes",
          "[app][window]") {
    const QTemporaryDir dir;
    const auto readBack = [&dir](const QString& name, const QVariant& darkPage) {
        const QString file = dir.filePath(name);
        {
            QSettings settings(file, QSettings::IniFormat);
            settings.setValue(QStringLiteral("window/zoom"), 1.0);
            if (darkPage.isValid()) {
                settings.setValue(QStringLiteral("window/darkPage"), darkPage);
            }
        }
        WindowState state;
        state.setSettingsFile(file);
        state.setRemember(true);
        return state.darkThemePage();
    };
    // As it was kept before the pages (ADR-0114, ADR-0289).
    CHECK(readBack(QStringLiteral("off.ini"), false) == QStringLiteral("white"));
    CHECK(readBack(QStringLiteral("on.ini"), true).isEmpty());
    CHECK(readBack(QStringLiteral("none.ini"), QVariant()).isEmpty());

    // Kept again, the page is kept and the dark page is gone.
    const QString file = dir.filePath(QStringLiteral("again.ini"));
    {
        QSettings settings(file, QSettings::IniFormat);
        settings.setValue(QStringLiteral("window/darkPage"), false);
    }
    {
        WindowState state;
        state.setSettingsFile(file);
        state.setRemember(true);
        state.save();
    }
    const QSettings settings(file, QSettings::IniFormat);
    CHECK(settings.value(QStringLiteral("window/darkThemePage")) == QStringLiteral("white"));
    CHECK_FALSE(settings.contains(QStringLiteral("window/darkPage")));
}

TEST_CASE("Window state: the window opens where it was, at its size", "[app][window]") {
    const QTemporaryDir dir;
    const QString file = dir.filePath(QStringLiteral("settings.ini"));
    const QRect kept(30, 40, 400, 300);
    {
        QWindow window;
        WindowState state;
        state.setSettingsFile(file);
        state.setAppWindow(&window);
        state.setRemember(true);
        window.setGeometry(kept);
        window.show();
        // Kept once it has settled.
        REQUIRE(waitFor([&] { return state.geometry() == kept; }));
        CHECK_FALSE(state.maximized());
        state.save();
    }
    QWindow window;
    WindowState state;
    state.setSettingsFile(file);
    state.setAppWindow(&window);
    state.setRemember(true);
    CHECK(window.geometry() == kept);
}

TEST_CASE("Window state: a maximized window keeps the place it had before", "[app][window]") {
    const QTemporaryDir dir;
    const QString file = dir.filePath(QStringLiteral("settings.ini"));
    const QRect kept(20, 30, 360, 240);
    {
        QWindow window;
        WindowState state;
        state.setSettingsFile(file);
        state.setAppWindow(&window);
        state.setRemember(true);
        window.setGeometry(kept);
        window.show();
        REQUIRE(waitFor([&] { return state.geometry() == kept; }));
        window.showMaximized();
        REQUIRE(waitFor([&] { return state.maximized(); }));
        // The maximized size never replaces the window's own.
        QElapsedTimer clock;
        clock.start();
        while (clock.elapsed() < 2 * WindowState::kSettleMilliseconds) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        }
        CHECK(state.geometry() == kept);
        state.save();
    }
    WindowState next;
    next.setSettingsFile(file);
    next.setRemember(true);
    CHECK(next.maximized());
    CHECK(next.geometry() == kept);
}

TEST_CASE("Window state: a window goes back onto the screens there are", "[app][window]") {
    // Two screens side by side, the primary one first, each without its task bar.
    const std::array screens{QRect(0, 0, 1920, 1040), QRect(1920, 0, 1280, 984)};

    // Nothing kept: the system places it.
    CHECK_FALSE(WindowState::placed(QRect(), screens).isValid());
    CHECK_FALSE(WindowState::placed(QRect(0, 0, 800, 600), {}).isValid());

    // On a screen, or across both, it stays where it was.
    CHECK(WindowState::placed(QRect(100, 80, 1200, 800), screens) == QRect(100, 80, 1200, 800));
    CHECK(WindowState::placed(QRect(1500, 100, 900, 700), screens) == QRect(1500, 100, 900, 700));

    // On a screen that is gone, it opens on the primary one, at its size.
    QRect place = WindowState::placed(QRect(4000, 200, 1000, 700), screens);
    CHECK(place.size() == QSize(1000, 700));
    CHECK(place.center() == screens[0].center());

    // Hanging off the screen it is mostly on, it opens in the middle of it.
    place = WindowState::placed(QRect(2800, 500, 1000, 700), screens);
    CHECK(place.size() == QSize(1000, 700));
    CHECK(place.center() == screens[1].center());

    // Larger than its screen now is, it shrinks to leave room for its frame.
    place = WindowState::placed(QRect(1920, 0, 2560, 1400), screens);
    CHECK(place.size() == screens[1].size() - WindowState::kFrameRoom);
    CHECK(screens[1].contains(place));
}

TEST_CASE("Window state: dimInactiveVoices defaults on and persists", "[app][window]") {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const QString file = dir.filePath(QStringLiteral("settings.ini"));
    {
        WindowState state;
        state.setSettingsFile(file);
        state.setRemember(true);
        CHECK(state.dimInactiveVoices());
        state.setProperty("dimInactiveVoices", false);
        state.save();
    }
    WindowState next;
    next.setSettingsFile(file);
    next.setRemember(true);
    CHECK_FALSE(next.dimInactiveVoices());
}

TEST_CASE("Window state: a value set while the window is open is announced alone and kept",
          "[app][window]") {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const QString file = dir.filePath(QStringLiteral("settings.ini"));
    int own = 0;
    int others = 0;
    {
        WindowState state;
        state.setSettingsFile(file);
        state.setRemember(true);
        QObject::connect(&state, &WindowState::continuousChanged, [&own] { ++own; });
        QObject::connect(&state, &WindowState::stateChanged, [&others] { ++others; });

        state.setContinuous(true);
        state.setContinuous(true); // no change, no signal
        CHECK(own == 1);
        // The zoom moving each frame must not wake what shows these values.
        state.setProperty("zoom", 1.2);
        state.setProperty("zoom", 1.3);
        CHECK(own == 1);
        CHECK(others == 2);

        state.setLowerPanelHeight(333);
        state.setLayoutMarks(true);
        state.setSecondDigit(1500);
        state.setDimInactiveVoices(false);
        CHECK(others == 2);
        state.save();
    }
    WindowState next;
    next.setSettingsFile(file);
    next.setRemember(true);
    CHECK(next.continuous());
    CHECK(next.lowerPanelHeight() == 333);
    CHECK(next.layoutMarks());
    CHECK(next.secondDigit() == 1500);
    CHECK_FALSE(next.dimInactiveVoices());
}

TEST_CASE("Window state: tracksRowHeight defaults compact, saves, and migrates both compact "
          "toggle values",
          "[app][window][tracks]") {
    const QTemporaryDir dir;
    REQUIRE(dir.isValid());

    const auto readMigrated = [&dir](const QString& name, const QVariant& compact,
                                     const QVariant& explicitHeight = QVariant()) {
        const QString file = dir.filePath(name);
        {
            QSettings settings(file, QSettings::IniFormat);
            settings.setValue(QStringLiteral("window/zoom"), 1.0);
            if (compact.isValid()) {
                settings.setValue(QStringLiteral("window/tracksCompact"), compact);
            }
            if (explicitHeight.isValid()) {
                settings.setValue(QStringLiteral("window/tracksRowHeight"), explicitHeight);
            }
        }
        WindowState state;
        state.setSettingsFile(file);
        state.setRemember(true);
        return state.tracksRowHeight();
    };

    // Clean profile: compact default.
    CHECK(readMigrated(QStringLiteral("clean.ini"), QVariant()) == WindowState::kTracksRowHeight);
    // Both legacy compact toggle values migrate cleanly when no explicit height was saved.
    CHECK(readMigrated(QStringLiteral("compact_on.ini"), true) == WindowState::kTracksRowHeight);
    CHECK(readMigrated(QStringLiteral("compact_off.ini"), false) ==
          WindowState::kExpandedTracksRowHeight);
    // Explicit row height wins over legacy toggle and clamps to [min, max].
    CHECK(readMigrated(QStringLiteral("explicit.ini"), true, 72) == 72);
    CHECK(readMigrated(QStringLiteral("too_tall.ini"), QVariant(), 999) ==
          WindowState::kMaxTracksRowHeight);

    // Saving persists tracksRowHeight and removes the old tracksCompact key.
    for (const bool oldCompact : {true, false}) {
        const QString file = dir.filePath(oldCompact ? QStringLiteral("save_true.ini")
                                                     : QStringLiteral("save_false.ini"));
        {
            QSettings settings(file, QSettings::IniFormat);
            settings.setValue(QStringLiteral("window/tracksCompact"), oldCompact);
        }
        {
            WindowState state;
            state.setSettingsFile(file);
            state.setRemember(true);
            state.save();
        }
        const QSettings saved(file, QSettings::IniFormat);
        const int expected =
            oldCompact ? WindowState::kTracksRowHeight : WindowState::kExpandedTracksRowHeight;
        CHECK(saved.value(QStringLiteral("window/tracksRowHeight")).toInt() == expected);
        CHECK_FALSE(saved.contains(QStringLiteral("window/tracksCompact")));
    }

    // Setter clamps and emits tracksRowHeightChanged alone.
    const QString signalFile = dir.filePath(QStringLiteral("signals.ini"));
    WindowState state;
    state.setSettingsFile(signalFile);
    state.setRemember(true);
    int own = 0;
    int others = 0;
    QObject::connect(&state, &WindowState::tracksRowHeightChanged, [&own] { ++own; });
    QObject::connect(&state, &WindowState::stateChanged, [&others] { ++others; });
    state.setTracksRowHeight(WindowState::kMinTracksRowHeight - 10);
    CHECK(state.tracksRowHeight() == WindowState::kMinTracksRowHeight);
    state.setTracksRowHeight(WindowState::kMaxTracksRowHeight + 50);
    CHECK(state.tracksRowHeight() == WindowState::kMaxTracksRowHeight);
    CHECK(own == 2);
    CHECK(others == 0);
}
