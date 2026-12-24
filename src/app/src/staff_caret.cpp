// SPDX-License-Identifier: AGPL-3.0-or-later
#include "staff_caret.hpp"

#include <ghostnote/core/percussion.hpp>
#include <ghostnote/core/piano_roll.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/notation/caret.hpp>
#include <ghostnote/notation/score_notes.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace ghostnote::app {

namespace {

// How far from the staff's top line the caret goes, in its steps: about four
// ledger lines on each side.
constexpr int kOver = 12;
constexpr int kUnder = 17;
constexpr int kStaffSteps = 8; // from the top line to the bottom one
constexpr int kOctave = 7;

int stepUnderTop(const notation::NotePlace& place) {
    return static_cast<int>(std::lround((place.head.y - place.top) / (place.space / 2)));
}

} // namespace

StaffCaret::StaffCaret(QObject* parent) : QObject(parent) {}

void StaffCaret::setDocument(ScoreDocument* document) {
    if (document == document_) {
        return;
    }
    if (document_) {
        document_->disconnect(this);
    }
    document_ = document;
    if (document_) {
        connect(document_, &ScoreDocument::caretChanged, this, &StaffCaret::refresh);
        connect(document_, &ScoreDocument::songReplaced, this, &StaffCaret::leave);
    }
    leave();
    emit documentChanged();
}

std::vector<core::RollNoteRef> StaffCaret::notes() const {
    std::vector<core::RollNoteRef> found;
    const core::Song* song = document_ ? document_->editedSong() : nullptr;
    if (song == nullptr || !core::hasCaret(*song)) {
        return found;
    }
    const core::Caret at = core::clampCaret(*song, document_->caret());
    const auto& beats =
        song->track(at.track).staff(at.staff).measure(at.measure).voices[at.voice].beats;
    if (at.beat < beats.size()) {
        for (std::size_t n = 0; n < beats[at.beat].notes.size(); ++n) {
            found.push_back({.track = at.track,
                             .staff = at.staff,
                             .measure = at.measure,
                             .voice = at.voice,
                             .beat = at.beat,
                             .note = n});
        }
    }
    return found;
}

std::optional<int> StaffCaret::nearestNote(int step) const {
    std::optional<int> nearest;
    for (const core::RollNoteRef& note : notes()) {
        const std::optional<int> written = notation::writtenStep(*document_->editedSong(), note);
        if (written && (!nearest || std::abs(*written - step) < std::abs(*nearest - step))) {
            nearest = written;
        }
    }
    return nearest;
}

std::optional<notation::NotePlace> StaffCaret::placeOf(int written) const {
    const auto page = document_ ? document_->page(document_->caretPage()) : nullptr;
    const auto song = document_ ? document_->song() : nullptr;
    const notation::EngravingFont* font = ScoreDocument::musicFont();
    if (!page || !song || font == nullptr) {
        return std::nullopt;
    }
    return notation::writtenPlace(*page, *song, document_->caret(), written, *font);
}

bool StaffCaret::tablatureShown() const {
    const auto page = document_ ? document_->page(document_->caretPage()) : nullptr;
    const auto staff = page ? notation::caretStaff(*page, document_->caret()) : std::nullopt;
    return staff && staff->view == notation::StaffView::Tablature;
}

void StaffCaret::set(bool active, int written) {
    active_ = active;
    written_ = written;
    if (document_) {
        at_ = document_->caret();
    }
    show();
}

void StaffCaret::show() {
    QVariantMap map;
    if (active_) {
        if (const auto place = placeOf(written_)) {
            const int octave =
                static_cast<int>(std::floor(written_ / static_cast<double>(kOctave)));
            map.insert(QStringLiteral("x"), place->head.x);
            map.insert(QStringLiteral("y"), place->head.y);
            map.insert(QStringLiteral("top"), place->top);
            map.insert(QStringLiteral("bottom"), place->bottom);
            map.insert(QStringLiteral("space"), place->space);
            map.insert(QStringLiteral("name"),
                       QString(QStringLiteral("CDEFGAB").at(written_ - kOctave * octave)) +
                           QString::number(octave));
            map.insert(QStringLiteral("there"), nearestNote(written_) == written_);
        }
    }
    place_ = std::move(map);
    emit changed();
}

void StaffCaret::refresh() {
    if (!active_) {
        return;
    }
    if (!document_->busy() && !placeOf(written_)) {
        leave(); // another track, or its notation no longer shows
        return;
    }
    const core::Caret now = document_->caret();
    const bool moved = now.track != at_.track || now.staff != at_.staff ||
                       now.measure != at_.measure || now.voice != at_.voice || now.beat != at_.beat;
    set(true, moved ? nearestNote(written_).value_or(written_) : written_);
}

void StaffCaret::leave() {
    if (active_ || !place_.isEmpty()) {
        set(false, written_);
    }
}

