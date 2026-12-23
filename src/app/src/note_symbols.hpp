// SPDX-License-Identifier: AGPL-3.0-or-later
// The symbols of the note at the caret, for the menu one opens where it is
// drawn (ADR-0476).
#pragma once

#include <ghostnote/notation/symbol_note.hpp>

#include "score_document.hpp"
#include "symbol_catalogue.hpp"
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

#include <optional>
#include <string_view>
#include <vector>

namespace ghostnote::app {

/// The symbols of the note at a document's caret, one of them looked at: what
/// it is called, what the catalogue of symbols has for it (ADR-0477) and how
/// to take it off. Each change goes on every note chosen, as from the panel
/// beside the score, and can be undone. How every symbol of its kind is drawn
/// is not here but in SymbolPreferences.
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
    /// What it may be: groups with a `name` (empty when it needs none) and
    /// `choices`, each a `name`, whether it is `on` (every note chosen has it)
    /// and the `refusal` that says why none of them can; `many` when more than
    /// one of the group may be on. Empty for a symbol of one form.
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

    /// Gives the notes choice `choice` of group `group` of `forms`; in a group
    /// of `many`, one they all have goes off.
    Q_INVOKABLE void choose(int group, int choice);
    /// Takes the symbol off the notes, or off their whole passages.
    Q_INVOKABLE void remove();

signals:
    void documentChanged();
    void changed();

private:
    struct Choice {
        Symbol symbol = Symbol::Tie;
        std::string_view form{}; ///< empty for an amount alone
        int amount = 0;          ///< in cents, 0 for a form
        QString name;
        bool on = false;
        QString refusal{};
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
    /// offered(), kept until something changes.
    [[nodiscard]] const std::vector<Group>& groups() const;
    [[nodiscard]] std::vector<Group> offered() const;
    void refresh();

    QPointer<ScoreDocument> document_;
    QString asked_;
    mutable std::optional<std::vector<Group>> groups_;
};

} // namespace ghostnote::app
