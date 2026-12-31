// SPDX-License-Identifier: AGPL-3.0-or-later
#include <QByteArray>
#include <QCommandLineParser>
#include <QDir>
#include <QFile>
#include <QIODevice>
#include <QMessageLogContext>
#include <QRegularExpression>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QVariant>
#include <QVariantMap>
#include <QtGlobal>
#include <catch2/catch_test_macros.hpp>
#include <command_line.hpp>
#include <themes.hpp>

#include <expected>
#include <initializer_list>
#include <vector>

using ghostnote::app::CommandLine;
using ghostnote::app::SmokeCheck;
using ghostnote::app::StartupOptions;

namespace {

QStringList* parserWarnings = nullptr;

void keepWarning(QtMsgType /*type*/, const QMessageLogContext& /*context*/,
                 const QString& message) {
    if (parserWarnings != nullptr) {
        parserWarnings->append(message);
    }
}

const QDir& current() {
    static const QDir folder(QStringLiteral("/songs"));
    return folder;
}

QString inCurrent(const char* name) {
    return current().absoluteFilePath(QString::fromUtf8(name));
}

// Reads the arguments as the app does, from a folder of songs and with an
// application folder that has no sound of its own. An option read that was
// never declared would be a warning of the parser's.
std::expected<CommandLine, QString>
read(std::initializer_list<const char*> arguments,
     const QString& applicationFolder = QStringLiteral("/nowhere/ghostnote")) {
    QCommandLineParser parser;
    ghostnote::app::declareOptions(parser);
    QStringList list{QStringLiteral("ghostnote")};
    for (const char* argument : arguments) {
        list.append(QString::fromUtf8(argument));
    }
    REQUIRE(parser.parse(list));
    QStringList warnings;
    parserWarnings = &warnings;
    const QtMessageHandler previous = qInstallMessageHandler(keepWarning);
    auto line = ghostnote::app::readCommandLine(parser, current(), applicationFolder);
    qInstallMessageHandler(previous);
    parserWarnings = nullptr;
    CHECK(warnings.isEmpty());
    return line;
}

QString error(std::initializer_list<const char*> arguments) {
    const auto line = read(arguments);
    REQUIRE_FALSE(line.has_value());
    return line.error();
}

StartupOptions startup(std::initializer_list<const char*> arguments) {
    const auto line = read(arguments);
    INFO((line ? QString() : line.error()).toStdString());
    REQUIRE(line.has_value());
    return line->startup;
}

QString listed(const QStringList& names) {
    return names.mid(0, names.size() - 1).join(QStringLiteral(", ")) + QStringLiteral(" or ") +
           names.back();
}

} // namespace

TEST_CASE("The files named open each in a song, the first as the window loads",
          "[app][command line]") {
    const StartupOptions options = startup({"a.gp", "sub/b.gpx"});
    CHECK(options.files == QList<QUrl>{QUrl::fromLocalFile(inCurrent("a.gp")),
                                       QUrl::fromLocalFile(inCurrent("sub/b.gpx"))});
    CHECK(options.file == options.files.front());
    CHECK(startup({}).file.isEmpty());
}

TEST_CASE("The track and the view shown are named by --track and --view", "[app][command line]") {
    CHECK(startup({"--track", "2"}).track == 1);
    CHECK(startup({"--track=all"}).track == StartupOptions::kAllTracks);
    CHECK_FALSE(startup({}).track.has_value());
    for (const char* wrong : {"0", "two", "-1"}) {
        CHECK(error({"--track", wrong}) ==
              QStringLiteral("--track takes a track number from 1, or \"all\""));
    }
    using ghostnote::notation::TrackView;
    CHECK(startup({"--view", "notation"}).view == TrackView::Standard);
    CHECK(startup({"--view", "tab"}).view == TrackView::Tablature);
    CHECK(startup({"--view", "both"}).view == TrackView::Both);
    CHECK(error({"--view", "staff"}) == QStringLiteral("--view takes notation, tab or both"));
}

