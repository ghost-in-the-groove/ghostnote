// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/builtin_captures.hpp>
#include <ghostnote/core/version.hpp>

#include "command_line.hpp"
#include "fallback_fonts.hpp"
#include "included_sound.hpp"
#include "preferences.hpp"
#include "qml_network.hpp"
#include "rig_timings.hpp"
#include "single_instance.hpp"
#include "start_times.hpp"
#include "startup.hpp"
#include "themes.hpp"
#include "translations.hpp"
#include "updates.hpp"
#include "window_state.hpp"
#include <QByteArray>
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDir>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QIcon>
#include <QLibraryInfo>
#include <QLocale>
#include <QMetaObject>
#include <QNetworkProxyFactory>
#include <QQmlApplicationEngine>
#include <QQmlError>
#include <QQmlExtensionPlugin>
#include <QQuickWindow>
#include <QSettings>
#include <QSize>
#include <QStandardPaths>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>
#include <QTranslator>
#include <QUrl>
#include <QVariant>
#include <QtGlobal>

#include <clocale>
#include <cstdio>
#include <cstdlib>
#include <optional>

// The app's QML module (Ghostnote.App) is a static library: importing its
// plugin links its type registration into the executable.
Q_IMPORT_QML_PLUGIN(Ghostnote_AppPlugin)

namespace {

// Installs the translation of the UI for the language asked for, or else for
// the system's languages, falling back to English. English has a catalog of
// its own for plural forms ("1 measure"). Qt's own strings, such as a dialog's
// buttons and the names of keys, come from Qt's catalogs in the same language
// when they are installed.
bool installTranslations(const std::optional<QString>& language, QTranslator& ghostnote,
                         QTranslator& qt) {
    const QString directory = QStringLiteral(":/i18n");
    const QLocale system;
    if (language) {
        if (!ghostnote.load(QStringLiteral("ghostnote_") + *language, directory)) {
            return false;
        }
    } else if (!ghostnote.load(system, QStringLiteral("ghostnote"), QStringLiteral("_"),
                               directory)) {
        static_cast<void>(ghostnote.load(QStringLiteral("ghostnote_en"), directory));
    }
    // The QML engine loads Qt's catalogs for the default locale and asks them
    // first: left on the system's language, they would answer in it.
    const QLocale locale = ghostnote::app::interfaceLocale(ghostnote.language(), system);
    if (locale != system) {
        QLocale::setDefault(locale);
    }
    QCoreApplication::installTranslator(&ghostnote);
    if (qt.load(locale, QStringLiteral("qtbase"), QStringLiteral("_"),
                QLibraryInfo::path(QLibraryInfo::TranslationsPath))) {
        QCoreApplication::installTranslator(&qt);
    }
    return true;
}

} // namespace

