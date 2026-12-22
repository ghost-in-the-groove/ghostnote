// SPDX-License-Identifier: AGPL-3.0-or-later
// The symbols of the note at the caret, for the menu one opens where it is
// drawn (ADR-0476).
#pragma once

#include <ghostnote/core/entry.hpp>
#include <ghostnote/notation/symbol_note.hpp>

#include "score_document.hpp"
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

#include <functional>
#include <optional>
#include <vector>

namespace ghostnote::app {

/// The symbols of the note at a document's caret, one of them looked at: what
/// it is called, the forms the note may have it in and how to take it off.
/// Each change is an edit of the song, entered through the document, and can
/// be undone. How every symbol of its kind is drawn is not here but in
/// SymbolPreferences.
class NoteSymbols : public QObject {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ghostnote::app::ScoreDocument* document READ document WRITE setDocument NOTIFY
                   documentChanged)
    /// The symbols of the note, by name (notation::symbolName()).
    Q_PROPERTY(QStringList symbols READ symbols NOTIFY changed)
    /// The one looked at: the one asked for while the note has it, else the
    /// first; empty when the note has none.
    Q_PROPERTY(QString symbol READ symbol WRITE setSymbol NOTIFY changed)
    /// What it is on this note: "Pull-off", "Wide vibrato".
    Q_PROPERTY(QString title READ title NOTIFY changed)
    /// The measure of the note, from 1.
    Q_PROPERTY(int measure READ measure NOTIFY changed)
    /// How many beats in a row have it, for a symbol written once for a
    /// passage (palm mute, let ring); 0 for one of a note.
    Q_PROPERTY(int passage READ passage NOTIFY changed)
    /// The forms it may have: groups with a `name` (empty when it needs none)
    /// and `choices`, each a `name` and whether it is `on`; `many` when more
    /// than one of the group may be on. Empty for a symbol of one form.
    Q_PROPERTY(QVariantList forms READ forms NOTIFY changed)

public:
    using QObject::QObject;

    [[nodiscard]] ScoreDocument* document() const { return document_; }
    void setDocument(ScoreDocument* document);

    [[nodiscard]] QStringList symbols() const;
    [[nodiscard]] QString symbol() const;
    void setSymbol(const QString& symbol);
    [[nodiscard]] QString title() const;
    [[nodiscard]] int measure() const;
    [[nodiscard]] int passage() const;
    [[nodiscard]] QVariantList forms() const;

    /// Gives the note choice `choice` of group `group` of `forms`; in a group
    /// of `many`, one that is on goes off.
    Q_INVOKABLE void choose(int group, int choice);
    /// Takes the symbol off the note, or off its whole passage.
    Q_INVOKABLE void remove();

signals:
    void documentChanged();
    void changed();

private:
    using Make = std::function<core::Entry(const core::Song&, const core::Caret&)>;
    struct Choice {
        QString name;
        bool on = false;
        Make make;
    };
    struct Group {
        QString name;
        std::vector<Choice> choices;
        bool many = false;
    };

    /// The song being edited when the caret has a place in it, else null.
    [[nodiscard]] const core::Song* song() const;
    [[nodiscard]] const core::Caret& caret() const { return document_->session().caret(); }
    [[nodiscard]] std::optional<notation::SymbolKind> kind() const;
    [[nodiscard]] std::vector<Group> groups() const;
    void enter(const Make& make);

    QPointer<ScoreDocument> document_;
    QString asked_;
};

} // namespace ghostnote::app
