// SPDX-License-Identifier: AGPL-3.0-or-later
// The keys of the window's commands, as they come and as the player chose
// them (ADR-0202).
#include "key_map.hpp"
#include "keyboard_guide.hpp"
#include <QKeySequence>
#include <QSet>
#include <QSettings>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>
#include <QVariantList>
#include <QVariantMap>
#include <catch2/catch_test_macros.hpp>

#include <utility>

using ghostnote::app::keyboardGuide;
using ghostnote::app::KeyMap;

TEST_CASE("key map: every key of the defaults runs one command and none types") {
    const KeyMap keys;
    QSet<QString> taken;
    for (const QString& command : KeyMap::defaultCommands()) {
        INFO(command.toStdString());
        const QStringList defaults = KeyMap::defaultKeys(command);
        CHECK_FALSE(defaults.isEmpty());
        CHECK(keys.isDefault(command));
        CHECK(keys.keys(command) == defaults);
        for (const QString& key : defaults) {
            INFO(key.toStdString());
            CHECK_FALSE(taken.contains(key));
            taken.insert(key);
            CHECK(keys.refusal(key).isEmpty());
            CHECK(keys.owner(key) == command);
        }
    }
    const QStringList commands = KeyMap::defaultCommands();
    CHECK(QSet<QString>(commands.begin(), commands.end()).size() == commands.size());
    // The keys the menus showed before they could be chosen come first, on
    // every platform; its standard keys after them.
    for (const auto& [command, shown] :
         {std::pair{"file.open", "Ctrl+O"}, std::pair{"file.close", "Ctrl+W"},
          std::pair{"file.saveAs", "Ctrl+Shift+S"}, std::pair{"edit.redo", "Ctrl+Y"},
          std::pair{"view.zoomIn", "Ctrl++"}, std::pair{"view.nextSong", "Ctrl+Tab"},
          std::pair{"help.findCommand", "Ctrl+E"}}) {
        INFO(command);
        CHECK(keys.keys(QString::fromLatin1(command)).front() == QString::fromLatin1(shown));
    }
    // Shift and Tab arrive as Backtab, and are written as pressed.
    CHECK(keys.keys(QStringLiteral("view.previousSong")).front() ==
          QStringLiteral("Ctrl+Shift+Backtab"));
    CHECK(keys.labels().value(QStringLiteral("view.previousSong")).toString() ==
          keys.label(QStringLiteral("Ctrl+Shift+Tab")));
    CHECK(keys.portable(Qt::Key_Backtab, Qt::ControlModifier | Qt::ShiftModifier) ==
          QStringLiteral("Ctrl+Shift+Backtab"));
    CHECK(keys.keys(QStringLiteral("edit.chord")) == QStringList{QStringLiteral("Ctrl+K")});
    CHECK(keys.keys(QStringLiteral("edit.preferences")) == QStringList{QStringLiteral("Ctrl+,")});
    CHECK(keys.refusal(QStringLiteral("Ctrl+,")).isEmpty());
    CHECK(keys.portable(Qt::Key_Comma, Qt::ControlModifier) == QStringLiteral("Ctrl+,"));
    CHECK(keys.portable(Qt::Key_Comma, Qt::ControlModifier | Qt::ShiftModifier) ==
          QStringLiteral("Ctrl+,"));
    CHECK(keys.keys(QStringLiteral("sound.play")) == QStringList{QStringLiteral("Space")});
    CHECK(keys.labels().value(QStringLiteral("edit.chord")).toString() ==
          keys.label(QStringLiteral("Ctrl+K")));
    // Return is also the keypad's Enter.
    CHECK(keys.sequences().value(QStringLiteral("layout.systemBreak")).toStringList() ==
          QStringList{QStringLiteral("Ctrl+Return"), QStringLiteral("Ctrl+Enter")});
    CHECK(keys.keys(QStringLiteral("no.such.command")).isEmpty());
    CHECK_FALSE(keys.anyChosen());
}

TEST_CASE("key map: chat actions can be bound without taking a key by default") {
    KeyMap keys;
    for (const char* action : {"view.chat", "chat.new", "chat.history", "chat.context", "chat.send",
                               "chat.stop", "chat.undo", "chat.settings"}) {
        const auto id = QString::fromLatin1(action);
        CHECK(keys.keys(id).isEmpty());
        keys.addKey(id, "Ctrl+H");
        CHECK(keys.owner("Ctrl+H") == id);
        keys.removeKey(id, "Ctrl+H");
    }
}

