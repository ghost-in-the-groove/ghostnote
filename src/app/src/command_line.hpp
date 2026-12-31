// SPDX-License-Identifier: AGPL-3.0-or-later
// The app's command line, read in one place (ADR-0261): its options and their
// help, what each asks of the window and of the checks that drive it, and
// which go together. main() acts on what it reads; tests read it too.
#pragma once

#include <ghostnote/notation/staff_layout.hpp>

#include <QCommandLineParser>
#include <QDir>
#include <QList>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QVariantMap>

#include <cstdint>
#include <expected>
#include <optional>

namespace ghostnote::app {

/// What the app reads from its arguments before QGuiApplication exists, in
/// both forms an option takes: `--name value` and `--name=value`.
struct EarlyArguments {
    /// `--smoke-test` or `--screenshot`: the window renders on the GUI
    /// thread, so that animations advance with every frame whether or not it
    /// is on a screen.
    bool renderOnGuiThread = false;
    /// `--language`: the parser's help is shown in it, so it is read first.
    std::optional<QString> language;
    /// `--settings`: the language may be kept in it.
    std::optional<QString> settingsFolder;
};

[[nodiscard]] EarlyArguments readEarlyArguments(int argc, const char* const* argv);

/// The menus `--menu` opens, in the menu bar's order, by the names of their
/// objects without "Menu": file, edit, view, note, measure, track, layout,
/// sound and help.
[[nodiscard]] const QStringList& menuNames();

/// What `--smoke-test` checks when no file is named: a new song it edits, or
/// a check of its own, named by its option. One at a time.
enum class SmokeCheck : std::uint8_t {
    NewSong,
    /// Edits a new song and quits as a crash would once its recovery copy is
    /// written (`--crash-after-recovery-copy`, with `--recovery-folder`).
    CrashAfterRecoveryCopy,
    /// Recovers the copy a crash left in `--recovery-folder` (ADR-0106).
    Recover,
    /// Changes the window's state kept in `--window-state`, or finds it as
    /// the run before left it (ADR-0137).
    WindowState,
    /// Edits a new song a page long above the caret and checks that the caret
    /// holds still on screen (`--hold-still`).
    HoldStill,
    /// Moves playback through a new song several pages long as it would play
    /// and checks that the view follows it (`--follow`).
    Follow,
    /// Checks for updates against GitHub's answers saved in `--updates-from`,
    /// and checks the notice and the dialog.
    Updates,
};

/// What the app does once its window has loaded (`Startup`).
struct StartupOptions {
    /// `track` for every track of the song at once (ScoreDocument::kAllTracks).
    static constexpr int kAllTracks = -1;

    QUrl file;                ///< opened by the window as it loads: the first of files
    QList<QUrl> files;        ///< every file named, each opened in a song of its own
    std::optional<int> track; ///< a track to show, or kAllTracks
    std::optional<notation::TrackView> view;
    std::optional<double> seek; ///< seconds to move the transport to, paused
    bool continuous = false;    ///< show the continuous view (ADR-0057)
    bool lowerPanel = false;    ///< open the lower panel (`--lower-panel`, ADR-0265)
    /// Show the tracks shown in each view in turn, the continuous ones last,
    /// before holding (`--every-view`): what the views kept laid out cost is
    /// measured from outside (scripts/usage.py, ADR-0242).
    bool everyView = false;
    std::optional<QSize> size;                   ///< the window's size, in place of its own
    bool smokeTest = false;                      ///< check the window (and the file), then quit
    SmokeCheck smokeCheck = SmokeCheck::NewSong; ///< what it checks with no file named
    bool effects = false;                        ///< the note effects palette opens at the caret
    bool commands = false; ///< the command palette opens at start (`--commands`)
    QString menu;          ///< one of menuNames() opens as the window shows (`--menu`)
    QString theme;         ///< a theme the window shows, by id (`--theme`, ADR-0288)
    bool tuner = false;    ///< the tuner opens at start
    QString screenshot;    ///< save the window here once shown, then quit
    QString soundFont;     ///< a SoundFont the window plays through (`--soundfont`,
                           ///< or the included one with `--included-soundfont`)
    QString guitarSfz;     ///< an SFZ instrument for the guitars (`--guitar-sfz`,
                           ///< or the included one with `--included-guitar-sfz`)
    QString bassSfz;       ///< an SFZ instrument for the basses (`--bass-sfz`)
    QString drumSfz;       ///< an SFZ instrument for the drums (`--drum-sfz`)
    /// Where recovery copies go (`--recovery-folder`).
    QString recoveryFolder;
    /// Where the window keeps its state (`--window-state`).
    QString windowState;
    /// Once the window is ready, stay open this many seconds doing nothing of
    /// the check's own, then quit (`--hold`): what the app costs meanwhile is
    /// measured from outside (scripts/usage.py).
    std::optional<double> hold;
    QString chatCheck; ///< Measure a closed or open panel or an offline turn (ADR-0452).
    /// Start playback once the window is ready (`--play`).
    bool play = false;
    /// Stop playback this many seconds after `--play` started it, before the
    /// hold (`--stop-after`).
    std::optional<double> stopAfter;
    /// Type this many frets at the caret once the window is ready (and
    /// playing), timing each from its key to the frame that shows it
    /// (`--type-notes`, KeyTimes).
    int typeNotes = 0;
    /// Open `cycleFiles` in turn this many times, each time editing the song,
    /// showing it in every view, undoing and closing it (`--cycles`,
    /// UseCycles). The files are not opened as the window loads.
    int cycles = 0;
    QList<QUrl> cycleFiles;
    /// Minimise the window once it is ready, before the hold (`--minimised`).
    bool minimised = false;
    /// The folder of GitHub's saved answers for SmokeCheck::Updates.
    QString updatesFrom;

    /// A check or a measurement: it quits by itself, and keeps out of the
    /// settings and the recovery copies of the person using the app.
    [[nodiscard]] bool checking() const;
};

/// The command line as read: what the window starts with and what drives it.
struct CommandLine {
    StartupOptions startup;
    /// `--settings`: the folder the settings are kept in, read and written as
    /// a person's are, also while checking; empty for the system's.
    QString settingsFolder;
    bool songPane = false;       ///< `--song-pane`
    bool measure = false;        ///< `--measure`: the caret's measure
    bool lyrics = false;         ///< `--lyrics`
    bool mix = false;            ///< `--mix`: the volume and pan of the caret's beat
    bool layoutSettings = false; ///< `--layout-settings`
    bool tuning = false;         ///< `--tuning`: the first track's, in the song panel

    /// Whether anything is to be done once the window has loaded (a Startup).
    [[nodiscard]] bool drivesWindow() const;
    /// The window's initial properties, with where the recovery copies go.
    [[nodiscard]] QVariantMap windowProperties(const QString& recoveryFolder) const;
};

/// Declares the app's options on `parser`, with their help in the language
/// of the translations installed: call it once they are, and parse before
/// reading.
void declareOptions(QCommandLineParser& parser);

/// Reads the options `parser` found, declared by declareOptions(): files and
/// folders against `current`, the sound that comes with Ghostnote from
/// `applicationFolder`. An option out of its range, or given with one it does
/// not go with, is an error, said in a line that follows "ghostnote: ".
[[nodiscard]] std::expected<CommandLine, QString> readCommandLine(const QCommandLineParser& parser,
                                                                  const QDir& current,
                                                                  const QString& applicationFolder);

} // namespace ghostnote::app
