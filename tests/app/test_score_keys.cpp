// SPDX-License-Identifier: AGPL-3.0-or-later
// The score's own keys (ADR-0032, ADR-0050, ADR-0202): each rule through
// ScoreKeys, without a window, against the same edit made through the
// document's interface; the keyboard guide and KeyMap against the rules.
#include <ghostnote/core/piano_roll.hpp>

#include "caret_editor.hpp"
#include "key_map.hpp"
#include "keyboard_guide.hpp"
#include "score_document.hpp"
#include "score_key_rules.hpp"
#include "score_keys.hpp"
#include "songs_to_edit.hpp"
#include <QKeyCombination>
#include <QKeySequence>
#include <QString>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/generators/catch_generators_range.hpp>

#include <algorithm>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace {

using ghostnote::app::CaretEditor;
using ghostnote::app::KeyMap;
using ghostnote::app::ScoreDocument;
using ghostnote::app::ScoreKeyRule;
using ghostnote::app::ScoreKeys;
using ghostnote::app::testing::kSongsToEdit;
using ghostnote::app::testing::SongToEdit;
using Move = ScoreDocument::CaretMove;

constexpr Qt::KeyboardModifiers kNone = Qt::NoModifier;
constexpr Qt::KeyboardModifiers kCtrl = Qt::ControlModifier;
constexpr Qt::KeyboardModifiers kAlt = Qt::AltModifier;
constexpr Qt::KeyboardModifiers kShift = Qt::ShiftModifier;

// A song to press keys in, with a note at its caret.
struct Pressed {
    SongToEdit song;
    ScoreKeys keys;
    int pages = 0;

    explicit Pressed(const char* source) : song(source) {
        keys.setDocument(&song.score);
        keys.setEditor(&song.editor);
        QObject::connect(&keys, &ScoreKeys::pageTurned, [this](int step) { pages += step; });
        REQUIRE(song.editor.caretPitched());
        if (song.editor.caretFretted()) {
            song.score.typeDigit(5);
        } else {
            song.editor.typeNoteName(0, false);
        }
        REQUIRE(song.laidOut());
    }

    bool press(int key, Qt::KeyboardModifiers modifiers, const QString& text = {}) {
        const bool handled = keys.press(key, static_cast<int>(modifiers.toInt()), text);
        REQUIRE(song.laidOut());
        return handled;
    }
};

// What a key does, written as the call on the document or the editor that the
// rule stands for.
struct Rule {
    const char* name;
    int key;
    Qt::KeyboardModifiers modifiers;
    const char* text;
    std::function<void(SongToEdit&)> does;
};