int main(int argc, char* argv[]) {
    ghostnote::app::stampStart(ghostnote::app::StartPoint::Main);
    // Checks and screenshots render on the GUI thread, so that animations
    // advance with every frame whether or not the window is on a screen.
    const ghostnote::app::EarlyArguments early = ghostnote::app::readEarlyArguments(argc, argv);
    if (early.renderOnGuiThread) {
        qputenv("QSG_RENDER_LOOP", QByteArrayLiteral("basic"));
    }
    QGuiApplication app(argc, argv);
    // Qt takes the system's locale on Linux and macOS, and what reads a decimal
    // in a file goes by it: "120.5" would be 120 where the comma is the point.
    std::setlocale(LC_NUMERIC, "C");
    ghostnote::app::stampStart(ghostnote::app::StartPoint::Application);
    QGuiApplication::setApplicationName(QStringLiteral("Ghostnote"));
    QGuiApplication::setOrganizationName(QStringLiteral("Ghost in the Groove"));
    QGuiApplication::setApplicationVersion(
        QString::fromUtf8(ghostnote::core::version().data(),
                          static_cast<qsizetype>(ghostnote::core::version().size())));
    // Before any song is read: one may play a capture that comes with the app.
    ghostnote::core::setBuiltinCaptureFolder(
        ghostnote::app::includedCaptures(QCoreApplication::applicationDirPath()).toStdU16String());
    // The app icon, drawn from its SVG by the build (ADR-0064), and the desktop
    // entry Linux desktops find it through.
    QIcon icon;
    for (const int size : {16, 24, 32, 48, 64, 128, 256}) {
        icon.addFile(QStringLiteral(":/icons/ghostnote-%1.png").arg(size), QSize(size, size));
    }
    QGuiApplication::setWindowIcon(icon);
    QGuiApplication::setDesktopFileName(QStringLiteral("io.github.ghost_in_the_groove.Ghostnote"));
    // The check for a newer Ghostnote goes through the system's proxy, if any (ADR-0192).
    QNetworkProxyFactory::setUseSystemConfiguration(true);

    // Settings of their own, read and written as a person's are: before
    // anything reads them.
    const bool ownSettings = early.settingsFolder.has_value();
    if (ownSettings) {
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope,
                           QDir::current().absoluteFilePath(*early.settingsFolder));
    }
    // The language asked for, else the one kept in Settings, which a check
    // reads only from settings of its own.
    std::optional<QString> language = early.language;
    if (!language && (ownSettings || !early.renderOnGuiThread)) {
        const auto& kept = ghostnote::app::preferences::get("language");
        const QString chosen =
            ghostnote::app::preferences::readBack(
                kept,
                QSettings().value(QString::fromLatin1(ghostnote::app::WindowState::kLanguageKey)))
                .toString();
        if (chosen != ghostnote::app::preferences::defaultText("language")) {
            language = chosen;
        }
    }

    QTranslator ghostnoteTranslator;
    QTranslator qtTranslator;
    if (!installTranslations(language, ghostnoteTranslator, qtTranslator)) {
        std::fprintf(stderr, "ghostnote: no translation for language \"%s\"; try en or es\n",
                     language->toLocal8Bit().constData());
        return EXIT_FAILURE;
    }

    QCommandLineParser parser;
    ghostnote::app::declareOptions(parser);
    parser.process(app);
    const auto line = ghostnote::app::readCommandLine(parser, QDir::current(),
                                                      QCoreApplication::applicationDirPath());
    if (!line) {
        std::fprintf(stderr, "ghostnote: %s\n", qPrintable(line.error()));
        return EXIT_FAILURE;
    }
    const ghostnote::app::StartupOptions& options = line->startup;

    // A start that asks for nothing but files opens them in the Ghostnote that
    // runs, if one does (ADR-0519).
    std::optional<ghostnote::app::SingleInstance> instance;
    QStringList asked = parser.optionNames();
    asked.removeAll(QStringLiteral("settings"));
    if (asked.isEmpty()) {
        instance.emplace(ghostnote::app::SingleInstance::ownName(line->settingsFolder));
        if (instance->handOver(options.files)) {
            return EXIT_SUCCESS;
        }
    }

    const bool checking = options.checking();
    if (checking) {
        // The catalog the UI is shown with, which app.smoke_spanish checks.
        std::printf("ui language: %s\n", qPrintable(ghostnoteTranslator.language()));
    }
    if (checking && ownSettings) {
        // A check never asks the network for a newer Ghostnote, nor opens the
        // sound for a note it types.
        QSettings().setValue(ghostnote::app::Updates::checkAtStartKey(), false);
        QSettings().setValue(QStringLiteral("window/hearOnEntry"), false);
    }

    if (!checking) {
        // The app times the blocks of the song's rigs when it can (ADR-0441);
        // a check never does.
        ghostnote::app::RigTimings::allow();
    }

    // The music font for the UI's music symbols.
    QFontDatabase::addApplicationFont(QStringLiteral(":/fonts/Bravura.otf"));

    // Where unsaved songs are copied while the app runs (ADR-0106). Checks
    // use a folder of their own, unless one is named, and leave the copies of
    // the person using the app alone. Declared before the engine, so that it
    // outlives the window.
    std::optional<QTemporaryDir> checkRecovery;
    QString recoveryFolder = options.recoveryFolder;
    if (recoveryFolder.isEmpty() && checking) {
        checkRecovery.emplace();
        recoveryFolder = checkRecovery->path();
    } else if (recoveryFolder.isEmpty()) {
        recoveryFolder =
            QDir(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation))
                .filePath(QStringLiteral("recovery"));
    }

    ghostnote::app::QmlNetworkAccessManagerFactory networkFactory;
    QQmlApplicationEngine engine;
    engine.setNetworkAccessManagerFactory(&networkFactory);
    bool qmlWarnings = false;
    QObject::connect(
        &engine, &QQmlEngine::warnings, &app, [&qmlWarnings](const QList<QQmlError>& warnings) {
            for (const auto& warning : warnings) {
                std::fprintf(stderr, "qml: %s\n", warning.toString().toLocal8Bit().constData());
            }
            qmlWarnings = qmlWarnings || !warnings.isEmpty();
        });
    QObject::connect(
        &engine, &QQmlApplicationEngine::objectCreationFailed, &app,
        [] { QCoreApplication::exit(EXIT_FAILURE); }, Qt::QueuedConnection);

    engine.setInitialProperties(line->windowProperties(recoveryFolder));
    ghostnote::app::stampStart(ghostnote::app::StartPoint::Engine);
    engine.loadFromModule("Ghostnote.App", "Main");
    ghostnote::app::stampStart(ghostnote::app::StartPoint::Loaded);

    auto* window = engine.rootObjects().isEmpty()
                       ? nullptr
                       : qobject_cast<QQuickWindow*>(engine.rootObjects().front());
    if (window == nullptr || (checking && qmlWarnings)) {
        if (checking) {
            // Headless check used by CTest (app.smoke): the window must load cleanly.
            ghostnote::app::reportSmokeTest(false, QStringLiteral("the window did not load"));
        }
        return EXIT_FAILURE;
    }
    if (checking && !options.theme.isEmpty()) {
        // The theme the window shows, which app.smoke_theme_* check (ADR-0288).
        if (const auto* themes = engine.singletonInstance<ghostnote::app::Themes*>(
                QStringLiteral("Ghostnote.App"), QStringLiteral("Themes"))) {
            std::printf("theme: %s (%s)\n", qPrintable(themes->current()),
                        themes->dark() ? "dark" : "light");
        }
    }
    if (line->drivesWindow()) {
        auto* startup = new ghostnote::app::Startup(window, options, qmlWarnings, &networkFactory);
        startup->start();
    }
    if (options.hold) {
        ghostnote::app::reportStartTimes(window);
    }
    if (!checking) {
        ghostnote::app::loadFallbackFontsAfterFirstFrame(window);
    }
    if (instance) {
        instance->listen([window](const QList<QUrl>& files) {
            if (!files.isEmpty()) {
                QMetaObject::invokeMethod(window, "openFiles",
                                          Q_ARG(QVariant, QVariant::fromValue(files)));
            }
            window->setWindowStates(window->windowStates() & ~Qt::WindowMinimized);
            window->raise();
            window->requestActivate();
        });
    }
    return QGuiApplication::exec();
}
