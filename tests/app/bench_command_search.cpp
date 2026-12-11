// SPDX-License-Identifier: AGPL-3.0-or-later
// Command palette benchmarks (ADR-0420): hidden from CTest, run by
// `python scripts/ghostnote.py bench -- "[palette]"`. What a key typed into
// the palette costs: searching some three hundred commands, as the window
// offers them, and marking the rows that show.
#include <QList>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>
#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>
#include <command_search.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdio>
#include <vector>

using ghostnote::app::CommandIndex;
using ghostnote::app::CommandSearch;
using ghostnote::app::PaletteCommand;

namespace {

// About as many commands as the palette offers with a song open, named as
// the window names them: the menus' items, the entry tools, the note effects
// and the places to go.
std::vector<PaletteCommand> paletteCommands() {
    static constexpr std::array kMenus{"New song",
                                       "Open…",
                                       "Close song",
                                       "Save",
                                       "Save as…",
                                       "Export as PDF…",
                                       "Export as MusicXML…",
                                       "Export as MIDI…",
                                       "Export as audio…",
                                       "Clear the list",
                                       "Quit",
                                       "Paste over",
                                       "Paste as new measures",
                                       "Paste tablature",
                                       "Copy the measures",
                                       "Select every measure",
                                       "Insert a measure",
                                       "Delete the measure",
                                       "Fill with rests",
                                       "Transpose up",
                                       "Transpose down",
                                       "Higher note",
                                       "Lower note",
                                       "Lengthen note",
                                       "Shorten note",
                                       "Move earlier",
                                       "Move later",
                                       "Next note",
                                       "Previous note",
                                       "Extend selection to next note",
                                       "Extend selection to previous note",
                                       "Swap voices 1 and 2",
                                       "Clear current voice",
                                       "Humanize notes",
                                       "Quantize played starts",
                                       "Edit played timing",
                                       "Reset played timing to notation",
                                       "Raise velocities (+10)",
                                       "Lower velocities (-10)",
                                       "Scale velocities up (110%)",
                                       "Scale velocities down (90%)",
                                       "Reset velocities to dynamics",
                                       "Chord symbol…",
                                       "Text…",
                                       "Lyrics…",
                                       "Measure…",
                                       "Keys…",
                                       "Insert mode",
                                       "Notes by click",
                                       "Choose strings and frets",
                                       "Page view",
                                       "Continuous view",
                                       "Fit the page width",
                                       "Zoom in",
                                       "Zoom out",
                                       "Follow playback",
                                       "Dim inactive voices",
                                       "Notation",
                                       "Tablature",
                                       "Both",
                                       "Piano roll",
                                       "Song and tracks",
                                       "Tuner",
                                       "Effects",
                                       "Light",
                                       "Dark",
                                       "Like the system",
                                       "Layout settings…",
                                       "Reading options…",
                                       "Start a system here",
                                       "Start a page here",
                                       "Keep with the measure before",
                                       "Tighter measure",
                                       "Looser measure",
                                       "More room before the beat",
                                       "Less room before the beat",
                                       "Reset room before the beat",
                                       "Reset measure spacing",
                                       "Show layout adjustments",
                                       "Clear layout adjustments…",
                                       "Measures that do not add up…",
                                       "Metronome",
                                       "Count-in",
                                       "Speed trainer",
                                       "Faster by 1 %",
                                       "Slower by 1 %",
                                       "Back to the start",
                                       "Use the built-in synthesizer",
                                       "Use the included SoundFont",
                                       "Use the included guitar",
                                       "Volume and pan here…",
                                       "Remove the sound change here",
                                       "The track's effects",
                                       "The master's effects",
                                       "The reverb bus's effects",
                                       "The delay bus's effects",
                                       "Keyboard guide…",
                                       "Check for updates…",
                                       "About Ghostnote"};
    static constexpr std::array kGroups{"File", "Edit", "View", "Layout", "Sound", "Help"};
    static constexpr std::array kEffects{"Palm mute",
                                         "Let ring",
                                         "Dead note",
                                         "Ghost note",
                                         "Accent",
                                         "Marcato",
                                         "Staccato",
                                         "Tenuto",
                                         "Hammer-on",
                                         "Pull-off",
                                         "Tapping",
                                         "Slap",
                                         "Pop",
                                         "Slight vibrato",
                                         "Wide vibrato",
                                         "Trill",
                                         "Mordent",
                                         "Upper mordent",
                                         "Turn",
                                         "Inverted turn",
                                         "Grace note",
                                         "Slur to the next note",
                                         "Short fermata",
                                         "Fermata",
                                         "Long fermata",
                                         "Crescendo",
                                         "Diminuendo",
                                         "Strum down",
                                         "Strum up",
                                         "Down stroke",
                                         "Up stroke",
                                         "Tremolo picking in eighths",
                                         "Tremolo picking in sixteenths",
                                         "Tremolo picking in thirty-seconds",
                                         "Natural harmonic",
                                         "Artificial harmonic",
                                         "Pinch harmonic",
                                         "Tapped harmonic",
                                         "Semi harmonic",
                                         "Bend",
                                         "Bend and release",
                                         "Pre-bend",
                                         "Pre-bend and release",
                                         "Slide in from below",
                                         "Slide in from above",
                                         "Shift slide",
                                         "Legato slide",
                                         "Slide out downwards",
                                         "Slide out upwards",
                                         "Sustain pedal",
                                         "Breath mark",
                                         "Octave line up: 8va",
                                         "Octave line down: 8vb"};
    static constexpr std::array kEntry{"Whole note",
                                       "Half note",
                                       "Quarter note",
                                       "Eighth note",
                                       "16th note",
                                       "32nd note",
                                       "64th note",
                                       "Longer note value",
                                       "Shorter note value",
                                       "Dotted note",
                                       "Duplet (2 in the time of 3)",
                                       "Triplet (3 in the time of 2)",
                                       "Quintuplet (5 in the time of 4)",
                                       "Sextuplet (6 in the time of 4)",
                                       "No tuplet",
                                       "Voice 1",
                                       "Voice 2",
                                       "Voice 3",
                                       "Voice 4",
                                       "Insert a rest",
                                       "Delete the note",
                                       "Delete the beat",
                                       "Raise a semitone",
                                       "Lower a semitone",
                                       "Raise an octave",
                                       "Lower an octave",
                                       "Move to the string above",
                                       "Move to the string below"};
    static constexpr std::array kDynamics{"ppp", "pp", "p", "mp", "mf", "f", "ff", "fff"};

    std::vector<PaletteCommand> commands;
    for (std::size_t i = 0; i < kMenus.size(); ++i) {
        commands.push_back({.id = QStringLiteral("menu.%1").arg(i),
                            .name = QString::fromUtf8(kMenus[i]),
                            .group = QString::fromUtf8(kGroups[i % kGroups.size()]),
                            .words = {},
                            .enabled = i % 7 != 3});
    }
    for (std::size_t i = 0; i < kEntry.size(); ++i) {
        commands.push_back({.id = QStringLiteral("entry.%1").arg(i),
                            .name = QString::fromUtf8(kEntry[i]),
                            .group = QStringLiteral("Entry"),
                            .words = QStringLiteral("duration note value"),
                            .enabled = true});
    }
    for (std::size_t i = 0; i < kEffects.size(); ++i) {
        commands.push_back({.id = QStringLiteral("effect.%1").arg(i),
                            .name = QString::fromUtf8(kEffects[i]),
                            .group = QStringLiteral("Note effects"),
                            .words = QStringLiteral("P.M. let ring x harmonic"),
                            .enabled = i % 5 != 0});
    }
    for (const char* sign : kDynamics) {
        commands.push_back({.id = QStringLiteral("dynamic.%1").arg(QString::fromUtf8(sign)),
                            .name = QStringLiteral("Dynamic %1").arg(QString::fromUtf8(sign)),
                            .group = QStringLiteral("Dynamics"),
                            .words = QStringLiteral("%1 dynamic").arg(QString::fromUtf8(sign)),
                            .enabled = true});
    }
    for (int amount = 1; amount <= 40; ++amount) {
        commands.push_back(
            {.id = QStringLiteral("place.%1").arg(amount),
             .name = QStringLiteral("Section “Verse %1”, measure %2").arg(amount).arg(amount * 8),
             .group = QStringLiteral("Go to"),
             .words = QStringLiteral("section rehearsal mark part go to"),
             .enabled = true});
    }
    for (int track = 1; track <= 8; ++track) {
        commands.push_back({.id = QStringLiteral("track.%1").arg(track),
                            .name = QStringLiteral("Show “Guitar %1”").arg(track),
                            .group = QStringLiteral("Tracks"),
                            .words = QStringLiteral("show track"),
                            .enabled = true});
    }
    return commands;
}

QVariantList asVariants(const std::vector<PaletteCommand>& commands) {
    QVariantList list;
    for (const PaletteCommand& command : commands) {
        list.append(QVariantMap{{"id", command.id},
                                {"name", command.name},
                                {"group", command.group},
                                {"words", command.words},
                                {"keys", QStringLiteral("Ctrl+K")},
                                {"enabled", command.enabled}});
    }
    return list;
}

// What a person types, a key at a time.
const std::array kTyped{"palm mute",    "dyn ff", "export pdf", "tremolo picking", "zoom in",
                        "transpose up", "8va",    "pm",         "lower an octave", "save as"};

// The rows a palette shows at once.
constexpr int kShown = 12;

} // namespace