TEST_CASE("Numbers on the command line are checked against their ranges", "[app][command line]") {
    CHECK(startup({"--seek", "12.5"}).seek == 12.5);
    CHECK(error({"--seek", "-1"}) == QStringLiteral("--seek takes a number of seconds"));
    CHECK(startup({"--hold", "3600"}).hold == 3600.0);
    for (const char* wrong : {"0", "3601", "long"}) {
        CHECK(error({"--hold", wrong}) ==
              QStringLiteral("--hold takes a number of seconds, up to 3600"));
    }
    CHECK(startup({"--type-notes", "5"}).typeNotes == 5);
    CHECK(error({"--type-notes", "0"}) ==
          QStringLiteral("--type-notes takes a count from 1 to 10000"));
    CHECK(error({"--cycles", "10001", "a.gp"}) ==
          QStringLiteral("--cycles takes a count from 1 to 10000"));
    CHECK(startup({"--size", "760x480"}).size == QSize(760, 480));
    for (const char* wrong : {"760", "0x480", "760x", "axb"}) {
        CHECK(error({"--size", wrong}) ==
              QStringLiteral("--size takes a width and a height, as 1280x860"));
    }
}

TEST_CASE("The cycles open the files themselves, one at a time", "[app][command line]") {
    const StartupOptions options = startup({"--cycles", "3", "a.gp", "b.gp"});
    CHECK(options.cycles == 3);
    CHECK(options.cycleFiles.size() == 2);
    CHECK(options.files.isEmpty());
    CHECK(options.file.isEmpty());
    CHECK(options.checking());
    CHECK(error({"--cycles", "3"}) == QStringLiteral("--cycles needs the files to open"));
}

TEST_CASE("What measures playback and the minimised window needs a check to measure in",
          "[app][command line]") {
    const StartupOptions options =
        startup({"--hold", "1", "--play", "--stop-after", "0.3", "--minimised"});
    CHECK(options.stopAfter == 0.3);
    CHECK(options.minimised);
    CHECK(startup({"--type-notes", "5", "--minimised", "a.gp"}).minimised);
    CHECK(error({"--hold", "1", "--stop-after", "0.3"}) ==
          QStringLiteral("--stop-after takes a number of seconds, up to 3600, with --play"));
    // Without a check the window never got to them, and nothing said so.
    CHECK(error({"--play", "--stop-after", "0.3"}) ==
          QStringLiteral("--stop-after is for measuring, with --hold, --type-notes, --cycles, "
                         "--screenshot or --smoke-test"));
    CHECK(error({"--minimised", "a.gp"}) ==
          QStringLiteral("--minimised is for measuring, with --hold, --type-notes, --cycles, "
                         "--screenshot or --smoke-test"));
}

TEST_CASE("A check is what quits by itself", "[app][command line]") {
    CHECK_FALSE(startup({"a.gp", "--play", "--view", "tab"}).checking());
    CHECK(startup({"--smoke-test"}).checking());
    CHECK(startup({"--screenshot", "shot.png"}).checking());
    CHECK(startup({"--hold", "1"}).checking());
    CHECK(startup({"--type-notes", "1"}).checking());
    CHECK(startup({"--screenshot", "shot.png"}).screenshot == QStringLiteral("shot.png"));
}