TEST_CASE("key map: keys that type or move in the score are refused") {
    const KeyMap keys;
    for (const char* key : {"H",
                            "Shift+H",
                            "1",
                            "Shift+1",
                            "Left",
                            "Shift+Right",
                            "Del",
                            "Return",
                            "Esc",
                            "Tab",
                            "PgDown",
                            "Ctrl+Left",
                            "Ctrl+Up",
                            "Alt+2",
                            "Alt+Down",
                            "Ctrl+3",
                            "Ctrl+Del",
                            "Shift+Ctrl+Right",
                            "Shift+Alt+Up",
                            ""}) {
        INFO(key);
        CHECK_FALSE(keys.refusal(QString::fromLatin1(key)).isEmpty());
    }
    for (const char* key : {"Ctrl+H", "Alt+H", "Ctrl+Shift+9", "F5", "Shift+F5", "Space", "End",
                            "Ctrl+8", "Ctrl+Tab", "/"}) {
        INFO(key);
        CHECK(keys.refusal(QString::fromLatin1(key)).isEmpty());
    }
    // Two keys one after the other are not one key.
    CHECK_FALSE(keys.refusal(QStringLiteral("Ctrl+K, Ctrl+C")).isEmpty());
}

TEST_CASE("key map: Ctrl and Alt with a character are AltGr on many keyboards") {
    // Windows takes AltGr for Ctrl and Alt: Ctrl+Alt+0 is "}" on a German
    // keyboard, Ctrl+Alt+E "€" on most European ones.
    const KeyMap keys;
    for (const char* key : {"Ctrl+Alt+0", "Ctrl+Alt+E", "Ctrl+Alt+Q", "Ctrl+Alt+Shift+7",
                            "Ctrl+Alt+-", "Ctrl+Alt++", "Ctrl+Alt+\\"}) {
        INFO(key);
        CHECK_FALSE(keys.refusal(QString::fromLatin1(key)).isEmpty());
    }
    for (const char* key :
         {"Ctrl+Alt+Right", "Ctrl+Alt+Home", "Ctrl+Alt+F5", "Ctrl+Shift+0", "Alt+0", "Alt+E"}) {
        INFO(key);
        CHECK(keys.refusal(QString::fromLatin1(key)).isEmpty());
    }
    // None of the keys by default is AltGr.
    CHECK(keys.keys(QStringLiteral("layout.spacedAsOthers")) ==
          QStringList{QStringLiteral("Ctrl+Alt+Home")});
}

TEST_CASE("key map: the keys that open the menus are theirs, in the language shown") {
    const QStringList english{"&File",  "&Edit",   "&View",  "&Note", "&Measure",
                              "Trac&k", "&Layout", "&Sound", "&Help"};
    const QStringList spanish{"&Archivo", "&Edición", "&Ver",    "&Nota", "&Compás",
                              "&Pista",   "&Formato", "&Sonido", "A&yuda"};
    // macOS opens no menu with a letter and Alt.
    const bool letters = !QKeySequence::mnemonic(QStringLiteral("&File")).isEmpty();
    const auto refused = [letters](const KeyMap& keys, const char* key) {
        return keys.refusal(QString::fromLatin1(key)).isEmpty() != letters;
    };
    KeyMap keys;
    CHECK(keys.refusal(QStringLiteral("Alt+F")).isEmpty());
    keys.setMenuTitles(english);
    for (const char* key :
         {"Alt+F", "Alt+E", "Alt+V", "Alt+N", "Alt+M", "Alt+K", "Alt+L", "Alt+S", "Alt+H"}) {
        INFO(key);
        CHECK(refused(keys, key));
    }
    if (letters) {
        CHECK(keys.refusal(QStringLiteral("Alt+F")).contains(QStringLiteral("File")));
        keys.addKey(QStringLiteral("file.new"), QStringLiteral("Alt+F"));
        CHECK(keys.isDefault(QStringLiteral("file.new")));
    }
    // Only the letter with Alt alone is the menu's.
    for (const char* key : {"Alt+A", "Alt+Shift+F", "Ctrl+Shift+F"}) {
        INFO(key);
        CHECK(keys.refusal(QString::fromLatin1(key)).isEmpty());
    }
    keys.setMenuTitles(spanish);
    CHECK(refused(keys, "Alt+A"));
    CHECK(refused(keys, "Alt+Y"));
    CHECK(keys.refusal(QStringLiteral("Alt+H")).isEmpty());

    // No menu takes the keys a set gives a command.
    for (const QStringList& titles : {english, spanish}) {
        keys.setMenuTitles(titles);
        for (const QString& preset : KeyMap::presets()) {
            for (const QString& command : KeyMap::defaultCommands()) {
                for (const QString& key : KeyMap::defaultKeys(command, preset)) {
                    INFO(preset.toStdString()
                         << " " << command.toStdString() << " " << key.toStdString());
                    CHECK(keys.refusal(key).isEmpty());
                }
            }
        }
    }
}

