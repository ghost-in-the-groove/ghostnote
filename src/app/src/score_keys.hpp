// SPDX-License-Identifier: AGPL-3.0-or-later
// The score's own keys carried out: a key pressed in the score view becomes an
// edit or a caret move on the document, by the rules of score_key_rules.hpp.
// The view only forwards the event and brings the caret into view.
#pragma once

#include "caret_editor.hpp"
#include "score_document.hpp"
#include <QObject>
#include <QPointer>
#include <QString>
#include <QtQml/qqmlregistration.h>

namespace ghostnote::app {

class ScoreKeys : public QObject {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ScoreDocument* document READ document WRITE setDocument NOTIFY documentChanged)
    Q_PROPERTY(CaretEditor* editor READ editor WRITE setEditor NOTIFY editorChanged)

public:
    explicit ScoreKeys(QObject* parent = nullptr);

    [[nodiscard]] ScoreDocument* document() const { return document_; }
    void setDocument(ScoreDocument* document);
    [[nodiscard]] CaretEditor* editor() const { return editor_; }
    void setEditor(CaretEditor* editor);

    /// Carries out the key `key` pressed with `modifiers` (Qt::Key and
    /// Qt::KeyboardModifiers as numbers), typing `text`. Whether it was the
    /// score's, so that the view accepts the event. Nothing happens before a
    /// song is shown. The page keys only say so, through pageTurned().
    Q_INVOKABLE bool press(int key, int modifiers, const QString& text);

signals:
    void documentChanged();
    void editorChanged();
    /// Page Down (1) or Page Up (-1) was pressed: the view turns its page.
    void pageTurned(int step);
    /// An edit or a move was made: the caret should show.
    void caretMoved();

private:
    QPointer<ScoreDocument> document_;
    QPointer<CaretEditor> editor_;
};

} // namespace ghostnote::app
