// SPDX-License-Identifier: AGPL-3.0-or-later
// The notes of a page that sound at the playback cursor (ADR-0476).
#pragma once

#include "score_document.hpp"

#include <ghostnote/notation/score_notes.hpp>

#include <QList>
#include <QObject>
#include <QPointer>
#include <QRectF>
#include <QtQml/qqmlregistration.h>

#include <cstddef>
#include <vector>

namespace ghostnote::app {

/// Follows the playback of a document and says where the notes sounding now
/// are on the page the cursor is on, for the score to light them. It reads a
/// measure's notes once, when the cursor enters it, and tells only when other
/// notes sound: a frame of playback costs a look at a few numbers.
class SoundingNotes : public QObject {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ghostnote::app::ScoreDocument* document READ document WRITE setDocument NOTIFY
                   documentChanged)
    /// Seconds into the song, as ScoreDocument::cursorAt() counts them;
    /// negative while nothing plays.
    Q_PROPERTY(double seconds READ seconds WRITE setSeconds NOTIFY secondsChanged)
    /// The page to look at, or -1.
    Q_PROPERTY(int page READ page WRITE setPage NOTIFY pageChanged)
    /// A box around each note, in staff spaces on that page.
    Q_PROPERTY(QList<QRectF> boxes READ boxes NOTIFY boxesChanged)

public:
    using QObject::QObject;

    [[nodiscard]] ScoreDocument* document() const { return document_; }
    void setDocument(ScoreDocument* document);
    [[nodiscard]] double seconds() const { return seconds_; }
    void setSeconds(double seconds);
    [[nodiscard]] int page() const { return page_; }
    void setPage(int page);
    [[nodiscard]] const QList<QRectF>& boxes() const { return boxes_; }

signals:
    void documentChanged();
    void secondsChanged();
    void pageChanged();
    void boxesChanged();

private:
    /// Forgets the measure read, as after a new layout, and looks again.
    void reread();
    void follow();
    void light(const std::vector<std::size_t>& lit);

    QPointer<ScoreDocument> document_;
    double seconds_ = -1.0;
    int page_ = -1;
    /// The measure `notes_` are of, and its length in whole notes.
    std::size_t measure_ = static_cast<std::size_t>(-1);
    double length_ = 0.0;
    std::vector<notation::ScoreNote> notes_;
    /// Which of `notes_` sound, and room to find the next ones in.
    std::vector<std::size_t> lit_;
    std::vector<std::size_t> next_;
    QList<QRectF> boxes_;
};

} // namespace ghostnote::app