std::vector<Rule> rules() {
    std::vector<Rule> all;
    const auto add = [&all](const char* name, int key, Qt::KeyboardModifiers modifiers,
                            const char* text, std::function<void(SongToEdit&)> does) {
        all.push_back({name, key, modifiers, text, std::move(does)});
    };
    add("Alt+2 picks voice 2", Qt::Key_2, kAlt, "2",
        [](SongToEdit& s) { s.score.setCaretVoice(2); });
    add("Alt+Shift+3 is Alt+3 on AZERTY", Qt::Key_3, kAlt | kShift, "3",
        [](SongToEdit& s) { s.score.setCaretVoice(3); });
    add("Alt+Up raises a semitone", Qt::Key_Up, kAlt, "",
        [](SongToEdit& s) { s.editor.shiftPitch(1); });
    add("Alt+Down lowers a semitone", Qt::Key_Down, kAlt, "",
        [](SongToEdit& s) { s.editor.shiftPitch(-1); });
    add("Ctrl+Alt+Up raises an octave", Qt::Key_Up, kCtrl | kAlt, "",
        [](SongToEdit& s) { s.editor.shiftPitch(12); });
    add("Ctrl+Alt+Down lowers an octave", Qt::Key_Down, kCtrl | kAlt, "",
        [](SongToEdit& s) { s.editor.shiftPitch(-12); });
    add("Shift+Right selects a measure more", Qt::Key_Right, kShift, "",
        [](SongToEdit& s) { s.score.extendSelection(1); });
    add("Shift+Left selects a measure less", Qt::Key_Left, kShift, "",
        [](SongToEdit& s) { s.score.extendSelection(-1); });
    add("E types the note E", Qt::Key_E, kNone, "e",
        [](SongToEdit& s) { s.editor.typeNoteName(2, false); });
    add("Shift+G adds G to the chord", Qt::Key_G, kShift, "G",
        [](SongToEdit& s) { s.editor.typeNoteName(4, true); });
    add("H is hammer-on or pull-off", Qt::Key_H, kNone, "h",
        [](SongToEdit& s) { s.editor.toggleEffect(s.editor.effectForKey(QStringLiteral("H"))); });
    add("> is an accent", Qt::Key_Greater, kShift, ">",
        [](SongToEdit& s) { s.editor.toggleEffect(s.editor.effectForKey(QStringLiteral(">"))); });
    add("7 types a fret", Qt::Key_7, kNone, "7", [](SongToEdit& s) { s.score.typeDigit(7); });
    add("Ctrl+3 is a triplet", Qt::Key_3, kCtrl, "",
        [](SongToEdit& s) { s.score.setInputTuplet(3); });
    add("Ctrl+Shift+5 is Ctrl+5 on AZERTY", Qt::Key_5, kCtrl | kShift, "",
        [](SongToEdit& s) { s.score.setInputTuplet(5); });
    add("Right is the next beat", Qt::Key_Right, kNone, "",
        [](SongToEdit& s) { s.score.moveCaret(Move::NextBeat); });
    add("Left is the beat before", Qt::Key_Left, kNone, "",
        [](SongToEdit& s) { s.score.moveCaret(Move::PreviousBeat); });
    add("Ctrl+Right is the next measure", Qt::Key_Right, kCtrl, "",
        [](SongToEdit& s) { s.score.moveCaret(Move::NextMeasure); });
    add("Ctrl+Left is the measure before", Qt::Key_Left, kCtrl, "",
        [](SongToEdit& s) { s.score.moveCaret(Move::PreviousMeasure); });
    add("Ctrl+Shift+Right is the next measure too", Qt::Key_Right, kCtrl | kShift, "",
        [](SongToEdit& s) { s.score.moveCaret(Move::NextMeasure); });
    add("Up is the string above", Qt::Key_Up, kNone, "",
        [](SongToEdit& s) { s.score.moveCaret(Move::StringUp); });
    add("Down is the string below", Qt::Key_Down, kNone, "",
        [](SongToEdit& s) { s.score.moveCaret(Move::StringDown); });
    add("Ctrl+Up moves the note up a string", Qt::Key_Up, kCtrl, "",
        [](SongToEdit& s) { s.editor.moveToString(true); });
    add("Ctrl+Down moves the note down a string", Qt::Key_Down, kCtrl, "",
        [](SongToEdit& s) { s.editor.moveToString(false); });
    add("Delete deletes the note", Qt::Key_Delete, kNone, "",
        [](SongToEdit& s) { s.editor.deleteAtCaret(); });
    add("Backspace deletes the note", Qt::Key_Backspace, kNone, "",
        [](SongToEdit& s) { s.editor.deleteAtCaret(); });
    add("Ctrl+Delete deletes the beat", Qt::Key_Delete, kCtrl, "",
        [](SongToEdit& s) { s.editor.deleteBeat(); });
    add("Ctrl+Backspace deletes the beat", Qt::Key_Backspace, kCtrl, "",
        [](SongToEdit& s) { s.editor.deleteBeat(); });
    add("Insert puts a rest", Qt::Key_Insert, kNone, "",
        [](SongToEdit& s) { s.editor.insertRest(); });
    add("R puts a rest", Qt::Key_R, kNone, "r", [](SongToEdit& s) { s.editor.insertRest(); });
    add("Return toggles the drum hit", Qt::Key_Return, kNone, "\r",
        [](SongToEdit& s) { s.editor.toggleDrum(); });
    add("Enter toggles the drum hit", Qt::Key_Enter, kNone, "\r",
        [](SongToEdit& s) { s.editor.toggleDrum(); });
    add("+ is a longer duration", Qt::Key_Plus, kNone, "+",
        [](SongToEdit& s) { s.score.longerDuration(); });
    add("- is a shorter duration", Qt::Key_Minus, kNone, "-",
        [](SongToEdit& s) { s.score.shorterDuration(); });
    add(". is a dot", Qt::Key_Period, kNone, ".", [](SongToEdit& s) { s.score.toggleDot(); });
    return all;
}

} // namespace