TEST_CASE("key map: a digit or a sign that took Shift to type is kept without it") {
    const KeyMap keys;
    // Ctrl, Shift and the key of 1 on AZERTY: Qt matches it as Ctrl+1.
    CHECK(keys.portable(Qt::Key_1, Qt::ControlModifier | Qt::ShiftModifier) ==
          QStringLiteral("Ctrl+1"));
    CHECK(keys.portable(Qt::Key_0, Qt::AltModifier | Qt::ShiftModifier) == QStringLiteral("Alt+0"));
    // Ctrl, Shift and = on an American keyboard: Ctrl++, the zoom's key.
    CHECK(keys.portable(Qt::Key_Plus, Qt::ControlModifier | Qt::ShiftModifier) ==
          QStringLiteral("Ctrl++"));
    CHECK(keys.owner(keys.portable(Qt::Key_Plus, Qt::ControlModifier | Qt::ShiftModifier)) ==
          QStringLiteral("view.zoomIn"));
    CHECK(keys.portable(Qt::Key_Exclam, Qt::ControlModifier | Qt::ShiftModifier) ==
          QStringLiteral("Ctrl+!"));
    // A letter keeps its Shift, and so do the keys that type nothing.
    CHECK(keys.portable(Qt::Key_S, Qt::ControlModifier | Qt::ShiftModifier) ==
          QStringLiteral("Ctrl+Shift+S"));
    CHECK(keys.portable(Qt::Key_F5, Qt::ShiftModifier) == QStringLiteral("Shift+F5"));
    CHECK(keys.portable(Qt::Key_Return, Qt::ControlModifier | Qt::ShiftModifier) ==
          QStringLiteral("Ctrl+Shift+Return"));
    CHECK(keys.portable(Qt::Key_Up, Qt::ControlModifier | Qt::ShiftModifier) ==
          QStringLiteral("Ctrl+Shift+Up"));
    // A shifted digit alone still types in the score.
    CHECK_FALSE(keys.refusal(keys.portable(Qt::Key_1, Qt::ShiftModifier)).isEmpty());
}

TEST_CASE("key map: a tooltip names the keys when there are some") {
    const KeyMap keys;
    CHECK(keys.tip(QStringLiteral("Close song"), QString()) == QStringLiteral("Close song"));
    CHECK(keys.tip(QStringLiteral("Close song"), QStringLiteral("Ctrl+W")) ==
          QStringLiteral("Close song\x1f"
                         "Ctrl+W"));
    // Shift with Tab is written as the keys pressed, not as Backtab.
    CHECK(keys.label(QStringLiteral("Ctrl+Shift+Backtab")) ==
          keys.label(QStringLiteral("Ctrl+Shift+Tab")));
}

TEST_CASE("key map: a key event pressed one key, Enter as Return and the keypad as what it types") {
    const KeyMap keys;
    CHECK(keys.portable(Qt::Key_K, Qt::ControlModifier) == QStringLiteral("Ctrl+K"));
    CHECK(keys.portable(Qt::Key_5, Qt::ControlModifier | Qt::KeypadModifier) ==
          QStringLiteral("Ctrl+5"));
    CHECK(keys.portable(Qt::Key_Enter, Qt::ControlModifier) == QStringLiteral("Ctrl+Return"));
    CHECK(keys.portable(Qt::Key_F7, Qt::NoModifier) == QStringLiteral("F7"));
    CHECK(keys.portable(Qt::Key_Control, Qt::ControlModifier).isEmpty());
    CHECK(keys.portable(Qt::Key_Shift, Qt::ShiftModifier).isEmpty());
}

