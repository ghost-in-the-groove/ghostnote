// SPDX-License-Identifier: AGPL-3.0-or-later
// The score's own keys, written once: which key, with which modifiers, does
// what in the score view (ADR-0032, ADR-0050, ADR-0202). ScoreKeys carries the
// rules out; KeyMap keeps the keys they use from the commands.
#pragma once

#include <QKeyCombination>
#include <QString>
#include <Qt>

#include <span>
#include <vector>

namespace ghostnote::app {

/// What a key of the score does.
enum class ScoreKeyAction {
    TurnPage,   // Page Down and Page Up, as a page-turner pedal types them (ADR-0199)
    Voice,      // Alt+1 to 4: the voice typing goes into
    Transpose,  // Alt+Up or Down: what is selected, or the caret's note; Ctrl an octave
    SelectLeft, // Shift+Left: one more measure selected
    SelectRight,
    ClearSelection, // Escape, with something selected or marked
    NoteName,       // A to G type that note; with Shift it joins the beat's chord
    Effect,         // a letter or sign that toggles a note effect (ADR-0038)
    Digit,          // 0 to 9: a fret
    Tuplet,         // Ctrl+2 to 9 but 8: that tuplet, or none (ADR-0050)
    NextMeasure,
    PreviousMeasure,
    NextBeat,
    PreviousBeat,
    StringUp,
    StringDown,
    NoteStringUp, // Ctrl+Up: the selected notes, or the caret's, go to the string above
    NoteStringDown,
    DeleteBeat,
    DeleteNote, // Delete or Backspace: the selected notes, or the caret's
    InsertRest,
    ToggleDrum, // Return: on drums, the lane's hit
    LongerDuration,
    ShorterDuration,
    ToggleDot,
};

/// One rule: `action` for the keys `first` to `last` held with every modifier
/// of `must` and none of `mustNot`, among Ctrl, Alt and Shift. A rule by text
/// has no key: it reads the characters typed.
struct ScoreKeyRule {
    ScoreKeyAction action;
    Qt::Key first = Qt::Key_unknown;
    Qt::Key last = Qt::Key_unknown;
    Qt::KeyboardModifiers must = Qt::NoModifier;
    Qt::KeyboardModifiers mustNot = Qt::NoModifier;
    /// A digit that took Shift to type (AZERTY) is the same key: Shift does
    /// not count.
    bool shiftFree = false;
    /// A key of the range the rule leaves out.
    Qt::Key except = Qt::Key_unknown;
    /// Whether the rule reads the text typed rather than the key.
    bool byText = false;

    /// Whether a key pressed with `modifiers` and typing `text` is the rule's.
    [[nodiscard]] bool matches(int key, Qt::KeyboardModifiers modifiers, const QString& text) const;
};

/// The rules, in the order they are tried: the first that matches decides.
[[nodiscard]] std::span<const ScoreKeyRule> scoreKeyRules();

/// The keys with Ctrl or Alt that the rules read, which no command may take:
/// the score keeps them whatever the player chooses.
[[nodiscard]] std::vector<QKeyCombination> reservedScoreKeys();

} // namespace ghostnote::app