TEST_CASE("score keys: each rule does what the document's own call does", "[app][keys]") {
    const char* source = GENERATE(from_range(kSongsToEdit));
    for (const Rule& rule : rules()) {
        INFO(source << ": " << rule.name);
        Pressed pressed(source);
        Pressed twin(source);
        REQUIRE(pressed.press(rule.key, rule.modifiers, QString::fromLatin1(rule.text)));
        rule.does(twin.song);
        REQUIRE(twin.song.laidOut());
        CHECK(*pressed.song.score.song() == *twin.song.score.song());
        CHECK(pressed.song.score.caret() == twin.song.score.caret());
        CHECK(pressed.song.score.hasSelection() == twin.song.score.hasSelection());
        CHECK(pressed.song.editor.caretEffects() == twin.song.editor.caretEffects());
    }
}

TEST_CASE("score keys: some rules show in the caret, not only in the song", "[app][keys]") {
    Pressed p("band.gp");
    CHECK(p.press(Qt::Key_2, kAlt));
    CHECK(p.song.score.caretVoice() == 2);
    CHECK(p.press(Qt::Key_3, kAlt | kShift)); // AZERTY: the digit takes Shift
    CHECK(p.song.score.caretVoice() == 3);
    const int measure = p.song.score.caretMeasure();
    CHECK(p.press(Qt::Key_Right, kCtrl));
    CHECK(p.song.score.caretMeasure() == measure + 1);
    CHECK(p.press(Qt::Key_Left, kCtrl));
    CHECK(p.song.score.caretMeasure() == measure);
    CHECK(p.press(Qt::Key_Right, kShift));
    CHECK(p.song.score.hasSelection());
    // Escape lets the measures go.
    CHECK(p.press(Qt::Key_Escape, kNone));
    CHECK_FALSE(p.song.score.hasSelection());
}

TEST_CASE("score keys: Escape is the score's only with something selected", "[app][keys]") {
    Pressed p("new");
    CHECK_FALSE(p.press(Qt::Key_Escape, kNone));
    CHECK(p.press(Qt::Key_Right, kShift));
    REQUIRE(p.song.score.hasSelection());
    CHECK(p.press(Qt::Key_Escape, kNone));
    CHECK_FALSE(p.song.score.hasSelection());
}