TEST_CASE("key map: a key given to another command leaves the one that had it") {
    KeyMap keys;
    int changes = 0;
    QObject::connect(&keys, &KeyMap::changed, [&changes] { ++changes; });
    keys.addKey(QStringLiteral("edit.chord"), QStringLiteral("Ctrl+M"));
    CHECK(changes == 1);
    CHECK(keys.keys(QStringLiteral("edit.chord")) ==
          QStringList({QStringLiteral("Ctrl+K"), QStringLiteral("Ctrl+M")}));
    CHECK(keys.keys(QStringLiteral("edit.measure")).isEmpty());
    CHECK(keys.owner(QStringLiteral("Ctrl+M")) == QStringLiteral("edit.chord"));
    CHECK_FALSE(keys.isDefault(QStringLiteral("edit.chord")));
    CHECK_FALSE(keys.isDefault(QStringLiteral("edit.measure")));
    CHECK(keys.labels().value(QStringLiteral("edit.measure")).toString().isEmpty());
    CHECK(keys.sequences().value(QStringLiteral("edit.measure")).toStringList().isEmpty());
    CHECK(keys.anyChosen());

    // A key that types is not given; one the command has changes nothing.
    keys.addKey(QStringLiteral("edit.chord"), QStringLiteral("K"));
    keys.addKey(QStringLiteral("edit.chord"), QStringLiteral("Ctrl+K"));
    CHECK(changes == 1);

    // A command without keys by default can have some.
    keys.addKey(QStringLiteral("edit.mix"), QStringLiteral("Ctrl+Shift+M"));
    CHECK(keys.keys(QStringLiteral("edit.mix")) == QStringList{QStringLiteral("Ctrl+Shift+M")});
    CHECK(keys.labels().value(QStringLiteral("edit.mix")).toString() ==
          keys.label(QStringLiteral("Ctrl+Shift+M")));

    // Restoring a command takes its keys back from where they went.
    keys.restore(QStringLiteral("edit.measure"));
    CHECK(keys.keys(QStringLiteral("edit.measure")) == QStringList{QStringLiteral("Ctrl+M")});
    CHECK(keys.isDefault(QStringLiteral("edit.chord")));
    keys.removeKey(QStringLiteral("sound.play"), QStringLiteral("Space"));
    CHECK(keys.keys(QStringLiteral("sound.play")).isEmpty());
    CHECK(keys.owner(QStringLiteral("Space")).isEmpty());
    keys.restoreAll();
    CHECK_FALSE(keys.anyChosen());
    CHECK(keys.keys(QStringLiteral("sound.play")) == QStringList{QStringLiteral("Space")});
    CHECK(keys.keys(QStringLiteral("edit.mix")).isEmpty());
}

TEST_CASE("key map: the keys chosen are kept for the next start while remembered") {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const QString file = dir.filePath(QStringLiteral("keys.ini"));
    {
        // Not remembered: nothing is written.
        KeyMap keys;
        keys.setSettingsFile(file);
        keys.addKey(QStringLiteral("edit.text"), QStringLiteral("F6"));
    }
    {
        KeyMap keys;
        keys.setSettingsFile(file);
        keys.setRemember(true);
        CHECK(keys.isDefault(QStringLiteral("edit.text")));
        keys.addKey(QStringLiteral("edit.text"), QStringLiteral("F6"));
        keys.removeKey(QStringLiteral("sound.stop"), QStringLiteral("Home"));
        keys.addKey(QStringLiteral("edit.lyrics"), QStringLiteral("Ctrl+Shift+Return"));
    }
    KeyMap keys;
    keys.setSettingsFile(file);
    int changes = 0;
    QObject::connect(&keys, &KeyMap::changed, [&changes] { ++changes; });
    keys.setRemember(true);
    CHECK(changes == 1);
    CHECK(keys.keys(QStringLiteral("edit.text")) ==
          QStringList({QStringLiteral("Ctrl+T"), QStringLiteral("F6")}));
    CHECK(keys.keys(QStringLiteral("sound.stop")).isEmpty());
    CHECK(keys.owner(QStringLiteral("Ctrl+Shift+Return")) == QStringLiteral("edit.lyrics"));
    CHECK(keys.keys(QStringLiteral("layout.pageBreak")).isEmpty());
    CHECK(keys.isDefault(QStringLiteral("file.open")));
    keys.restoreAll();

    KeyMap again;
    again.setSettingsFile(file);
    again.setRemember(true);
    CHECK_FALSE(again.anyChosen());
}

TEST_CASE("key map: two programs open at once each keep the keys they chose") {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const QString file = dir.filePath(QStringLiteral("keys.ini"));
    const auto started = [&file](KeyMap& keys) {
        keys.setSettingsFile(file);
        keys.setRemember(true);
    };
    KeyMap one;
    KeyMap other;
    started(one);
    started(other);
    one.addKey(QStringLiteral("edit.text"), QStringLiteral("F6"));
    other.addKey(QStringLiteral("edit.lyrics"), QStringLiteral("F7"));
    // Neither knows of the other's: one key runs one command at the next start.
    one.addKey(QStringLiteral("sound.stop"), QStringLiteral("F8"));
    other.addKey(QStringLiteral("file.open"), QStringLiteral("F8"));

    KeyMap next;
    started(next);
    CHECK(next.owner(QStringLiteral("F6")) == QStringLiteral("edit.text"));
    CHECK(next.owner(QStringLiteral("F7")) == QStringLiteral("edit.lyrics"));
    CHECK(next.keys(QStringLiteral("sound.stop")).contains(QStringLiteral("F8")) !=
          next.keys(QStringLiteral("file.open")).contains(QStringLiteral("F8")));

    // Back to its default there, a command leaves the settings and nothing else does.
    one.restore(QStringLiteral("edit.text"));
    KeyMap last;
    started(last);
    CHECK(last.isDefault(QStringLiteral("edit.text")));
    CHECK(last.owner(QStringLiteral("F7")) == QStringLiteral("edit.lyrics"));
}

