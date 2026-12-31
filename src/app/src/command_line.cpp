// SPDX-License-Identifier: AGPL-3.0-or-later
#include "command_line.hpp"

#include "included_sound.hpp"
#include "themes.hpp"
#include <QCoreApplication>
#include <QVariant>
#include <QtGlobal>

#include <array>
#include <cmath>
#include <string_view>
#include <utility>

namespace ghostnote::app {

namespace {

struct Declared {
    const char* name;
    const char* help;
    const char* value = nullptr; ///< what the help calls its value; none for a switch
};

// The options in the order the help lists them. Their help is translated in
// the context "main", where it has always been.
constexpr std::array kDeclared{
    Declared{"track", QT_TRANSLATE_NOOP("main", "Show this track (from 1), or \"all\"."), "track"},
    Declared{"view", QT_TRANSLATE_NOOP("main", "Show notation, tab or both."), "view"},
    Declared{"seek", QT_TRANSLATE_NOOP("main", "Move the playback cursor to this many seconds."),
             "seconds"},
    Declared{"play", QT_TRANSLATE_NOOP("main", "Start playback once the song is shown.")},
    Declared{"hold",
             QT_TRANSLATE_NOOP("main", "Once the window is ready, stay open this many "
                                       "seconds, then quit (for measuring)."),
             "seconds"},
    Declared{"chat-check",
             QT_TRANSLATE_NOOP("main", "Measure the chat with --hold (closed, open or turn)."),
             "mode"},
    Declared{"smoke-test", QT_TRANSLATE_NOOP("main", "Check the window and the file in every "
                                                     "view, fail on any QML warning, and quit.")},
    Declared{"screenshot",
             QT_TRANSLATE_NOOP("main", "Save the window as an image once shown, and quit."), "png"},
    Declared{"tuner", QT_TRANSLATE_NOOP("main", "Open the tuner at start.")},
    Declared{"song-pane", QT_TRANSLATE_NOOP("main", "Open the song and track panel at start.")},
    Declared{"lower-panel",
             QT_TRANSLATE_NOOP("main", "Open the lower panel, the piano roll, at start.")},
    Declared{"measure", QT_TRANSLATE_NOOP("main", "Open the caret's measure at start.")},
    Declared{"lyrics", QT_TRANSLATE_NOOP("main", "Open the lyrics of the caret's staff at start.")},
    Declared{"mix",
             QT_TRANSLATE_NOOP("main", "Open the volume and pan of the caret's beat at start.")},
    Declared{"effects",
             QT_TRANSLATE_NOOP("main", "Open the note effects panel at the caret at start.")},
    Declared{"commands", QT_TRANSLATE_NOOP("main", "Open the command palette at start.")},
    Declared{"tuning", QT_TRANSLATE_NOOP(
                           "main", "Open the first track's tuning in the song panel at start.")},
    Declared{"continuous", QT_TRANSLATE_NOOP("main", "Show the score as one continuous scroll.")},
    Declared{"every-view",
             QT_TRANSLATE_NOOP("main", "Show the tracks shown as notation, tablature and both, on "
                                       "pages and as one continuous scroll, one after the other "
                                       "(for measuring).")},
    Declared{"menu",
             QT_TRANSLATE_NOOP("main",
                               "Open a menu at start: file, edit, view, note, measure, track, "
                               "layout, sound or help."),
             "menu"},
    Declared{"size", QT_TRANSLATE_NOOP("main", "Open the window at this size, as WIDTHxHEIGHT."),
             "size"},
    Declared{"language", QT_TRANSLATE_NOOP("main", "Show the interface in this language (en, es)."),
             "language"},
    Declared{"theme",
             QT_TRANSLATE_NOOP("main", "Show the window in this theme, by its id; an unknown id "
                                       "lists the themes."),
             "theme"},
    Declared{"soundfont", QT_TRANSLATE_NOOP("main", "Play through this SoundFont (SF2 or SF3)."),
             "file"},
    Declared{"included-soundfont",
             QT_TRANSLATE_NOOP("main", "Play through the SoundFont that comes with Ghostnote.")},
    Declared{"guitar-sfz",
             QT_TRANSLATE_NOOP("main", "Play the guitars through this SFZ instrument."), "file"},
    Declared{"included-guitar-sfz",
             QT_TRANSLATE_NOOP("main", "Play the guitars through the SFZ instrument that comes "
                                       "with Ghostnote.")},
    Declared{"bass-sfz", QT_TRANSLATE_NOOP("main", "Play the basses through this SFZ instrument."),
             "file"},
    Declared{"drum-sfz", QT_TRANSLATE_NOOP("main", "Play the drums through this SFZ instrument."),
             "file"},
    Declared{"recovery-folder",
             QT_TRANSLATE_NOOP("main", "Keep the copies of unsaved songs in this folder. With "
                                       "--smoke-test, recover the copy a crash left there."),
             "folder"},
    Declared{"crash-after-recovery-copy",
             QT_TRANSLATE_NOOP("main", "With --smoke-test, edit a new song and quit as a crash "
                                       "would once its copy is written.")},
    Declared{"window-state",
             QT_TRANSLATE_NOOP("main", "Keep the window's place, size, panels, zoom, page and "
                                       "view in this file instead of the settings, also with "
                                       "--smoke-test."),
             "file"},
    Declared{"layout-settings",
             QT_TRANSLATE_NOOP("main", "Open the song's layout settings at start.")},
    Declared{"hold-still",
             QT_TRANSLATE_NOOP("main", "With --smoke-test, edit a new song above the caret and "
                                       "check that the caret holds still on screen.")},
    Declared{"follow",
             QT_TRANSLATE_NOOP("main", "With --smoke-test, move playback through a new song as "
                                       "it plays and check that the view follows it.")},
    Declared{"updates-from",
             QT_TRANSLATE_NOOP("main", "With --smoke-test, check for updates against GitHub's "
                                       "answers saved in this folder and check what the window "
                                       "tells."),
             "folder"},
    Declared{"stop-after",
             QT_TRANSLATE_NOOP("main", "With --play, stop playback after this many seconds, then "
                                       "hold (for measuring)."),
             "seconds"},
    Declared{"type-notes",
             QT_TRANSLATE_NOOP("main", "Once the window is ready, type this many frets at the "
                                       "caret, timing each to the frame that shows it (for "
                                       "measuring)."),
             "count"},
    Declared{"cycles",
             QT_TRANSLATE_NOOP("main", "Open the files named in turn this many times, each time "
                                       "editing it, showing every view, undoing and closing it "
                                       "(for measuring)."),
             "count"},
    Declared{"minimised",
             QT_TRANSLATE_NOOP("main", "Minimise the window once it is ready (for measuring).")},
    Declared{"settings",
             QT_TRANSLATE_NOOP("main", "Keep the settings in this folder instead of the system's, "
                                       "also while checking, so that the app starts as a person's "
                                       "does and restores the sound (for measuring)."),
             "folder"},
};

// The checks --smoke-test makes of its own when no file is named, in the
// order an error names two of them. The recovery folder and the window's
// state file are also where the app keeps things, with or without a check.
struct OwnCheck {
    const char* option;
    SmokeCheck check;
    bool onlyACheck;
};
constexpr std::array kOwnChecks{
    OwnCheck{"crash-after-recovery-copy", SmokeCheck::CrashAfterRecoveryCopy, true},
    OwnCheck{"recovery-folder", SmokeCheck::Recover, false},
    OwnCheck{"hold-still", SmokeCheck::HoldStill, true},
    OwnCheck{"follow", SmokeCheck::Follow, true},
    OwnCheck{"updates-from", SmokeCheck::Updates, true},
    OwnCheck{"window-state", SmokeCheck::WindowState, false},
};

constexpr double kMostSeconds = 3600.0;
constexpr int kMostCount = 10000;

// "a, b or c".
QString listed(const QStringList& names) {
    return names.mid(0, names.size() - 1).join(QStringLiteral(", ")) + QStringLiteral(" or ") +
           names.back();
}

std::optional<double> seconds(const QString& text) {
    bool number = false;
    const double value = text.toDouble(&number);
    return number && std::isfinite(value) ? std::optional(value) : std::nullopt;
}

bool named(std::string_view argument, std::string_view name) {
    return argument == name || (argument.size() > name.size() && argument.starts_with(name) &&
                                argument[name.size()] == '=');
}

} // namespace

EarlyArguments readEarlyArguments(int argc, const char* const* argv) {
    EarlyArguments early;
    constexpr std::array kValues{
        std::pair("--language", &EarlyArguments::language),
        std::pair("--settings", &EarlyArguments::settingsFolder),
    };
    for (int i = 1; i < argc; ++i) {
        const std::string_view argument = argv[i];
        if (named(argument, "--smoke-test") || named(argument, "--screenshot")) {
            early.renderOnGuiThread = true;
        }
        for (const auto& [option, member] : kValues) {
            const std::string_view name = option;
            if (argument == name && i + 1 < argc) {
                early.*member = QString::fromLocal8Bit(argv[i + 1]);
            } else if (named(argument, name) && argument != name) {
                early.*member = QString::fromLocal8Bit(argument.data() + name.size() + 1);
            }
        }
    }
    return early;
}

const QStringList& menuNames() {
    static const QStringList names{
        QStringLiteral("file"),   QStringLiteral("edit"),    QStringLiteral("view"),
        QStringLiteral("note"),   QStringLiteral("measure"), QStringLiteral("track"),
        QStringLiteral("layout"), QStringLiteral("sound"),   QStringLiteral("help")};
    return names;
}

bool StartupOptions::checking() const {
    return smokeTest || !screenshot.isEmpty() || hold.has_value() || typeNotes > 0 || cycles > 0;
}

bool CommandLine::drivesWindow() const {
    return startup.checking() || startup.track || startup.view || startup.seek ||
           startup.continuous || startup.everyView || startup.size || startup.play ||
           startup.lowerPanel;
}

QVariantMap CommandLine::windowProperties(const QString& recoveryFolder) const {
    return {
        {QStringLiteral("initialFiles"), QVariant::fromValue(startup.files)},
        {QStringLiteral("showTuner"), startup.tuner},
        {QStringLiteral("showSongPane"), songPane},
        {QStringLiteral("showMeasure"), measure},
        {QStringLiteral("showLyrics"), lyrics},
        {QStringLiteral("showMix"), mix},
        {QStringLiteral("showLayoutSettings"), layoutSettings},
        {QStringLiteral("showEffects"), startup.effects},
        {QStringLiteral("showCommands"), startup.commands},
        {QStringLiteral("showMenu"), startup.menu},
        {QStringLiteral("showTuning"), tuning},
        {QStringLiteral("initialSoundFont"), startup.soundFont},
        {QStringLiteral("initialGuitarSfz"), startup.guitarSfz},
        {QStringLiteral("initialBassSfz"), startup.bassSfz},
        {QStringLiteral("initialDrumSfz"), startup.drumSfz},
        {QStringLiteral("recoveryFolder"), recoveryFolder},
        {QStringLiteral("windowStateFile"), startup.windowState},
        {QStringLiteral("initialTheme"), startup.theme},
        // A check or a measurement makes only what it opens (ADR-0494).
        {QStringLiteral("makeAhead"), !startup.checking()},
        // Checks leave the settings of the person using the app alone, and
        // keep settings of their own if they are given some.
        {QStringLiteral("rememberSettings"), !startup.checking() || !settingsFolder.isEmpty()},
    };
}

void declareOptions(QCommandLineParser& parser) {
    parser.setApplicationDescription(
        QCoreApplication::translate("main", "Tablature and score editor"));
    parser.addHelpOption();
    parser.addVersionOption();
    parser.addPositionalArgument(
        QStringLiteral("files"),
        QCoreApplication::translate("main", "Scores to open, each in a tab of its own."),
        QStringLiteral("[files...]"));
    for (const Declared& option : kDeclared) {
        parser.addOption(QCommandLineOption(
            QString::fromLatin1(option.name), QCoreApplication::translate("main", option.help),
            option.value != nullptr ? QString::fromLatin1(option.value) : QString()));
    }
}

std::expected<CommandLine, QString> readCommandLine(const QCommandLineParser& parser,
                                                    const QDir& current,
                                                    const QString& applicationFolder) {
    const auto isSet = [&parser](const char* name) {
        return parser.isSet(QString::fromLatin1(name));
    };
    const auto value = [&parser](const char* name) {
        return parser.value(QString::fromLatin1(name));
    };
    const auto path = [&](const char* name) {
        return isSet(name) ? current.absoluteFilePath(value(name)) : QString();
    };
    const auto fail = [](const QString& message) {
        return std::unexpected(message);
    };

    CommandLine line;
    StartupOptions& options = line.startup;
    for (const QString& file : parser.positionalArguments()) {
        options.files.append(QUrl::fromLocalFile(current.absoluteFilePath(file)));
    }
    const bool filesNamed = !options.files.isEmpty();
    if (filesNamed) {
        options.file = options.files.front();
    }
    if (isSet("track")) {
        const QString track = value("track");
        bool number = false;
        const int index = track.toInt(&number);
        if (track == QStringLiteral("all")) {
            options.track = StartupOptions::kAllTracks;
        } else if (number && index >= 1) {
            options.track = index - 1;
        } else {
            return fail(QStringLiteral("--track takes a track number from 1, or \"all\""));
        }
    }
    if (isSet("view")) {
        const QString view = value("view");
        if (view == QStringLiteral("notation")) {
            options.view = notation::TrackView::Standard;
        } else if (view == QStringLiteral("tab")) {
            options.view = notation::TrackView::Tablature;
        } else if (view == QStringLiteral("both")) {
            options.view = notation::TrackView::Both;
        } else {
            return fail(QStringLiteral("--view takes notation, tab or both"));
        }
    }
    if (isSet("seek")) {
        options.seek = seconds(value("seek"));
        if (!options.seek || *options.seek < 0.0) {
            return fail(QStringLiteral("--seek takes a number of seconds"));
        }
    }
    if (isSet("hold")) {
        options.hold = seconds(value("hold"));
        if (!options.hold || *options.hold <= 0.0 || *options.hold > kMostSeconds) {
            return fail(QStringLiteral("--hold takes a number of seconds, up to 3600"));
        }
    }
    options.play = isSet("play");
    if (isSet("stop-after")) {
        options.stopAfter = seconds(value("stop-after"));
        if (!options.stopAfter || *options.stopAfter <= 0.0 || *options.stopAfter > kMostSeconds ||
            !options.play) {
            return fail(
                QStringLiteral("--stop-after takes a number of seconds, up to 3600, with --play"));
        }
    }
    for (const auto& [name, count] :
         {std::pair{"type-notes", &options.typeNotes}, std::pair{"cycles", &options.cycles}}) {
        if (isSet(name)) {
            bool number = false;
            *count = value(name).toInt(&number);
            if (!number || *count < 1 || *count > kMostCount) {
                return fail(QStringLiteral("--%1 takes a count from 1 to 10000")
                                .arg(QLatin1StringView(name)));
            }
        }
    }
    if (options.cycles > 0) {
        // The cycles open the files themselves, one at a time.
        if (!filesNamed) {
            return fail(QStringLiteral("--cycles needs the files to open"));
        }
        options.cycleFiles = std::exchange(options.files, {});
        options.file = QUrl();
    }
    options.minimised = isSet("minimised");
    options.soundFont = path("soundfont");
    if (isSet("included-soundfont")) {
        options.soundFont = includedSoundFont(applicationFolder);
        if (options.soundFont.isEmpty()) {
            return fail(QStringLiteral("no SoundFont comes with this build of Ghostnote"));
        }
    }
    options.guitarSfz = path("guitar-sfz");
    if (isSet("included-guitar-sfz")) {
        options.guitarSfz = includedGuitarSfz(applicationFolder);
        if (options.guitarSfz.isEmpty()) {
            return fail(
                QStringLiteral("no guitar SFZ instrument comes with this build of Ghostnote"));
        }
    }
    options.bassSfz = path("bass-sfz");
    options.drumSfz = path("drum-sfz");
    options.recoveryFolder = path("recovery-folder");
    options.windowState = path("window-state");
    if (isSet("size")) {
        const QStringList parts = value("size").split(QLatin1Char('x'));
        bool width = false;
        bool height = false;
        QSize size;
        if (parts.size() == 2) {
            size = QSize(parts.front().toInt(&width), parts.back().toInt(&height));
        }
        if (!width || !height || size.width() <= 0 || size.height() <= 0) {
            return fail(QStringLiteral("--size takes a width and a height, as 1280x860"));
        }
        options.size = size;
    }
    options.continuous = isSet("continuous");
    options.lowerPanel = isSet("lower-panel");
    options.everyView = isSet("every-view");
    options.smokeTest = isSet("smoke-test");
    options.effects = isSet("effects");
    options.commands = isSet("commands");
    if (isSet("chat-check")) {
        options.chatCheck = value("chat-check");
        if (!options.hold || !filesNamed ||
            (options.chatCheck != QStringLiteral("closed") &&
             options.chatCheck != QStringLiteral("open") &&
             options.chatCheck != QStringLiteral("turn"))) {
            return fail(
                QStringLiteral("--chat-check takes closed, open or turn with --hold and a song"));
        }
    }
    options.updatesFrom = path("updates-from");
    options.menu = value("menu");
    if (!options.menu.isEmpty() && !menuNames().contains(options.menu)) {
        return fail(QStringLiteral("--menu takes ") + listed(menuNames()));
    }
    options.theme = value("theme");
    if (!options.theme.isEmpty() && Themes::find(options.theme) == nullptr) {
        QStringList ids;
        for (const Theme& theme : Themes::all()) {
            ids.append(theme.id);
        }
        return fail(QStringLiteral("--theme takes ") + listed(ids));
    }
    options.tuner = isSet("tuner");
    options.screenshot = value("screenshot");

    // What measures playback and the minimised window runs once a check has
    // the window ready: without one it never would.
    if (!options.checking()) {
        for (const char* name : {"stop-after", "minimised"}) {
            if (isSet(name)) {
                return fail(QStringLiteral("--%1 is for measuring, with --hold, --type-notes, "
                                           "--cycles, --screenshot or --smoke-test")
                                .arg(QLatin1StringView(name)));
            }
        }
    }

    // The smoke test's checks of its own, one at a time and without a file.
    const bool crash = isSet("crash-after-recovery-copy");
    QList<const OwnCheck*> asked;
    for (const OwnCheck& own : kOwnChecks) {
        if (!isSet(own.option)) {
            continue;
        }
        const QLatin1StringView option(own.option);
        if (own.onlyACheck && !options.smokeTest) {
            return fail(QStringLiteral("--%1 is a check of --smoke-test").arg(option));
        }
        if (own.onlyACheck && filesNamed) {
            return fail(QStringLiteral("--%1 checks a song of its own: name no file").arg(option));
        }
        if (!own.onlyACheck &&
            (!options.smokeTest || filesNamed || (own.check == SmokeCheck::Recover && crash))) {
            continue;
        }
        asked.append(&own);
    }
    if (crash && options.recoveryFolder.isEmpty()) {
        return fail(QStringLiteral("--crash-after-recovery-copy needs --recovery-folder"));
    }
    if (asked.size() > 1) {
        return fail(
            QStringLiteral("--%1 and --%2 are checks of their own: give one at a time")
                .arg(QLatin1StringView(asked[0]->option), QLatin1StringView(asked[1]->option)));
    }
    if (!asked.isEmpty()) {
        options.smokeCheck = asked.front()->check;
    }

    line.settingsFolder = path("settings");
    line.songPane = isSet("song-pane");
    line.measure = isSet("measure");
    line.lyrics = isSet("lyrics");
    line.mix = isSet("mix");
    line.layoutSettings = isSet("layout-settings");
    line.tuning = isSet("tuning");
    return line;
}

} // namespace ghostnote::app
