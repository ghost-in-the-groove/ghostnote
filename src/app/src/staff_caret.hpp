// SPDX-License-Identifier: AGPL-3.0-or-later
// The caret on a staff of notation (ADR-0491).
#pragma once

#include "caret_editor.hpp"
#include "score_document.hpp"
#include <QObject>
#include <QPointer>
#include <QString>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

#include <optional>
#include <vector>

namespace ghostnote::app {

/// While it is on the notation, the caret marks a note to write there: a step
/// of the staff at the document's caret beat. On a tablature the document's
/// caret marks a string and this one is not active. Where one presses, one
/// writes: the view tells it the clicks and the keys first, and what it does
/// not take goes on to the document's.
class StaffCaret : public QObject {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ghostnote::app::ScoreDocument* document READ document WRITE setDocument NOTIFY
                   documentChanged)
    Q_PROPERTY(ghostnote::app::CaretEditor* editor MEMBER editor_ NOTIFY documentChanged)
    /// Whether the caret is on the notation.
    Q_PROPERTY(bool active READ active NOTIFY changed)
    /// The note it marks, empty while it marks none on the page: "x" and "y"
    /// (the centre of its notehead), "top" and "bottom" (the staff's outer
    /// lines), "space" (its line space), "name" ("E5") and "there" (whether
    /// the beat has it already).
    Q_PROPERTY(QVariantMap place READ place NOTIFY changed)

public:
    explicit StaffCaret(QObject* parent = nullptr);

    [[nodiscard]] ScoreDocument* document() const { return document_; }
    void setDocument(ScoreDocument* document);
    [[nodiscard]] bool active() const { return active_; }
    [[nodiscard]] const QVariantMap& place() const { return place_; }

    /// A second click: puts the note marked when (x, y) of page `page`, in
    /// staff spaces, is its place and the beat does not have it. Whether it did.
    Q_INVOKABLE bool write(int page, double x, double y);
    /// The document's caret was put where (x, y) is: this one marks the note
    /// there on a staff of notation, the beat's nearest one with `onNote`, and
    /// lets go on any other.
    Q_INVOKABLE void mark(int page, double x, double y, bool onNote);
    /// Carries out a key pressed with `modifiers`, typing `text`; false when
    /// it is not this caret's. Up on the first string goes to the notation, a
    /// digit back to the tablature.
    Q_INVOKABLE bool press(int key, int modifiers, const QString& text);
    /// The caret's note was moved to another pitch: marks it there.
    Q_INVOKABLE void follow();
    /// Back to the tablature.
    Q_INVOKABLE void leave();

signals:
    void documentChanged();
    void changed();

private:
    [[nodiscard]] std::vector<core::RollNoteRef> notes() const;
    /// The note of the beat written nearest to `step`.
    [[nodiscard]] std::optional<int> nearestNote(int step) const;
    /// The place of `written` on the page shown, if the staff's notation is.
    [[nodiscard]] std::optional<notation::NotePlace> placeOf(int written) const;
    [[nodiscard]] bool tablatureShown() const;
    void set(bool active, int written);
    void put(int written, bool addToChord);
    /// Chooses the beat's note that is marked, unless something is chosen
    /// already. Whether it did.
    bool chooseMarked();
    /// The document's caret or its page changed.
    void refresh();
    void show();

    QPointer<ScoreDocument> document_;
    CaretEditor* editor_ = nullptr;
    bool active_ = false;
    int written_ = 0;
    /// The caret whose note it last marked.
    core::Caret at_;
    QVariantMap place_;
};

} // namespace ghostnote::app