TEST_CASE("key map: the keyboard guide names keys the score keeps and the window's commands") {
    const KeyMap keys;
    const QString notAKey = keys.refusal(QString());
    const auto sections = keyboardGuide();
    REQUIRE(sections.size() == 7);
    int effects = 0;
    QSet<QString> commands;
    for (const auto& section : sections) {
        INFO(section.title.toStdString());
        CHECK_FALSE(section.title.isEmpty());
        CHECK_FALSE(section.lines.empty());
        effects += section.effects ? 1 : 0;
        for (const auto& line : section.lines) {
            INFO(line.what.toStdString());
            CHECK_FALSE(line.what.isEmpty());
            if (section.title == QStringLiteral("Lyrics")) {
                continue; // read by the lyric sheet's field, over the score
            }
            // A line shows the score's own keys or a command's, not both.
            CHECK(line.keys.isEmpty() != line.command.isEmpty());
            if (line.through) {
                CHECK(line.keys.size() == 2);
            }
            for (const QString& key : line.keys) {
                INFO(key.toStdString());
                // One key each, which no command can be given: the score has
                // it whatever the player chose.
                CHECK(QKeySequence(key, QKeySequence::PortableText).count() == 1);
                CHECK_FALSE(keys.refusal(key).isEmpty());
                CHECK(keys.refusal(key) != notAKey);
                CHECK(keys.owner(key).isEmpty());
            }
            if (!line.command.isEmpty()) {
                INFO(line.command.toStdString());
                CHECK(KeyMap::defaultCommands().contains(line.command));
                CHECK_FALSE(commands.contains(line.command));
                commands.insert(line.command);
            }
        }
    }
    // The note effects follow one part, the palette's.
    CHECK(effects == 1);
    CHECK(commands.contains(QStringLiteral("view.songAndTracks")));
    CHECK(commands.contains(QStringLiteral("edit.preferences")));
}

TEST_CASE("key map: the keyboard guide shows a command's keys as the player gives them") {
    KeyMap keys;
    // The keys of the line for `command` in the guide as shown, or of the
    // line whose text is `what`.
    const auto shown = [&keys](const QString& command, const QString& what) {
        QStringList found;
        const auto guide = keyboardGuide();
        const QVariantList sections = keys.guide();
        REQUIRE(sections.size() == static_cast<qsizetype>(guide.size()));
        for (std::size_t part = 0; part < guide.size(); ++part) {
            const QVariantList lines = sections.at(static_cast<qsizetype>(part))
                                           .toMap()
                                           .value(QStringLiteral("lines"))
                                           .toList();
            REQUIRE(lines.size() == static_cast<qsizetype>(guide[part].lines.size()));
            for (std::size_t at = 0; at < guide[part].lines.size(); ++at) {
                const auto& line = guide[part].lines[at];
                if ((!command.isEmpty() && line.command == command) ||
                    (!what.isEmpty() && line.what == what)) {
                    const QVariantMap made = lines.at(static_cast<qsizetype>(at)).toMap();
                    CHECK(made.value(QStringLiteral("what")).toString() == line.what);
                    CHECK(made.value(QStringLiteral("through")).toBool() == line.through);
                    found = made.value(QStringLiteral("keys")).toStringList();
                }
            }
        }
        return found;
    };
    const QString play = QStringLiteral("sound.play");
    CHECK(shown(play, {}) == QStringList{keys.label(QStringLiteral("Space"))});
    keys.addKey(play, QStringLiteral("F9"));
    CHECK(shown(play, {}) ==
          QStringList({keys.label(QStringLiteral("Space")), keys.label(QStringLiteral("F9"))}));
    keys.removeKey(play, QStringLiteral("Space"));
    keys.removeKey(play, QStringLiteral("F9"));
    CHECK(shown(play, {}).isEmpty());
    keys.restoreAll();
    // The score's own keys stay as they are, as the platform writes them.
    const auto guide = keyboardGuide();
    const auto& measures = guide.front().lines.at(1);
    CHECK(shown({}, measures.what) == QStringList({keys.label(QStringLiteral("Ctrl+Left")),
                                                   keys.label(QStringLiteral("Ctrl+Right"))}));
    CHECK(KeyMap::defaultCommands().contains(QStringLiteral("roll.togglePlayedMode")));
    CHECK(KeyMap::defaultCommands().contains(QStringLiteral("roll.resetTiming")));
    CHECK(KeyMap::defaultCommands().contains(QStringLiteral("roll.quantize")));
    CHECK(KeyMap::defaultCommands().contains(QStringLiteral("roll.humanize")));
    CHECK_FALSE(shown(QStringLiteral("roll.togglePlayedMode"), {}).isEmpty());
    CHECK_FALSE(shown(QStringLiteral("roll.resetTiming"), {}).isEmpty());
    CHECK_FALSE(shown(QStringLiteral("roll.quantize"), {}).isEmpty());
    CHECK_FALSE(shown(QStringLiteral("roll.humanize"), {}).isEmpty());
}

