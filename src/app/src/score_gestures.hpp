// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <ghostnote/core/entry.hpp>
#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/piano_roll.hpp>

#include "score_document.hpp"
#include <QObject>
#include <QPointF>
#include <QPointer>
#include <QRectF>
#include <QVariantList>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

#include <cstddef>
#include <optional>
#include <vector>

namespace ghostnote::app {

class ScoreGestures : public QObject {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(
        ScoreDocument* document READ document WRITE setDocument NOTIFY documentChanged REQUIRED)
    Q_PROPERTY(bool hasBeats READ hasBeats NOTIFY beatsChanged)
    /// Counts the beats selected, for a view to ask again what they cover.
    Q_PROPERTY(int beatsRevision READ beatsRevision NOTIFY beatsChanged)
    /// The seconds what is selected plays from and to, the first time it does,
    /// for playback to loop: the measures, the beats with their rests, or the
    /// notes from the first to the end of the last. Empty for a single beat.
    Q_PROPERTY(QVariantList passage READ passage NOTIFY passageChanged)

public:
    using QObject::QObject;
    [[nodiscard]] ScoreDocument* document() const { return document_; }
    void setDocument(ScoreDocument* score);
    /// The number of each measure of page `page` (notation::measureNumbers()):
    /// "number", from 1, and "x" and "y", the middle of its foot, in staff
    /// spaces.
    Q_INVOKABLE QVariantList measureNumbers(int page) const;
    /// Where the A-B loop shows over the measures `first` to `last` (ADR-0172), a
    /// system at a time, clear of what it draws and of the numbers: from the
    /// beat that plays at second `from` and up to the one at `to`, where they
    /// fall inside those measures. Empty when the page does not show them.
    Q_INVOKABLE QVariantList loopSpans(int page, int first, int last, double from = -1.0,
                                       double to = -1.0) const;
    /// What a caret that dims the rest covers of page `page`: each system but
    /// its header and its measures from the first to the last that are shown
    /// clear, which are `shown`, the ones selected and those of the beats
    /// selected.
    Q_INVOKABLE QVariantList veils(int page, int shown) const;
    /// How the barline that closes `measure` is drawn: "x", its middle, and
    /// "pieces", the part of it on each staff; "grip", the height for what one
    /// takes it by, between the first two staves or under a single one. Empty
    /// when the page does not show it.
    Q_INVOKABLE QVariantMap barlineAt(int page, int measure) const;
    /// The measure whose barline, as barlineAt() has it, is at most `reach`
    /// staff spaces to either side of (`x`, `y`), or whose grip is; -1 for none.
    Q_INVOKABLE int barlineUnder(int page, double x, double y, double reach) const;

    // Selecting by the beats a drag goes over (ADR-0491), as text is selected:
    // the notes of the staff it starts on, whole measures once every beat of
    // them is in. The notes are the document's selection; the beats, which may
    // have rests alone, are kept here while the document's stays as they left it.

    /// Whether beats are selected, whole measures not.
    [[nodiscard]] bool hasBeats() const { return beats_.has_value(); }
    /// Whether a drag from (x, y) selects beats: inside a staff's lines, or
    /// between its notation and its tablature.
    Q_INVOKABLE bool onStaff(int page, double x, double y) const;
    /// Selects the beats between `from`, on a staff of page `fromPage`, and
    /// `to`, wherever it is.
    Q_INVOKABLE void selectBeats(int fromPage, QPointF from, int toPage, QPointF to);
    Q_INVOKABLE bool clearBeats();
    /// Whether measure `measure` is selected, or some of its beats.
    Q_INVOKABLE bool covers(int measure) const;
    /// What is selected on page `page`, measures or beats, a system at a time:
    /// "area", and whether the selection starts ("first") and ends ("last") there.
    Q_INVOKABLE QVariantList selectedAreas(int page) const;
    Q_INVOKABLE int measureUnder(int page, double x, double y) const;
    Q_INVOKABLE void selectMeasure(int measure, bool extend);
    Q_INVOKABLE void groupMeasures(int count);
    Q_INVOKABLE void changeBreak(int measure, int kind);
    Q_INVOKABLE QRectF systemInk(int page, int measure) const;
    Q_INVOKABLE int creditUnder(int page, double x, double y) const;

    [[nodiscard]] int beatsRevision() const { return beatsRevision_; }
    [[nodiscard]] QVariantList passage() const;

signals:
    void documentChanged();
    void beatsChanged();
    void passageChanged();

private:
    /// A beat of a staff: any voice's.
    struct Beat {
        std::size_t measure = 0;
        core::Fraction start;
        friend auto operator<=>(const Beat&, const Beat&) = default;
    };
    struct Beats {
        std::size_t track = 0;
        std::size_t staff = 0;
        Beat first;
        Beat last;
        /// A beat that starts at each (its note counts for nothing): an edit of
        /// lengths moves where they start.
        core::RollNoteRef firstAt;
        core::RollNoteRef lastAt;
        /// What selecting them left in the document.
        std::vector<core::RollNoteRef> notes;
        core::Caret caret;
        friend bool operator==(const Beats&, const Beats&) = default;
    };
    void setBeats(std::optional<Beats> beats);
    /// Lets go of the beats once something else is selected, or nothing, and
    /// finds again where those kept start.
    void checkBeats();

    QPointer<ScoreDocument> document_;
    std::optional<Beats> beats_;
    int beatsRevision_ = 0;
    /// Set while it selects them itself.
    bool selecting_ = false;
};

} // namespace ghostnote::app