TEST_CASE("The smoke test's checks without a file go one at a time", "[app][command line]") {
    CHECK(startup({"--smoke-test"}).smokeCheck == SmokeCheck::NewSong);
    CHECK(startup({"--smoke-test", "--hold-still"}).smokeCheck == SmokeCheck::HoldStill);
    CHECK(startup({"--smoke-test", "--follow", "--size", "760x480"}).smokeCheck ==
          SmokeCheck::Follow);
    const StartupOptions updates = startup({"--smoke-test", "--updates-from", "answers"});
    CHECK(updates.smokeCheck == SmokeCheck::Updates);
    CHECK(updates.updatesFrom == inCurrent("answers"));
    const StartupOptions crash =
        startup({"--smoke-test", "--recovery-folder", "copies", "--crash-after-recovery-copy"});
    CHECK(crash.smokeCheck == SmokeCheck::CrashAfterRecoveryCopy);
    CHECK(crash.recoveryFolder == inCurrent("copies"));
    CHECK(startup({"--smoke-test", "--recovery-folder", "copies"}).smokeCheck ==
          SmokeCheck::Recover);
    CHECK(startup({"--smoke-test", "--window-state", "state.ini"}).smokeCheck ==
          SmokeCheck::WindowState);

    // The folder and the file are where the app keeps things, with or
    // without a check of a song.
    CHECK(startup({"--recovery-folder", "copies"}).recoveryFolder == inCurrent("copies"));
    CHECK(startup({"--smoke-test", "a.gp", "--window-state", "state.ini"}).windowState ==
          inCurrent("state.ini"));

    // Before, each of these was left out without a word, or the first of two
    // checks ran in place of the other.
    CHECK(error({"--hold-still"}) == QStringLiteral("--hold-still is a check of --smoke-test"));
    CHECK(error({"--follow", "a.gp"}) == QStringLiteral("--follow is a check of --smoke-test"));
    CHECK(error({"--updates-from", "answers"}) ==
          QStringLiteral("--updates-from is a check of --smoke-test"));
    CHECK(error({"--smoke-test", "--hold-still", "a.gp"}) ==
          QStringLiteral("--hold-still checks a song of its own: name no file"));
    CHECK(error({"--smoke-test", "--crash-after-recovery-copy"}) ==
          QStringLiteral("--crash-after-recovery-copy needs --recovery-folder"));
    CHECK(error({"--smoke-test", "--hold-still", "--follow"}) ==
          QStringLiteral("--hold-still and --follow are checks of their own: give one at a time"));
    CHECK(error({"--smoke-test", "--recovery-folder", "copies", "--window-state", "state.ini"}) ==
          QStringLiteral(
              "--recovery-folder and --window-state are checks of their own: give one at a time"));
    CHECK(error({"--smoke-test", "--window-state", "state.ini", "--hold-still"}) ==
          QStringLiteral(
              "--hold-still and --window-state are checks of their own: give one at a time"));
}

TEST_CASE("Chat measurements need a hold and a song", "[app][command line]") {
    for (const char* mode : {"closed", "open", "turn"}) {
        CHECK(startup({"--hold", "1", "--chat-check", mode, "song.ghost"}).chatCheck ==
              QString::fromLatin1(mode));
        CHECK_FALSE(read({"--chat-check", mode, "song.ghost"}).has_value());
        CHECK_FALSE(read({"--hold", "1", "--chat-check", mode}).has_value());
    }
    CHECK_FALSE(read({"--hold", "1", "--chat-check", "remote", "song.ghost"}).has_value());
}

TEST_CASE("The menus --menu opens are one list, which the help names", "[app][command line]") {
    const QStringList& menus = ghostnote::app::menuNames();
    CHECK(menus.join(' ') == QStringLiteral("file edit view note measure track layout sound help"));
    for (const QString& menu : menus) {
        const QByteArray name = menu.toUtf8();
        CHECK(startup({"--menu", name.constData()}).menu == menu);
    }
    CHECK(error({"--menu", "loops"}) == QStringLiteral("--menu takes ") + listed(menus));
    QCommandLineParser parser;
    ghostnote::app::declareOptions(parser);
    CHECK(parser.helpText().simplified().contains(QStringLiteral("Open a menu at start: ") +
                                                  listed(menus)));
}

TEST_CASE("The theme --theme shows is one there is, by its id", "[app][command line]") {
    QStringList ids;
    for (const ghostnote::app::Theme& theme : ghostnote::app::Themes::all()) {
        ids.append(theme.id);
    }
    CHECK(startup({}).theme.isEmpty());
    CHECK(startup({"--theme", "high-contrast"}).theme == QStringLiteral("high-contrast"));
    CHECK(error({"--theme", "dim"}) == QStringLiteral("--theme takes ") + listed(ids));
    const auto line = read({"--theme=sepia"});
    REQUIRE(line.has_value());
    CHECK(line->windowProperties(QString()).value(QStringLiteral("initialTheme")) ==
          QVariant(QStringLiteral("sepia")));
    // A theme alone needs no hand once the window has loaded.
    CHECK_FALSE(line->drivesWindow());
}