TEST_CASE("key map: every preset is collision-free and accepted by refusal") {
    CHECK(KeyMap::presets() ==
          QStringList({QStringLiteral("ghostnote"), QStringLiteral("guitar-pro"),
                       QStringLiteral("musescore"), QStringLiteral("dorico")}));
    CHECK(KeyMap::presetLabel(QStringLiteral("unknown")).isEmpty());
    CHECK(KeyMap::defaultKeys(QStringLiteral("file.open"), QStringLiteral("unknown")).isEmpty());

    KeyMap keys;
    CHECK(keys.preset() == QStringLiteral("ghostnote"));
    for (const QString& preset : KeyMap::presets()) {
        INFO(preset.toStdString());
        CHECK_FALSE(KeyMap::presetLabel(preset).isEmpty());
        keys.setPreset(preset);
        CHECK(keys.preset() == preset);
        CHECK_FALSE(keys.anyChosen());

        QSet<QString> taken;
        for (const QString& command : KeyMap::defaultCommands()) {
            INFO(command.toStdString());
            const QStringList defaults = KeyMap::defaultKeys(command, preset);
            CHECK_FALSE(defaults.isEmpty());
            CHECK(keys.isDefault(command));
            CHECK(keys.keys(command) == defaults);
            for (const QString& key : defaults) {
                INFO(key.toStdString());
                CHECK_FALSE(taken.contains(key));
                taken.insert(key);
                CHECK(keys.refusal(key).isEmpty());
                CHECK(keys.owner(key) == command);
            }
        }
    }

    keys.setPreset(QStringLiteral("guitar-pro"));
    CHECK(keys.keys(QStringLiteral("edit.measure")) == QStringList{QStringLiteral("Ctrl+T")});
    CHECK(keys.keys(QStringLiteral("edit.text")) == QStringList{QStringLiteral("Alt+T")});
    CHECK(keys.keys(QStringLiteral("view.songAndTracks")) == QStringList{QStringLiteral("F3")});
    CHECK(keys.keys(QStringLiteral("view.pianoRoll")) == QStringList{QStringLiteral("F7")});
    CHECK(keys.keys(QStringLiteral("sound.loop")) == QStringList{QStringLiteral("F9")});

    keys.setPreset(QStringLiteral("musescore"));
    CHECK(keys.keys(QStringLiteral("edit.redo")) == QStringList{QStringLiteral("Ctrl+Shift+Z")});
    CHECK(keys.keys(QStringLiteral("edit.lyrics")) == QStringList{QStringLiteral("Ctrl+L")});
    CHECK(keys.keys(QStringLiteral("sound.loop")) == QStringList{QStringLiteral("Ctrl+Shift+L")});
    CHECK(keys.keys(QStringLiteral("view.noteEffects")) == QStringList{QStringLiteral("F9")});
    CHECK(keys.keys(QStringLiteral("view.songAndTracks")) == QStringList{QStringLiteral("F10")});
    CHECK(keys.keys(QStringLiteral("layout.pageBreak")) ==
          QStringList{QStringLiteral("Ctrl+Return")});
    CHECK(keys.keys(QStringLiteral("layout.systemBreak")) ==
          QStringList{QStringLiteral("Ctrl+Shift+Return")});

    keys.setPreset(QStringLiteral("dorico"));
    CHECK(keys.keys(QStringLiteral("edit.redo")) == QStringList{QStringLiteral("Ctrl+Shift+Z")});
    CHECK(keys.keys(QStringLiteral("edit.chord")) == QStringList{QStringLiteral("Alt+Shift+Q")});
    CHECK(keys.keys(QStringLiteral("edit.text")) == QStringList{QStringLiteral("Alt+Shift+X")});
    CHECK(keys.keys(QStringLiteral("edit.lyrics")) == QStringList{QStringLiteral("Alt+Shift+L")});
    CHECK(keys.keys(QStringLiteral("view.songAndTracks")) == QStringList{QStringLiteral("Ctrl+1")});
    CHECK(keys.keys(QStringLiteral("view.pianoRoll")) == QStringList{QStringLiteral("Ctrl+8")});
    CHECK(keys.keys(QStringLiteral("sound.loop")) == QStringList{QStringLiteral("Ctrl+Shift+L")});
}