TEST_CASE("score keys: a key that edits a note edits every note selected", "[app][keys]") {
    struct Case {
        const char* name;
        int key;
        Qt::KeyboardModifiers modifiers;
        std::function<void(ScoreDocument&)> does;
    };
    const std::vector<Case> cases{
        {"Delete", Qt::Key_Delete, kNone, [](ScoreDocument& s) { s.removeRollSelection(); }},
        {"Backspace", Qt::Key_Backspace, kNone, [](ScoreDocument& s) { s.removeRollSelection(); }},
        {"Alt+Up", Qt::Key_Up, kAlt, [](ScoreDocument& s) { s.transposeSelection(1); }},
        {"Ctrl+Alt+Up", Qt::Key_Up, kCtrl | kAlt,
         [](ScoreDocument& s) { s.transposeSelection(12); }},
        {"Ctrl+Down", Qt::Key_Down, kCtrl, [](ScoreDocument& s) { s.shiftRollString(false); }},
        {"+", Qt::Key_Plus, kNone, [](ScoreDocument& s) { s.resizeRollSelectionBy(1); }},
        {"-", Qt::Key_Minus, kNone, [](ScoreDocument& s) { s.resizeRollSelectionBy(-1); }},
    };
    // Two notes in the first measure, both selected.
    const auto chosen = [](Pressed& p) {
        ScoreDocument& score = p.song.score;
        score.addRollNoteAt(0, 0, 0, 0, 1, 2, 60);
        REQUIRE(p.song.laidOut());
        score.selectRollNote(0, 0, 0, 0, 0, 0);
        score.navigateRollNote(static_cast<int>(ScoreDocument::RollDirection::Right), true);
        REQUIRE(score.rollSelectionCount() == 2);
    };
    for (const Case& one : cases) {
        INFO(one.name);
        Pressed pressed("new");
        Pressed twin("new");
        chosen(pressed);
        chosen(twin);
        const auto before = *pressed.song.score.song();
        CHECK(pressed.press(one.key, one.modifiers));
        one.does(twin.song.score);
        REQUIRE(twin.song.laidOut());
        CHECK_FALSE(*pressed.song.score.song() == before);
        CHECK(*pressed.song.score.song() == *twin.song.score.song());
        CHECK(pressed.song.score.rollSelection() == twin.song.score.rollSelection());
    }

    // An effect goes on both when one of them has it already.
    Pressed mixed("new");
    chosen(mixed);
    const auto muted = [&mixed] {
        const auto& notes = mixed.song.score.rollSelection();
        return std::ranges::count_if(notes, [&mixed](const ghostnote::core::RollNoteRef& note) {
            return ghostnote::core::noteAt(*mixed.song.score.song(), note)->effects.palmMute;
        });
    };
    const auto both = mixed.song.score.rollSelection();
    mixed.song.score.setRollSelection({both.front()});
    CHECK(mixed.press(Qt::Key_P, kNone, "p"));
    mixed.song.score.setRollSelection(both);
    REQUIRE(muted() == 1);
    CHECK(mixed.press(Qt::Key_P, kNone, "p"));
    CHECK(muted() == 2);
    CHECK(mixed.press(Qt::Key_P, kNone, "p"));
    CHECK(muted() == 0);

    // Escape lets the notes go, and changes nothing else.
    Pressed p("new");
    chosen(p);
    const auto before = *p.song.score.song();
    CHECK(p.press(Qt::Key_Escape, kNone));
    CHECK_FALSE(p.song.score.hasRollSelection());
    CHECK(*p.song.score.song() == before);
    CHECK_FALSE(p.press(Qt::Key_Escape, kNone));
}

TEST_CASE("score keys: the page keys turn the page and nothing else", "[app][keys]") {
    Pressed p("new");
    const auto before = *p.song.score.song();
    CHECK(p.press(Qt::Key_PageDown, kNone));
    CHECK(p.pages == 1);
    CHECK(p.press(Qt::Key_PageUp, kNone));
    CHECK(p.pages == 0);
    CHECK(*p.song.score.song() == before);
    // With a modifier they are the window's (Ctrl+PgDown is the next song).
    CHECK_FALSE(p.press(Qt::Key_PageDown, kCtrl));
    CHECK(p.pages == 0);
}

TEST_CASE("score keys: what the window keeps is not the score's", "[app][keys]") {
    Pressed p("new");
    const auto before = *p.song.score.song();
    CHECK_FALSE(p.press(Qt::Key_Left, kAlt));             // layout: less room
    CHECK_FALSE(p.press(Qt::Key_Right, kAlt));            // layout: more room
    CHECK_FALSE(p.press(Qt::Key_5, kAlt, "5"));           // only 1 to 4 pick a voice
    CHECK_FALSE(p.press(Qt::Key_8, kCtrl, "8"));          // Ctrl+8 is no tuplet (ADR-0050)
    CHECK_FALSE(p.press(Qt::Key_Return, kCtrl));          // layout: a system break
    CHECK_FALSE(p.press(Qt::Key_Plus, kCtrl, "+"));       // zoom
    CHECK_FALSE(p.press(Qt::Key_Z, kCtrl, "\x1a"));       // undo, a Shortcut's
    CHECK_FALSE(p.press(Qt::Key_Up, kCtrl | kShift));     // sound: faster
    CHECK_FALSE(p.press(Qt::Key_Delete, kCtrl | kShift)); // edit: delete measure
    CHECK_FALSE(p.press(Qt::Key_F5, kNone));
    CHECK_FALSE(p.press(Qt::Key_Z, kNone, "z")); // no note effect has Z
    CHECK(*p.song.score.song() == before);
}

TEST_CASE("score keys: nothing happens without a document", "[app][keys]") {
    ScoreKeys keys;
    CHECK_FALSE(keys.press(Qt::Key_Right, kNone, {}));
}