TEST_CASE("Command palette benchmarks", "[!benchmark][app][palette][.]") {
    const std::vector<PaletteCommand> commands = paletteCommands();
    const QVariantList variants = asVariants(commands);
    int keys = 0;
    for (const char* text : kTyped) {
        keys += static_cast<int>(QString::fromUtf8(text).size());
    }
    std::printf("%zu commands, %d keys typed\n", commands.size(), keys);

    BENCHMARK("make the palette's commands ready to search") {
        CommandSearch search;
        search.setCommands(variants);
        return search.count();
    };

    CommandSearch search;
    search.setCommands(variants);
    // What the rows a view shows ask of the model as they change.
    const auto show = [&search] {
        qsizetype length = 0;
        for (int row = 0; row < std::min(kShown, search.count()); ++row) {
            length += search.data(search.index(row), CommandSearch::MarkedRole).toString().size();
        }
        return length;
    };

    BENCHMARK("type ten texts a key at a time, searching every command each key") {
        const CommandIndex index(commands, {});
        qsizetype found = 0;
        for (const char* text : kTyped) {
            const QString typed = QString::fromUtf8(text);
            for (qsizetype length = 1; length <= typed.size(); ++length) {
                found += index.find(typed.first(length)).size();
            }
        }
        return found;
    };

    BENCHMARK("type ten texts a key at a time, as the palette does") {
        qsizetype shown = 0;
        for (const char* text : kTyped) {
            const QString typed = QString::fromUtf8(text);
            for (qsizetype length = 1; length <= typed.size(); ++length) {
                search.find(typed.first(length));
                shown += show();
            }
            search.find({});
        }
        return shown;
    };

    BENCHMARK("type ten texts and take them back a key at a time, as the palette does") {
        qsizetype shown = 0;
        for (const char* text : kTyped) {
            const QString typed = QString::fromUtf8(text);
            for (qsizetype length = 1; length <= typed.size(); ++length) {
                search.find(typed.first(length));
                shown += show();
            }
            for (qsizetype length = typed.size() - 1; length >= 0; --length) {
                search.find(typed.first(length));
                shown += show();
            }
        }
        return shown;
    };
}