TEST_CASE("key map: chosen keys always win over preset defaults and restore to the active preset") {
    KeyMap keys;
    int presetChanges = 0;
    int mapChanges = 0;
    QObject::connect(&keys, &KeyMap::presetChanged, [&presetChanges] { ++presetChanges; });
    QObject::connect(&keys, &KeyMap::changed, [&mapChanges] { ++mapChanges; });

    // Unknown preset is ignored without signals.
    keys.setPreset(QStringLiteral("not-a-preset"));
    CHECK(keys.preset() == QStringLiteral("ghostnote"));
    CHECK(presetChanges == 0);
    CHECK(mapChanges == 0);

    // Give edit.chord Alt+C and F9 (unused in Ghostnote, used by sound.loop in Guitar Pro).
    keys.addKey(QStringLiteral("edit.chord"), QStringLiteral("Alt+C"));
    keys.addKey(QStringLiteral("edit.chord"), QStringLiteral("F9"));
    CHECK(keys.keys(QStringLiteral("edit.chord")) ==
          QStringList({QStringLiteral("Ctrl+K"), QStringLiteral("Alt+C"), QStringLiteral("F9")}));

    // Switch to Guitar Pro: chosen keys win; sound.loop yields F9 without becoming customized.
    keys.setPreset(QStringLiteral("guitar-pro"));
    CHECK(presetChanges == 1);
    CHECK(keys.keys(QStringLiteral("edit.chord")) ==
          QStringList({QStringLiteral("Ctrl+K"), QStringLiteral("Alt+C"), QStringLiteral("F9")}));
    CHECK_FALSE(keys.isDefault(QStringLiteral("edit.chord")));
    CHECK(keys.owner(QStringLiteral("F9")) == QStringLiteral("edit.chord"));
    CHECK(keys.keys(QStringLiteral("sound.loop")).isEmpty());
    CHECK(keys.labels().value(QStringLiteral("sound.loop")).toString().isEmpty());
    CHECK(keys.sequences().value(QStringLiteral("sound.loop")).toStringList().isEmpty());
    CHECK(keys.isDefault(QStringLiteral("sound.loop")));
    // Unchosen commands switch cleanly to Guitar Pro's defaults.
    CHECK(keys.keys(QStringLiteral("edit.measure")) == QStringList{QStringLiteral("Ctrl+T")});
    CHECK(keys.isDefault(QStringLiteral("edit.measure")));

    // Switch to Dorico (whose edit.chord default is Alt+Shift+Q): chosen keys still win!
    keys.setPreset(QStringLiteral("dorico"));
    CHECK(presetChanges == 2);
    CHECK(keys.keys(QStringLiteral("edit.chord")) ==
          QStringList({QStringLiteral("Ctrl+K"), QStringLiteral("Alt+C"), QStringLiteral("F9")}));
    CHECK_FALSE(keys.isDefault(QStringLiteral("edit.chord")));
    CHECK(keys.owner(QStringLiteral("Alt+Shift+Q")).isEmpty());
    CHECK(keys.keys(QStringLiteral("view.pianoRoll")) == QStringList{QStringLiteral("Ctrl+8")});

    // Restoring edit.chord restores it to Dorico's default, not Ghostnote's.
    keys.restore(QStringLiteral("edit.chord"));
    CHECK(keys.isDefault(QStringLiteral("edit.chord")));
    CHECK(keys.keys(QStringLiteral("edit.chord")) == QStringList{QStringLiteral("Alt+Shift+Q")});
    CHECK(keys.owner(QStringLiteral("Alt+Shift+Q")) == QStringLiteral("edit.chord"));

    // Switch back to Guitar Pro, customize a key, and restoreAll() -> active preset defaults.
    keys.setPreset(QStringLiteral("guitar-pro"));
    keys.addKey(QStringLiteral("edit.chord"), QStringLiteral("F9"));
    CHECK(keys.keys(QStringLiteral("sound.loop")).isEmpty());
    keys.restoreAll();
    CHECK_FALSE(keys.anyChosen());
    CHECK(keys.preset() == QStringLiteral("guitar-pro"));
    CHECK(keys.keys(QStringLiteral("edit.chord")) == QStringList{QStringLiteral("Ctrl+K")});
    CHECK(keys.keys(QStringLiteral("sound.loop")) == QStringList{QStringLiteral("F9")});
    CHECK(keys.owner(QStringLiteral("F9")) == QStringLiteral("sound.loop"));
}

