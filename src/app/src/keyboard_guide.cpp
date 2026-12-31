// SPDX-License-Identifier: AGPL-3.0-or-later
#include "keyboard_guide.hpp"

#include <QCoreApplication>

#include <array>
#include <span>
#include <string_view>

namespace ghostnote::app {
namespace {

// A line as written here: up to two keys (portable text) or a command.
struct Line {
    std::array<std::string_view, 2> keys{};
    bool through = false;
    std::string_view command{};
    const char* what = nullptr;
};

struct Section {
    const char* title = nullptr;
    std::span<const Line> lines{};
    bool effects = false;
};

// The score's keys are those ScoreView.qml reads; the commands are KeyMap's.
constexpr std::array kMoving{
    Line{.keys = {"Left", "Right"},
         .what = QT_TRANSLATE_NOOP("ghostnote::app::KeyboardGuide", "The beat before or after")},
    Line{.keys = {"Ctrl+Left", "Ctrl+Right"},
         .what = QT_TRANSLATE_NOOP("ghostnote::app::KeyboardGuide", "The measure before or after")},
    Line{.keys = {"Up", "Down"},
         .what = QT_TRANSLATE_NOOP("ghostnote::app::KeyboardGuide",
                                   "The string above or below; on drums, the lane")},
    Line{.keys = {"PgUp", "PgDown"},
         .what = QT_TRANSLATE_NOOP("ghostnote::app::KeyboardGuide", "The page before or after")},
    Line{.keys = {"Shift+Left", "Shift+Right"},
         .what = QT_TRANSLATE_NOOP("ghostnote::app::KeyboardGuide",
                                   "Select measures, one more each time")},
    Line{.keys = {"Esc"},
         .what =
             QT_TRANSLATE_NOOP("ghostnote::app::KeyboardGuide", "Let the selected measures go")},
    Line{.command = "edit.selectAll",
         .what = QT_TRANSLATE_NOOP("ghostnote::app::KeyboardGuide", "Select every measure")},
};

constexpr std::array kWriting{
    Line{.keys = {"0", "9"},
         .through = true,
         .what = QT_TRANSLATE_NOOP("ghostnote::app::KeyboardGuide",
                                   "A fret on the caret's string; two digits close together "
                                   "are one fret (Settings ▸ Second digit of a fret)")},
    Line{.keys = {"A", "G"},
         .through = true,
         .what = QT_TRANSLATE_NOOP("ghostnote::app::KeyboardGuide",
                                   "A note by its name, in the octave nearest the note before")},
    Line{.keys = {"Shift+A", "Shift+G"},
         .through = true,
         .what = QT_TRANSLATE_NOOP("ghostnote::app::KeyboardGuide",
                                   "That note added to the beat's chord")},
    Line{.keys = {"R", "Ins"},
         .what = QT_TRANSLATE_NOOP("ghostnote::app::KeyboardGuide", "A rest")},
    Line{.keys = {"Return"},
         .what = QT_TRANSLATE_NOOP("ghostnote::app::KeyboardGuide",
                                   "On drums, the lane's hit added or removed")},
    Line{.keys = {"Del", "Backspace"},
         .what = QT_TRANSLATE_NOOP("ghostnote::app::KeyboardGuide", "Delete the note")},
    Line{.keys = {"Ctrl+Del"},
         .what = QT_TRANSLATE_NOOP("ghostnote::app::KeyboardGuide", "Delete the beat")},
    Line{.keys = {"Ctrl+Up", "Ctrl+Down"},
         .what = QT_TRANSLATE_NOOP("ghostnote::app::KeyboardGuide",
                                   "The note moved to the string above or below")},
    Line{.keys = {"Alt+Up", "Alt+Down"},
         .what = QT_TRANSLATE_NOOP("ghostnote::app::KeyboardGuide",
                                   "A semitone higher or lower, or the selected measures "
                                   "transposed")},
    Line{.keys = {"Ctrl+Alt+Up", "Ctrl+Alt+Down"},
         .what = QT_TRANSLATE_NOOP("ghostnote::app::KeyboardGuide", "An octave higher or lower")},
    Line{.command = "edit.insertMode",
         .what = QT_TRANSLATE_NOOP("ghostnote::app::KeyboardGuide",
                                   "Insert mode: a note typed goes on a new beat before the "
                                   "caret's")},
    Line{.command = "edit.fillWithRests",
         .what = QT_TRANSLATE_NOOP("ghostnote::app::KeyboardGuide",
                                   "Rests where the measure falls short")},
    Line{.keys = {"Return"},
         .what = QT_TRANSLATE_NOOP("ghostnote::app::KeyboardGuide",
                                   "On the notation, the note the caret marks; with Shift, in the "
                                   "beat's chord")},
};

constexpr std::array kDurations{
    Line{.keys = {"+", "-"},
         .what =
             QT_TRANSLATE_NOOP("ghostnote::app::KeyboardGuide", "A longer or a shorter duration")},
    Line{.keys = {"."},
         .what = QT_TRANSLATE_NOOP("ghostnote::app::KeyboardGuide", "Dotted, or not any more")},
    Line{.keys = {"Ctrl+2", "Ctrl+9"},
         .through = true,
         .what = QT_TRANSLATE_NOOP("ghostnote::app::KeyboardGuide",
                                   "A tuplet of that number, 3 a triplet (but 8); again for "
                                   "none")},
    Line{.keys = {"Alt+1", "Alt+4"},
         .through = true,
         .what = QT_TRANSLATE_NOOP("ghostnote::app::KeyboardGuide", "The voice typing goes into")},
};

constexpr std::array kEffects{
    Line{.command = "view.noteEffects",
         .what = QT_TRANSLATE_NOOP("ghostnote::app::KeyboardGuide",
                                   "The palette of note effects, each with its key")},
    Line{.command = "view.findSymbol",
         .what = QT_TRANSLATE_NOOP("ghostnote::app::KeyboardGuide",
                                   "Find a symbol by its name, its sign or what it does")},
};

constexpr std::array kWindow{
    Line{.command = "sound.play",
         .what =
             QT_TRANSLATE_NOOP("ghostnote::app::KeyboardGuide", "Play from the caret, or pause")},
    Line{.command = "sound.stop",
         .what = QT_TRANSLATE_NOOP("ghostnote::app::KeyboardGuide", "Back to the start")},
    Line{.command = "sound.loop",
         .what = QT_TRANSLATE_NOOP("ghostnote::app::KeyboardGuide",
                                   "Loop what is selected, or mark A and then B; again clears it")},
    Line{.command = "sound.slower",
         .what =
             QT_TRANSLATE_NOOP("ghostnote::app::KeyboardGuide", "Decrease playback speed by 1 %")},
    Line{.command = "sound.faster",
         .what =
             QT_TRANSLATE_NOOP("ghostnote::app::KeyboardGuide", "Increase playback speed by 1 %")},
    Line{.command = "edit.undo",
         .what = QT_TRANSLATE_NOOP("ghostnote::app::KeyboardGuide", "Undo")},
    Line{.command = "edit.redo",
         .what = QT_TRANSLATE_NOOP("ghostnote::app::KeyboardGuide", "Redo")},
    Line{.command = "edit.measure",
         .what = QT_TRANSLATE_NOOP("ghostnote::app::KeyboardGuide",
                                   "The caret's measure: time, key, tempo, repeats…")},
    Line{.command = "edit.chord",
         .what =
             QT_TRANSLATE_NOOP("ghostnote::app::KeyboardGuide", "A chord symbol over the beat")},
    Line{.command = "edit.text",
         .what = QT_TRANSLATE_NOOP("ghostnote::app::KeyboardGuide", "A text over the beat")},
    Line{.command = "edit.lyrics",
         .what = QT_TRANSLATE_NOOP("ghostnote::app::KeyboardGuide", "Lyrics under the staff")},
    Line{.command = "view.pianoRoll",
         .what =
             QT_TRANSLATE_NOOP("ghostnote::app::KeyboardGuide", "The piano roll under the score")},
    Line{.command = "panel.zoomIn",
         .what = QT_TRANSLATE_NOOP("ghostnote::app::KeyboardGuide", "Zoom the piano roll in")},
    Line{.command = "panel.zoomOut",
         .what = QT_TRANSLATE_NOOP("ghostnote::app::KeyboardGuide", "Zoom the piano roll out")},
    Line{.command = "view.songAndTracks",
         .what = QT_TRANSLATE_NOOP("ghostnote::app::KeyboardGuide",
                                   "Song — credits, tempo and length")},
    Line{.command = "edit.preferences",
         .what = QT_TRANSLATE_NOOP("ghostnote::app::KeyboardGuide",
                                   "Settings — window and playback preferences")},
    Line{.command = "help.findCommand",
         .what = QT_TRANSLATE_NOOP("ghostnote::app::KeyboardGuide", "Find a command")},
};

constexpr std::array kPianoRoll{
    Line{.keys = {"Left", "Right"},
         .what = QT_TRANSLATE_NOOP("ghostnote::app::KeyboardGuide", "Previous or next note")},
    Line{.keys = {"Up", "Down"},
         .what = QT_TRANSLATE_NOOP("ghostnote::app::KeyboardGuide", "Higher or lower note")},
    Line{.keys = {"Shift+Left", "Shift+Right"},
         .what = QT_TRANSLATE_NOOP("ghostnote::app::KeyboardGuide",
                                   "Extend selection to the previous or next note")},
    Line{.keys = {"Ctrl+Left", "Ctrl+Right"},
         .what = QT_TRANSLATE_NOOP(
             "ghostnote::app::KeyboardGuide",
             "Move selected notes earlier or later (nudge played start in Played mode)")},
    Line{.keys = {"Ctrl+Shift+Left", "Ctrl+Shift+Right"},
         .what = QT_TRANSLATE_NOOP(
             "ghostnote::app::KeyboardGuide",
             "Shorten or lengthen selected notes (nudge played length in Played mode)")},
    Line{.keys = {"+", "-"},
         .what = QT_TRANSLATE_NOOP("ghostnote::app::KeyboardGuide",
                                   "Lengthen or shorten selected notes by one written step")},
    Line{.keys = {"Alt+Up", "Alt+Down"},
         .what = QT_TRANSLATE_NOOP("ghostnote::app::KeyboardGuide",
                                   "Transpose selected notes a semitone higher or lower")},
    Line{.keys = {"Ctrl+Alt+Up", "Ctrl+Alt+Down"},
         .what = QT_TRANSLATE_NOOP("ghostnote::app::KeyboardGuide",
                                   "Transpose selected notes an octave higher or lower")},
    Line{.keys = {"Ctrl+Up", "Ctrl+Down"},
         .what = QT_TRANSLATE_NOOP("ghostnote::app::KeyboardGuide",
                                   "Move selected notes to the string above or below")},
    Line{.keys = {"0", "9"},
         .through = true,
         .what =
             QT_TRANSLATE_NOOP("ghostnote::app::KeyboardGuide", "The fret of the selected note")},
    Line{.keys = {"Del", "Backspace"},
         .what = QT_TRANSLATE_NOOP("ghostnote::app::KeyboardGuide", "Delete selected notes")},
    Line{.command = "roll.resetVelocity",
         .what = QT_TRANSLATE_NOOP("ghostnote::app::KeyboardGuide",
                                   "Reset velocities of selected notes to dynamics (raise, lower, "
                                   "and scale commands in Note ▸ Velocity and Edit ▸ Keys…)")},
    Line{.command = "roll.togglePlayedMode",
         .what = QT_TRANSLATE_NOOP(
             "ghostnote::app::KeyboardGuide",
             "Switch between Written and Played timing editing in the piano roll")},
    Line{.command = "roll.resetTiming",
         .what = QT_TRANSLATE_NOOP("ghostnote::app::KeyboardGuide",
                                   "Reset played start and length of selected notes to notation")},
    Line{.command = "roll.quantize",
         .what = QT_TRANSLATE_NOOP("ghostnote::app::KeyboardGuide",
                                   "Quantize played starts of selected notes to the grid")},
    Line{.command = "roll.humanize",
         .what = QT_TRANSLATE_NOOP("ghostnote::app::KeyboardGuide",
                                   "Humanize played starts and velocities of selected notes")},
    Line{.keys = {"Esc"},
         .what = QT_TRANSLATE_NOOP("ghostnote::app::KeyboardGuide",
                                   "Cancel note or velocity-line drag (drag empty space or "
                                   "Shift+drag in the dynamics lane), or clear note selection")},
};

// The lyric sheet's are those LyricSheetPane.qml reads.
constexpr std::array kLyrics{
    Line{.keys = {"Return"},
         .what = QT_TRANSLATE_NOOP("ghostnote::app::KeyboardGuide",
                                   "End the line: what follows goes to the next one")},
    Line{.keys = {"Shift+Return"},
         .what = QT_TRANSLATE_NOOP("ghostnote::app::KeyboardGuide",
                                   "End the line and leave what follows on its notes")},
    Line{.keys = {"Backspace"},
         .what = QT_TRANSLATE_NOOP("ghostnote::app::KeyboardGuide",
                                   "At the start of a line, join it to the one before")},
    Line{.keys = {"Alt+Left", "Alt+Right"},
         .what = QT_TRANSLATE_NOOP("ghostnote::app::KeyboardGuide", "Move the syllable a note")},
    Line{.keys = {"Up", "Down"},
         .what = QT_TRANSLATE_NOOP("ghostnote::app::KeyboardGuide", "The line above or below")},
    Line{.keys = {"Space"},
         .what = QT_TRANSLATE_NOOP("ghostnote::app::KeyboardGuide",
                                   "While marking by ear, mark a syllable")},
    Line{.keys = {"Esc"},
         .what = QT_TRANSLATE_NOOP("ghostnote::app::KeyboardGuide",
                                   "Stop marking by ear, or go back to the score")},
};

constexpr std::array kSections{
    Section{.title = QT_TRANSLATE_NOOP("ghostnote::app::KeyboardGuide", "Moving through the score"),
            .lines = kMoving},
    Section{.title = QT_TRANSLATE_NOOP("ghostnote::app::KeyboardGuide", "Writing notes"),
            .lines = kWriting},
    Section{.title = QT_TRANSLATE_NOOP("ghostnote::app::KeyboardGuide", "Durations and voices"),
            .lines = kDurations},
    Section{.title = QT_TRANSLATE_NOOP("ghostnote::app::KeyboardGuide", "Note effects"),
            .lines = kEffects,
            .effects = true},
    Section{.title = QT_TRANSLATE_NOOP("ghostnote::app::KeyboardGuide", "Piano roll"),
            .lines = kPianoRoll},
    Section{.title = QT_TRANSLATE_NOOP("ghostnote::app::KeyboardGuide", "Lyrics"),
            .lines = kLyrics},
    Section{.title = QT_TRANSLATE_NOOP("ghostnote::app::KeyboardGuide", "Playing and the window"),
            .lines = kWindow},
};

QString translated(const char* text) {
    return QCoreApplication::translate("ghostnote::app::KeyboardGuide", text);
}

QString latin1(std::string_view text) {
    return QString::fromLatin1(text.data(), static_cast<qsizetype>(text.size()));
}

} // namespace

std::vector<GuideSection> keyboardGuide() {
    std::vector<GuideSection> sections;
    sections.reserve(kSections.size());
    for (const Section& section : kSections) {
        GuideSection& made = sections.emplace_back();
        made.title = translated(section.title);
        made.effects = section.effects;
        made.lines.reserve(section.lines.size());
        for (const Line& line : section.lines) {
            GuideLine& kept = made.lines.emplace_back();
            for (const std::string_view key : line.keys) {
                if (!key.empty()) {
                    kept.keys << latin1(key);
                }
            }
            kept.through = line.through;
            kept.command = latin1(line.command);
            kept.what = translated(line.what);
        }
    }
    return sections;
}

} // namespace ghostnote::app
