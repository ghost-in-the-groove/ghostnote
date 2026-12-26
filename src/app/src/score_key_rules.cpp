// SPDX-License-Identifier: AGPL-3.0-or-later
#include "score_key_rules.hpp"

#include <algorithm>
#include <array>

namespace ghostnote::app {

namespace {

constexpr Qt::KeyboardModifiers kCtrl = Qt::ControlModifier;
constexpr Qt::KeyboardModifiers kAlt = Qt::AltModifier;
constexpr Qt::KeyboardModifiers kShift = Qt::ShiftModifier;
constexpr Qt::KeyboardModifiers kCtrlAlt = Qt::ControlModifier | Qt::AltModifier;
constexpr Qt::KeyboardModifiers kAll = kCtrlAlt | Qt::ShiftModifier;

using Action = ScoreKeyAction;
using Rule = ScoreKeyRule;

// Ctrl+Shift+Delete is the window's (Measure > Delete the measure), not the beat's.
// Alt with another key than Up, Down and 1 to 4 is not the score's (the
// layout commands have Alt+Left and Alt+Right), so every other rule says
// mustNot Alt.
constexpr auto kRules = std::to_array<Rule>({
    {.action = Action::TurnPage,
     .first = Qt::Key_PageDown,
     .last = Qt::Key_PageDown,
     .mustNot = kAll},
    {.action = Action::TurnPage, .first = Qt::Key_PageUp, .last = Qt::Key_PageUp, .mustNot = kAll},
    {.action = Action::Voice,
     .first = Qt::Key_1,
     .last = Qt::Key_4,
     .must = kAlt,
     .mustNot = kCtrl,
     .shiftFree = true},
    {.action = Action::Transpose, .first = Qt::Key_Up, .last = Qt::Key_Up, .must = kAlt},
    {.action = Action::Transpose, .first = Qt::Key_Down, .last = Qt::Key_Down, .must = kAlt},
    {.action = Action::SelectRight,
     .first = Qt::Key_Right,
     .last = Qt::Key_Right,
     .must = kShift,
     .mustNot = kCtrlAlt},
    {.action = Action::SelectLeft,
     .first = Qt::Key_Left,
     .last = Qt::Key_Left,
     .must = kShift,
     .mustNot = kCtrlAlt},
    {.action = Action::ClearSelection,
     .first = Qt::Key_Escape,
     .last = Qt::Key_Escape,
     .mustNot = kAlt},
    {.action = Action::NoteName, .mustNot = kCtrlAlt, .byText = true},
    {.action = Action::Effect, .mustNot = kCtrlAlt, .byText = true},
    {.action = Action::Digit, .first = Qt::Key_0, .last = Qt::Key_9, .mustNot = kCtrlAlt},
    {.action = Action::Tuplet,
     .first = Qt::Key_2,
     .last = Qt::Key_9,
     .must = kCtrl,
     .mustNot = kAlt,
     .shiftFree = true,
     .except = Qt::Key_8},
    {.action = Action::NextMeasure,
     .first = Qt::Key_Right,
     .last = Qt::Key_Right,
     .must = kCtrl,
     .mustNot = kAlt},
    {.action = Action::PreviousMeasure,
     .first = Qt::Key_Left,
     .last = Qt::Key_Left,
     .must = kCtrl,
     .mustNot = kAlt},
    {.action = Action::NextBeat,
     .first = Qt::Key_Right,
     .last = Qt::Key_Right,
     .mustNot = kCtrlAlt},
    {.action = Action::PreviousBeat,
     .first = Qt::Key_Left,
     .last = Qt::Key_Left,
     .mustNot = kCtrlAlt},
    {.action = Action::StringUp, .first = Qt::Key_Up, .last = Qt::Key_Up, .mustNot = kCtrlAlt},
    {.action = Action::StringDown,
     .first = Qt::Key_Down,
     .last = Qt::Key_Down,
     .mustNot = kCtrlAlt},
    {.action = Action::NoteStringUp,
     .first = Qt::Key_Up,
     .last = Qt::Key_Up,
     .must = kCtrl,
     .mustNot = kAlt | kShift},
    {.action = Action::NoteStringDown,
     .first = Qt::Key_Down,
     .last = Qt::Key_Down,
     .must = kCtrl,
     .mustNot = kAlt | kShift},
    {.action = Action::DeleteBeat,
     .first = Qt::Key_Delete,
     .last = Qt::Key_Delete,
     .must = kCtrl,
     .mustNot = kAlt | kShift},
    {.action = Action::DeleteBeat,
     .first = Qt::Key_Backspace,
     .last = Qt::Key_Backspace,
     .must = kCtrl,
     .mustNot = kAlt},
    {.action = Action::DeleteNote,
     .first = Qt::Key_Delete,
     .last = Qt::Key_Delete,
     .mustNot = kCtrlAlt},
    {.action = Action::DeleteNote,
     .first = Qt::Key_Backspace,
     .last = Qt::Key_Backspace,
     .mustNot = kCtrlAlt},
    {.action = Action::InsertRest, .first = Qt::Key_R, .last = Qt::Key_R, .mustNot = kAll},
    {.action = Action::InsertRest,
     .first = Qt::Key_Insert,
     .last = Qt::Key_Insert,
     .mustNot = kCtrlAlt},
    {.action = Action::ToggleDrum,
     .first = Qt::Key_Return,
     .last = Qt::Key_Enter,
     .mustNot = kCtrlAlt},
    {.action = Action::LongerDuration,
     .first = Qt::Key_Plus,
     .last = Qt::Key_Plus,
     .mustNot = kCtrlAlt},
    {.action = Action::ShorterDuration,
     .first = Qt::Key_Minus,
     .last = Qt::Key_Minus,
     .mustNot = kCtrlAlt},
    {.action = Action::ToggleDot,
     .first = Qt::Key_Period,
     .last = Qt::Key_Period,
     .mustNot = kCtrlAlt},
});

// Whether the rule accepts the modifiers `held` (among Ctrl, Alt and Shift).
bool accepts(const Rule& rule, Qt::KeyboardModifiers held) {
    if (rule.shiftFree) {
        held &= ~kShift;
    }
    return (held & rule.must) == rule.must && (held & rule.mustNot) == Qt::NoModifier;
}

} // namespace

bool ScoreKeyRule::matches(int key, Qt::KeyboardModifiers modifiers, const QString& text) const {
    const Qt::KeyboardModifiers held = modifiers & kAll;
    if (byText) {
        return text.size() == 1 && accepts(*this, held) &&
               (action != Action::NoteName ||
                QStringLiteral("CDEFGAB").contains(text, Qt::CaseInsensitive));
    }
    return key >= first && key <= last && key != except && accepts(*this, held);
}

std::span<const ScoreKeyRule> scoreKeyRules() {
    return kRules;
}

std::vector<QKeyCombination> reservedScoreKeys() {
    constexpr std::array<Qt::KeyboardModifiers, 8> kSets{
        Qt::NoModifier, kCtrl, kAlt, kShift, kCtrlAlt, kCtrl | kShift, kAlt | kShift, kAll};
    std::vector<QKeyCombination> reserved;
    for (const Rule& rule : kRules) {
        if (rule.byText) {
            continue;
        }
        for (int key = rule.first; key <= rule.last; ++key) {
            if (key == rule.except) {
                continue;
            }
            for (const Qt::KeyboardModifiers held : kSets) {
                // Bare keys and Shift's are the letters, digits and signs KeyMap
                // refuses on its own.
                if ((held & kCtrlAlt) == Qt::NoModifier || !accepts(rule, held)) {
                    continue;
                }
                // A digit is kept without the Shift it may take to type.
                const Qt::KeyboardModifiers shown = rule.shiftFree ? held & ~kShift : held;
                const QKeyCombination combination(shown, static_cast<Qt::Key>(key));
                if (std::ranges::find(reserved, combination) == reserved.end()) {
                    reserved.push_back(combination);
                }
            }
        }
    }
    return reserved;
}

} // namespace ghostnote::app