TEST_CASE("The window gets the panels and the sound the command line names",
          "[app][command line]") {
    const auto line = read({"a.gp",
                            "--tuner",
                            "--song-pane",
                            "--measure",
                            "--lyrics",
                            "--mix",
                            "--layout-settings",
                            "--tuning",
                            "--effects",
                            "--commands",
                            "--menu",
                            "view",
                            "--soundfont",
                            "font.sf2",
                            "--guitar-sfz",
                            "guitar.sfz",
                            "--bass-sfz",
                            "bass.sfz",
                            "--drum-sfz",
                            "kit.sfz",
                            "--window-state",
                            "state.ini"});
    REQUIRE(line.has_value());
    const QVariantMap properties = line->windowProperties(QStringLiteral("/copies"));
    for (const char* panel : {"showTuner", "showSongPane", "showMeasure", "showLyrics", "showMix",
                              "showLayoutSettings", "showTuning", "showEffects", "showCommands"}) {
        INFO(panel);
        CHECK(properties.value(QString::fromUtf8(panel)) == QVariant(true));
    }
    CHECK(properties.value(QStringLiteral("showMenu")) == QVariant(QStringLiteral("view")));
    CHECK(properties.value(QStringLiteral("initialFiles")).value<QList<QUrl>>() ==
          line->startup.files);
    CHECK(properties.value(QStringLiteral("initialSoundFont")) == QVariant(inCurrent("font.sf2")));
    CHECK(properties.value(QStringLiteral("initialGuitarSfz")) ==
          QVariant(inCurrent("guitar.sfz")));
    CHECK(properties.value(QStringLiteral("initialBassSfz")) == QVariant(inCurrent("bass.sfz")));
    CHECK(properties.value(QStringLiteral("initialDrumSfz")) == QVariant(inCurrent("kit.sfz")));
    CHECK(properties.value(QStringLiteral("recoveryFolder")) ==
          QVariant(QStringLiteral("/copies")));
    CHECK(properties.value(QStringLiteral("windowStateFile")) == QVariant(inCurrent("state.ini")));
    CHECK(properties.value(QStringLiteral("rememberSettings")) == QVariant(true));
    CHECK(line->startup.tuner);

    const auto plain = read({});
    REQUIRE(plain.has_value());
    const QVariantMap none = plain->windowProperties(QString());
    CHECK(none.value(QStringLiteral("showTuner")) == QVariant(false));
    CHECK(none.value(QStringLiteral("showMenu")) == QVariant(QString()));
}

TEST_CASE("A check keeps the person's settings unless it is given its own", "[app][command line]") {
    const auto remembers = [](std::initializer_list<const char*> arguments) {
        const auto line = read(arguments);
        REQUIRE(line.has_value());
        return line->windowProperties(QString()).value(QStringLiteral("rememberSettings")).toBool();
    };
    CHECK(remembers({}));
    CHECK_FALSE(remembers({"--smoke-test"}));
    CHECK_FALSE(remembers({"--hold", "1"}));
    CHECK(remembers({"--hold", "1", "--settings", "measured"}));
    const auto line = read({"--hold", "1", "--settings", "measured"});
    REQUIRE(line.has_value());
    CHECK(line->settingsFolder == inCurrent("measured"));
    CHECK(read({})->settingsFolder.isEmpty());
}

TEST_CASE("The window is driven only for what needs a hand once it has loaded",
          "[app][command line]") {
    const auto drives = [](std::initializer_list<const char*> arguments) {
        const auto line = read(arguments);
        REQUIRE(line.has_value());
        return line->drivesWindow();
    };
    CHECK_FALSE(drives({}));
    CHECK_FALSE(drives({"a.gp", "b.gp"}));
    CHECK_FALSE(drives({"--tuner", "--menu", "view", "--effects"}));
    CHECK(drives({"--smoke-test"}));
    CHECK(drives({"--track", "1"}));
    CHECK(drives({"--view", "tab"}));
    CHECK(drives({"--seek", "1"}));
    CHECK(drives({"--continuous"}));
    CHECK(drives({"--lower-panel"}));
    CHECK(drives({"--every-view"}));
    CHECK(drives({"--size", "760x480"}));
    CHECK(drives({"--play"}));
    CHECK(drives({"--hold", "1"}));
}

