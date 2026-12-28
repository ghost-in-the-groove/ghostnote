// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "score_document.hpp"
#include <QPointF>
#include <QRectF>
#include <QtQml/qqmlregistration.h>

namespace ghostnote::app {
/// The name of the note at `ref` as its staff writes it: by the instrument's
/// transposition and under an octave line. A hit is named by its piece of the kit.
[[nodiscard]] QString writtenName(const core::Song& song, const core::RollNoteRef& ref);

class ScoreNotePicker : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
public:
    using QObject::QObject;
    /// Chooses the note under the point, or by its stem the whole chord.
    Q_INVOKABLE bool tap(ScoreDocument* document, int page, QPointF point, int modifiers) const;
    Q_INVOKABLE bool hit(ScoreDocument* document, int page, QPointF point) const;
    /// Whether a drag from the point moves notes: from one already chosen, or
    /// any with `any` (ADR-0503).
    Q_INVOKABLE bool drags(ScoreDocument* document, int page, QPointF point, bool any) const;
    /// What a click there chooses, to show before it is pressed: "boxes" round
    /// it in every view, its "name", whether it is "chosen" already, and
    /// "crowd", the notes of its chord from the highest, each with a "name",
    /// when their heads stand in less than `cramped` staff spaces. Empty over
    /// no note.
    Q_INVOKABLE QVariantMap under(ScoreDocument* document, int page, QPointF point,
                                  double cramped) const;
    /// Chooses the notes `first` to `last` of the chord under the point, as
    /// "crowd" has them.
    Q_INVOKABLE void chooseOf(ScoreDocument* document, int page, QPointF point, int first,
                              int last) const;
    /// The column of the chord a drag from the point goes down: "left" and
    /// "right"; empty when its beat has less than two notes.
    Q_INVOKABLE QVariantMap chordColumn(ScoreDocument* document, int page, QPointF point) const;
    /// Selects the notes inside the box from `from` on page `fromPage` to `to`
    /// on page `toPage`, whatever staves and pages are between; the pages
    /// follow one another across with `across`, down otherwise.
    Q_INVOKABLE void selectBox(ScoreDocument* document, int fromPage, QPointF from, int toPage,
                               QPointF to, bool across) const;
    /// The notes selected, round their heads and their numbers on page `page`.
    /// The caret's own note alone has none: the caret marks it already.
    Q_INVOKABLE QVariantList boxes(ScoreDocument* document, int page) const;
    /// Copies measure `source`, or the measures selected when it is one of
    /// them, before measure `destination`, as one undo step when `apply`. What
    /// it does or would do, to show as it is dragged: "label", and "invalid"
    /// when it cannot; nothing for a measure over itself.
    Q_INVOKABLE QVariantMap copyRange(ScoreDocument* document, int source, int destination,
                                      bool apply) const;
    /// copyRange() of the measures under `from` and `to`.
    Q_INVOKABLE QVariantMap copyMeasure(ScoreDocument* document, int page, QPointF from, QPointF to,
                                        bool apply) const;
    /// Moves the note under `from`, with those chosen along with it. Up or down
    /// a note goes to the line of the staff pointed at, or to the string, where
    /// it sounds the same. Besides "label" and "invalid", "at" is where it goes
    /// and "done" says what was done, once `apply`.
    Q_INVOKABLE QVariantMap drag(ScoreDocument* document, int page, QPointF from, QPointF to,
                                 bool vertical, bool apply, bool copy = false,
                                 bool chord = false) const;
};
} // namespace ghostnote::app