TEST_CASE("key map: active preset and chosen overrides persist in settings") {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const QString file = dir.filePath(QStringLiteral("preset_keys.ini"));

    {
        KeyMap keys;
        keys.setSettingsFile(file);
        keys.setRemember(true);
        keys.addKey(QStringLiteral("edit.chord"), QStringLiteral("F6"));
        // Give edit.chord F9 while on Ghostnote, then switch to MuseScore where F9 belongs to
        // view.noteEffects.
        keys.addKey(QStringLiteral("edit.chord"), QStringLiteral("F9"));
        keys.setPreset(QStringLiteral("musescore"));
    }

    {
        QSettings raw(file, QSettings::IniFormat);
        CHECK(raw.value(QStringLiteral("keyPreset")).toString() == QStringLiteral("musescore"));
    }

    {
        KeyMap reloaded;
        reloaded.setSettingsFile(file);
        int presetChanges = 0;
        QObject::connect(&reloaded, &KeyMap::presetChanged, [&presetChanges] { ++presetChanges; });
        reloaded.setRemember(true);
        CHECK(presetChanges == 1);
        CHECK(reloaded.preset() == QStringLiteral("musescore"));
        CHECK(reloaded.keys(QStringLiteral("edit.lyrics")) ==
              QStringList{QStringLiteral("Ctrl+L")});
        CHECK(reloaded.isDefault(QStringLiteral("edit.lyrics")));
        CHECK(reloaded.keys(QStringLiteral("edit.chord")) ==
              QStringList({QStringLiteral("Ctrl+K"), QStringLiteral("F6"), QStringLiteral("F9")}));
        CHECK(reloaded.owner(QStringLiteral("F9")) == QStringLiteral("edit.chord"));
        CHECK(reloaded.keys(QStringLiteral("view.noteEffects")).isEmpty());
        CHECK(reloaded.isDefault(QStringLiteral("view.noteEffects")));

        // Stealing a preset key directly marks the robbed command as customized too.
        reloaded.addKey(QStringLiteral("edit.chord"), QStringLiteral("Ctrl+L"));
        CHECK_FALSE(reloaded.isDefault(QStringLiteral("edit.lyrics")));
        CHECK(reloaded.keys(QStringLiteral("edit.lyrics")).isEmpty());

        reloaded.restoreAll();
        reloaded.setPreset(QStringLiteral("ghostnote"));
        CHECK_FALSE(reloaded.anyChosen());
    }

    {
        // Returning to "ghostnote" removes keyPreset; an unknown value falls back to "ghostnote".
        QSettings raw(file, QSettings::IniFormat);
        CHECK_FALSE(raw.contains(QStringLiteral("keyPreset")));
        raw.setValue(QStringLiteral("keyPreset"), QStringLiteral("unknown-preset"));
    }

    KeyMap fallback;
    fallback.setSettingsFile(file);
    fallback.setRemember(true);
    CHECK(fallback.preset() == QStringLiteral("ghostnote"));
}

TEST_CASE("key map: what a preset changes is told beside Ghostnote's own keys") {
    const KeyMap map;
    for (const QString& preset : KeyMap::presets()) {
        CAPTURE(preset.toStdString());
        const QVariantList changes = map.presetKeys(preset);
        CHECK_FALSE(changes.isEmpty());
        for (const QVariant& change : changes) {
            const QVariantMap row = change.toMap();
            const QString command = row.value(QStringLiteral("command")).toString();
            CHECK(row.value(QStringLiteral("keys")).toString() ==
                  map.label(KeyMap::defaultKeys(command, preset).value(0)));
            CHECK((row.value(QStringLiteral("keys")) == row.value(QStringLiteral("own"))) ==
                  (KeyMap::defaultKeys(command, preset).value(0) ==
                   KeyMap::defaultKeys(command).value(0)));
        }
    }
    CHECK(map.presetKeys(QStringLiteral("none")).isEmpty());
}