namespace {

// The key, modifiers and text a portable key text such as "Ctrl+Alt+Up" is
// pressed as.
struct Pressing {
    int key;
    Qt::KeyboardModifiers modifiers;
    QString text;
};

Pressing pressing(const QString& portable) {
    const QKeyCombination combination = QKeySequence(portable, QKeySequence::PortableText)[0];
    const int key = combination.key();
    QString text;
    if (key >= Qt::Key_A && key <= Qt::Key_Z) {
        text = QString(QChar(key)).toLower();
        if (combination.keyboardModifiers().testFlag(Qt::ShiftModifier)) {
            text = text.toUpper();
        }
    } else if (key >= Qt::Key_0 && key <= Qt::Key_9) {
        text = QString(QChar(key));
    } else if (key == Qt::Key_Plus || key == Qt::Key_Minus || key == Qt::Key_Period) {
        text = QString(QChar(key));
    }
    return {key, combination.keyboardModifiers(), text};
}

bool anyRuleMatches(const Pressing& p) {
    for (const ScoreKeyRule& rule : ghostnote::app::scoreKeyRules()) {
        if (rule.matches(p.key, p.modifiers, p.text)) {
            return true;
        }
    }
    return false;
}

} // namespace

TEST_CASE("score keys: every key the keyboard guide names for the score is a rule", "[app][keys]") {
    int named = 0;
    for (const auto& section : ghostnote::app::keyboardGuide()) {
        if (section.title == QStringLiteral("Lyrics")) {
            continue; // read by the lyric sheet's field, over the score
        }
        for (const auto& line : section.lines) {
            if (line.keys.isEmpty()) {
                continue; // a command's line: KeyMap's
            }
            for (const QString& key : line.keys) {
                INFO(key.toStdString());
                CHECK(anyRuleMatches(pressing(key)));
                ++named;
            }
        }
    }
    CHECK(named > 30);
}

TEST_CASE("score keys: no command may take a key with Ctrl or Alt that a rule reads",
          "[app][keys]") {
    const KeyMap keys;
    int checked = 0;
    for (const ScoreKeyRule& rule : ghostnote::app::scoreKeyRules()) {
        if (rule.byText) {
            continue;
        }
        for (int key = rule.first; key <= rule.last; ++key) {
            for (const Qt::KeyboardModifiers held : {kCtrl, kAlt, kCtrl | kAlt, kCtrl | kShift,
                                                     kAlt | kShift, kCtrl | kAlt | kShift}) {
                const bool digit = key >= Qt::Key_0 && key <= Qt::Key_9;
                // A digit takes Shift to type on some keyboards: kept without it.
                if (digit && held.testFlag(Qt::ShiftModifier)) {
                    continue;
                }
                const Pressing p{key, held, {}};
                if (!rule.matches(p.key, p.modifiers, p.text)) {
                    continue;
                }
                const QString text = QKeySequence(QKeyCombination(held, static_cast<Qt::Key>(key)))
                                         .toString(QKeySequence::PortableText);
                INFO(text.toStdString());
                CHECK_FALSE(keys.refusal(text).isEmpty());
                ++checked;
            }
        }
    }
    CHECK(checked > 25);
    // What the score does not read stays free.
    for (const char* key : {"Alt+Left", "Alt+Right", "Ctrl+8", "Ctrl+Shift+9", "Alt+5",
                            "Ctrl+Return", "Ctrl+Shift+Up", "Ctrl+Shift+Del"}) {
        INFO(key);
        CHECK(keys.refusal(QString::fromLatin1(key)).isEmpty());
    }
}

TEST_CASE("score keys: no default key of a command is one a rule reads", "[app][keys]") {
    // A command's Shortcut would take the key before the score saw it: the rule
    // would never run, and the guide would promise what the window does not do
    // (Ctrl+Shift+Delete is Edit > Delete measure).
    for (const QString& command : KeyMap::defaultCommands()) {
        for (const QString& key : KeyMap::defaultKeys(command, QStringLiteral("ghostnote"))) {
            INFO(command.toStdString() << ": " << key.toStdString());
            CHECK_FALSE(anyRuleMatches(pressing(key)));
        }
    }
}