TEST_CASE("The sound that comes with Ghostnote is named only where there is one",
          "[app][command line]") {
    CHECK(error({"--included-soundfont"}) ==
          QStringLiteral("no SoundFont comes with this build of Ghostnote"));
    CHECK(error({"--included-guitar-sfz"}) ==
          QStringLiteral("no guitar SFZ instrument comes with this build of Ghostnote"));
    CHECK(startup({"--soundfont", "font.sf2"}).soundFont == inCurrent("font.sf2"));
}

TEST_CASE("Before the application exists, options are read in both their forms",
          "[app][command line]") {
    const auto early = [](std::initializer_list<const char*> arguments) {
        std::vector<const char*> argv{"ghostnote"};
        argv.insert(argv.end(), arguments);
        return ghostnote::app::readEarlyArguments(static_cast<int>(argv.size()), argv.data());
    };
    CHECK_FALSE(early({}).renderOnGuiThread);
    CHECK_FALSE(early({"a.gp", "--tuner"}).renderOnGuiThread);
    CHECK(early({"--smoke-test"}).renderOnGuiThread);
    CHECK(early({"a.gp", "--screenshot", "shot.png"}).renderOnGuiThread);
    // Given with its value after "=", a screenshot rendered on a thread of its
    // own, whose animations stall without a screen.
    CHECK(early({"--screenshot=shot.png"}).renderOnGuiThread);
    CHECK_FALSE(early({}).language.has_value());
    CHECK(early({"--language", "es"}).language == QStringLiteral("es"));
    CHECK(early({"--language=en", "a.gp"}).language == QStringLiteral("en"));
    CHECK_FALSE(early({"a.gp"}).settingsFolder.has_value());
    CHECK(early({"--settings", "mine"}).settingsFolder == QStringLiteral("mine"));
    CHECK(early({"--settings=mine", "--tuner"}).settingsFolder == QStringLiteral("mine"));
}

TEST_CASE("Every option the app declares is in the summary of its README", "[app][command line]") {
    QCommandLineParser parser;
    ghostnote::app::declareOptions(parser);
    static const QRegularExpression declared(
        QStringLiteral(R"(^\s+(?:-\S+, )*--([a-z][a-z0-9-]*))"),
        QRegularExpression::MultilineOption);
    // Qt's own: --help, --help-all and --version.
    const QStringList qts{QStringLiteral("help"), QStringLiteral("help-all"),
                          QStringLiteral("version")};
    QStringList options;
    for (auto found = declared.globalMatch(parser.helpText()); found.hasNext();) {
        const QString option = found.next().captured(1);
        if (!qts.contains(option)) {
            options.append(option);
        }
    }
    CHECK(options.contains(QStringLiteral("track")));
    CHECK(options.contains(QStringLiteral("settings")));

    // The block that opens the README's section "Command line".
    QFile file(QStringLiteral(GHOSTNOTE_APP_README));
    REQUIRE(file.open(QIODevice::ReadOnly | QIODevice::Text));
    const QString readme = QString::fromUtf8(file.readAll());
    const qsizetype section = readme.indexOf(QStringLiteral("\n## Command line\n"));
    REQUIRE(section >= 0);
    const qsizetype start = readme.indexOf(QStringLiteral("```\n"), section);
    const qsizetype end = readme.indexOf(QStringLiteral("```"), start + 4);
    REQUIRE(start >= 0);
    REQUIRE(end > start);
    const QString summary = readme.mid(start, end - start);
    for (const QString& option : options) {
        INFO("--" << option.toStdString());
        const QRegularExpression named(QStringLiteral("--") + QRegularExpression::escape(option) +
                                       QStringLiteral("(?![a-z0-9-])"));
        CHECK(named.match(summary).hasMatch());
    }
}