void StaffCaret::follow() {
    const core::Song* song = active_ && document_ ? document_->editedSong() : nullptr;
    if (song == nullptr) {
        return;
    }
    const std::vector<core::RollNoteRef> on = document_->hasRollSelection()
                                                  ? document_->rollSelection()
                                                  : core::notesAtCaret(*song, document_->caret());
    if (!on.empty()) {
        set(true, notation::writtenStep(*song, on.front()).value_or(written_));
    }
}

bool StaffCaret::write(int page, double x, double y) {
    if (!active_ || !document_ || page != document_->caretPage()) {
        return false;
    }
    const QVariantMap under = document_->notePlaceAt(page, x, y);
    if (place_.value(QStringLiteral("there")).toBool() ||
        under.value(QStringLiteral("written"), -1).toInt() != written_ ||
        std::abs(under.value(QStringLiteral("x")).toDouble() -
                 place_.value(QStringLiteral("x")).toDouble()) > 0.01 ||
        under.value(QStringLiteral("top")) != place_.value(QStringLiteral("top"))) {
        return false;
    }
    put(written_, false);
    return true;
}

void StaffCaret::mark(int page, double x, double y, bool onNote) {
    const QVariantMap under = document_ ? document_->notePlaceAt(page, x, y) : QVariantMap{};
    if (under.isEmpty()) {
        leave();
        return;
    }
    const int written = under.value(QStringLiteral("written")).toInt();
    set(true, onNote ? nearestNote(written).value_or(written) : written);
}

bool StaffCaret::chooseMarked() {
    if (!active_ || document_->hasSelection() || document_->hasRollSelection()) {
        return false;
    }
    const std::vector<core::RollNoteRef> all = notes();
    const auto marked = std::ranges::find_if(all, [this](const core::RollNoteRef& note) {
        return notation::writtenStep(*document_->editedSong(), note) == written_;
    });
    if (marked == all.end()) {
        return false;
    }
    document_->setRollSelection({*marked});
    return true;
}

void StaffCaret::put(int written, bool addToChord) {
    if (editor_ != nullptr) {
        editor_->putWritten(written, addToChord);
        set(true, written);
    }
}

bool StaffCaret::press(int key, int modifiers, const QString& text) {
    if (!document_ || document_->pageCount() == 0) {
        return false;
    }
    const Qt::KeyboardModifiers held(modifiers);
    if (held & (Qt::ControlModifier | Qt::AltModifier)) {
        // The document's, which moves the note marked rather than its string's.
        if (held.testFlag(Qt::AltModifier) && (key == Qt::Key_Up || key == Qt::Key_Down)) {
            chooseMarked();
        }
        return false;
    }
    const bool shift = held.testFlag(Qt::ShiftModifier);
    if ((key == Qt::Key_Up || key == Qt::Key_Down) && !shift) {
        const bool up = key == Qt::Key_Up;
        if (!active_) {
            if (tablatureShown() && (!up || document_->caret().string > 1)) {
                return false;
            }
            // On the beat's note, or the bottom line: the nearest to the tablature.
            const auto staff = placeOf(0);
            if (!staff) {
                return false;
            }
            const int bottom = stepUnderTop(*staff) - kStaffSteps;
            document_->endTyping();
            document_->clearRollSelection();
            set(true, nearestNote(bottom).value_or(bottom));
            return true;
        }
        const int next = written_ + (up ? 1 : -1);
        const auto place = placeOf(next);
        // Back towards the staff from any distance: the beat's note may be further.
        if (place && (up ? stepUnderTop(*place) >= -kOver : stepUnderTop(*place) <= kUnder)) {
            document_->endTyping();
            document_->clearRollSelection(); // the mark leaves the note a click chose
            set(true, next);
        }
        return true;
    }
    if (!active_) {
        return false;
    }
    if (key == Qt::Key_Return || key == Qt::Key_Enter) {
        put(written_, shift);
        return true;
    }
    const qsizetype step =
        text.size() == 1 ? QStringLiteral("CDEFGAB").indexOf(text, 0, Qt::CaseInsensitive) : -1;
    if (step >= 0) {
        // The nearest one of that name to the note marked.
        int written = written_ - kOctave / 2;
        while (((written % kOctave) + kOctave) % kOctave != step) {
            ++written;
        }
        put(written, shift);
        return true;
    }
    if (key == Qt::Key_Delete || key == Qt::Key_Backspace) {
        std::vector<core::RollNoteRef> gone = notes();
        if (editor_ == nullptr || gone.empty() || document_->hasSelection() ||
            document_->hasRollSelection()) {
            return false;
        }
        if (!chooseMarked()) {
            document_->setRollSelection(std::move(gone));
        }
        editor_->deleteAtCaret();
        return true;
    }
    if (key >= Qt::Key_0 && key <= Qt::Key_9 && tablatureShown()) {
        leave(); // a fret: the tablature's
    }
    return false;
}

} // namespace ghostnote::app
