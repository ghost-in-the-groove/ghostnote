// SPDX-License-Identifier: AGPL-3.0-or-later
// The note one clicked, and what is dragged on it to change its symbols
// (ADR-0476).
#pragma once

#include <ghostnote/core/entry.hpp>
#include <ghostnote/notation/symbol_handles.hpp>

#include "score_document.hpp"
#include <QObject>
#include <QPointF>
#include <QPointer>
#include <QVariantList>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

#include <optional>
#include <vector>

namespace ghostnote::app {

/// The note picked with the pointer, for the score to offer its techniques
/// beside it, and the handles of its symbols: the top of a bend goes up and
/// down, the end of a vibrato too, and the end of a palm mute along the notes.
/// It lets go of the note when the caret leaves it. A drag tells what it would
/// do and is one undo step when it ends.
class NoteHandles : public QObject {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ghostnote::app::ScoreDocument* document READ document WRITE setDocument NOTIFY
                   documentChanged)
    /// Whether a note is held: picked, and the caret on it still.
    Q_PROPERTY(bool held READ held NOTIFY changed)
    /// The handles of its symbols, each its `kind` (notation::symbolName()) and
    /// where it is, `x` and `y` in staff spaces on the caret's page.
    Q_PROPERTY(QVariantList handles READ handles NOTIFY changed)
    /// Whether it has a symbol, of its own or of its beat, for the menu of its
    /// symbols to show (notation::symbolsAt()).
    Q_PROPERTY(bool marked READ marked NOTIFY changed)

public:
    using QObject::QObject;

    [[nodiscard]] ScoreDocument* document() const { return document_; }
    void setDocument(ScoreDocument* document);
    [[nodiscard]] bool held() const { return held_.has_value(); }
    [[nodiscard]] QVariantList handles() const;
    [[nodiscard]] bool marked() const;

    /// Holds the note at the caret, if there is one.
    Q_INVOKABLE void hold();
    Q_INVOKABLE void release();
    /// What dragging handle `handle` to `to`, in staff spaces on the page,
    /// makes of its symbol: "label", in words. Does it when `apply`.
    Q_INVOKABLE QVariantMap drag(int handle, QPointF to, bool apply);

signals:
    void documentChanged();
    void changed();

private:
    void look();

    QPointer<ScoreDocument> document_;
    std::optional<core::Caret> held_;
    std::vector<notation::SymbolHandle> handles_;
};

} // namespace ghostnote::app
