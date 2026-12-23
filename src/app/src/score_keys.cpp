// SPDX-License-Identifier: AGPL-3.0-or-later
#include "score_keys.hpp"

#include "score_key_rules.hpp"

namespace ghostnote::app {

ScoreKeys::ScoreKeys(QObject* parent) : QObject(parent) {}

void ScoreKeys::setDocument(ScoreDocument* document) {
    if (document_ != document) {
        document_ = document;
        emit documentChanged();
    }
}

void ScoreKeys::setEditor(CaretEditor* editor) {
    if (editor_ != editor) {
        editor_ = editor;
        emit editorChanged();
    }
}

bool ScoreKeys::press(int key, int modifiers, const QString& text) {
    if (!document_ || !editor_ || document_->pageCount() == 0) {
        return false;
    }
    ScoreDocument& score = *document_;
    CaretEditor& editor = *editor_;
    const Qt::KeyboardModifiers held(modifiers);
    const bool control = held.testFlag(Qt::ControlModifier);
    const bool shift = held.testFlag(Qt::ShiftModifier);
    using Action = ScoreKeyAction;
    using Move = ScoreDocument::CaretMove;
    // A key that edits a note edits the ones selected, as in the piano roll.
    const bool notes = score.hasRollSelection();

    for (const ScoreKeyRule& rule : scoreKeyRules()) {
        if (!rule.matches(key, held, text)) {
            continue;
        }
        switch (rule.action) {
        case Action::TurnPage:
            emit pageTurned(key == Qt::Key_PageDown ? 1 : -1);
            return true;
        case Action::Voice:
            score.setCaretVoice(key - Qt::Key_0);
            break;
        case Action::Transpose: {
            const int semitones = (key == Qt::Key_Up ? 1 : -1) * (control ? 12 : 1);
            if (notes || score.hasSelection()) {
                score.transposeSelection(semitones);
            } else {
                editor.shiftPitch(semitones);
            }
            break;
        }
        case Action::SelectRight:
            score.extendSelection(1);
            break;
        case Action::SelectLeft:
            score.extendSelection(-1);
            break;
        case Action::ClearSelection:
            // With nothing to let go of, Escape is not the score's.
            if (notes || score.hasSelection()) {
                score.clearSelection();
            } else if (score.hasHighlights()) {
                score.clearHighlights();
            } else {
                continue;
            }
            return true; // the caret stays, in view or not
        case Action::NoteName:
            editor.typeNoteName(
                static_cast<int>(QStringLiteral("CDEFGAB").indexOf(text, 0, Qt::CaseInsensitive)),
                shift);
            break;
        case Action::Effect: {
            const int effect = editor.effectForKey(text);
            if (effect < 0) {
                continue;
            }
            editor.toggleEffect(effect);
            break;
        }
        case Action::Digit:
            score.typeDigit(key - Qt::Key_0);
            break;
        case Action::Tuplet:
            score.setInputTuplet(key - Qt::Key_0);
            break;
        case Action::NextMeasure:
            score.moveCaret(Move::NextMeasure);
            break;
        case Action::PreviousMeasure:
            score.moveCaret(Move::PreviousMeasure);
            break;
        case Action::NextBeat:
            score.moveCaret(Move::NextBeat);
            break;
        case Action::PreviousBeat:
            score.moveCaret(Move::PreviousBeat);
            break;
        case Action::StringUp:
            score.moveCaret(Move::StringUp);
            break;
        case Action::StringDown:
            score.moveCaret(Move::StringDown);
            break;
        case Action::NoteStringUp:
            notes ? score.shiftRollString(true) : editor.moveToString(true);
            break;
        case Action::NoteStringDown:
            notes ? score.shiftRollString(false) : editor.moveToString(false);
            break;
        case Action::DeleteBeat:
            editor.deleteBeat();
            break;
        case Action::DeleteNote:
            notes ? score.removeRollSelection() : editor.deleteAtCaret();
            break;
        case Action::InsertRest:
            editor.insertRest();
            break;
        case Action::ToggleDrum:
            editor.toggleDrum();
            break;
        case Action::LongerDuration:
            score.longerDuration();
            break;
        case Action::ShorterDuration:
            score.shorterDuration();
            break;
        case Action::ToggleDot:
            score.toggleDot();
            break;
        }
        emit caretMoved();
        return true;
    }
    return false;
}

} // namespace ghostnote::app
