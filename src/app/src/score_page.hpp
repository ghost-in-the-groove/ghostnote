// SPDX-License-Identifier: AGPL-3.0-or-later
// One page of a score in the scene graph (ADR-0015).
#pragma once

#include "page_bands.hpp"
#include "score_document.hpp"
#include "score_painter.hpp"
#include "score_style_settings.hpp"
#include <QColor>
#include <QImage>
#include <QList>
#include <QPointer>
#include <QQuickItem>
#include <QTimer>
#include <QtQml/qqmlregistration.h>

#include <atomic>
#include <cstdint>
#include <memory>

namespace ghostnote::app {

/// Shows page `index` of `document`, or one band of it (ADR-0248), as a
/// texture. It is painted on a worker thread at the item's size in device
/// pixels; while the item is resized (zooming) the last texture is stretched
/// and painted again once the size settles, so zooming stays smooth. A
/// relayout that leaves what it shows as it was (an edit on another page, or
/// in another system of the page) keeps the texture instead of painting it
/// again.
class ScorePage : public QQuickItem {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ghostnote::app::ScoreDocument* document READ document WRITE setDocument NOTIFY
                   documentChanged)
    Q_PROPERTY(int index READ index WRITE setIndex NOTIFY indexChanged)
    /// Which of the page's bands it shows (ScoreDocument::bands()), from 0;
    /// -1, the default, shows the whole page.
    Q_PROPERTY(int band READ band WRITE setBand NOTIFY bandChanged)
    Q_PROPERTY(bool painted READ painted NOTIFY paintedChanged)
    /// What the page is painted in (ADR-0114): black on white unless set.
    Q_PROPERTY(QColor paper READ paper WRITE setPaper NOTIFY coloursChanged)
    Q_PROPERTY(QColor ink READ ink WRITE setInk NOTIFY coloursChanged)
    /// The staves' lines (ADR-0174): the ink unless set.
    Q_PROPERTY(QColor staff READ staff WRITE setStaff NOTIFY coloursChanged)
    /// When 1..4, dims inactive voices (1..4) in painting; 0 paints all voices
    /// in full ink.
    Q_PROPERTY(int activeVoice READ activeVoice WRITE setActiveVoice NOTIFY coloursChanged)
    /// The inks of voices 2 to 4 while no voice is dimmed (ScoreColours::
    /// voiceInks); fewer leave the others in the ink.
    Q_PROPERTY(QList<QColor> voiceInks READ voiceInks WRITE setVoiceInks NOTIFY coloursChanged)
    /// What a symbol shown before it is put on is painted in
    /// (ScoreDocument::tryOut()): the ink unless set.
    Q_PROPERTY(QColor triedInk READ triedInk WRITE setTriedInk NOTIFY coloursChanged)
    /// Whether the number each system starts with is painted
    /// (ScoreColours::measureNumbers).
    Q_PROPERTY(
        bool measureNumbers READ measureNumbers WRITE setMeasureNumbers NOTIFY coloursChanged)

public:
    explicit ScorePage(QQuickItem* parent = nullptr);
    ~ScorePage() override;
    ScorePage(const ScorePage&) = delete;
    ScorePage& operator=(const ScorePage&) = delete;
    ScorePage(ScorePage&&) = delete;
    ScorePage& operator=(ScorePage&&) = delete;

    [[nodiscard]] ScoreDocument* document() const { return document_; }
    void setDocument(ScoreDocument* document);
    [[nodiscard]] int index() const { return index_; }
    void setIndex(int index);
    [[nodiscard]] int band() const { return band_; }
    void setBand(int band);
    /// Whether the page has been painted at least once.
    [[nodiscard]] bool painted() const { return painted_; }
    [[nodiscard]] QColor paper() const { return colours_.paper; }
    void setPaper(const QColor& paper);
    [[nodiscard]] QColor ink() const { return colours_.ink; }
    void setInk(const QColor& ink);
    [[nodiscard]] QColor staff() const { return colours_.staff; }
    void setStaff(const QColor& staff);
    [[nodiscard]] int activeVoice() const { return colours_.activeVoice; }
    void setActiveVoice(int voice);
    [[nodiscard]] QList<QColor> voiceInks() const;
    [[nodiscard]] QColor triedInk() const { return colours_.tried; }
    void setTriedInk(const QColor& ink);
    [[nodiscard]] bool measureNumbers() const { return colours_.measureNumbers; }
    void setVoiceInks(const QList<QColor>& inks);
    void setMeasureNumbers(bool painted);

    /// Pages and bands of pages painted since the program started (for
    /// `ghostnote --smoke-test`).
    [[nodiscard]] static int paintCount();
    /// Relayouts that left a page or a band as it was, so that its texture was
    /// kept instead of painted again (for `ghostnote --smoke-test`).
    [[nodiscard]] static int keptCount();
    /// Pages and bands being painted on a worker now: once none is, the next
    /// frame shows every page as the last layout left it (for the checks that
    /// time an edit to the frame showing it, scripts/usage.py). Includes at
    /// most one running and one coalesced pending paint per page.
    [[nodiscard]] static int paintingCount();
    /// Worker jobs currently executing `ScorePainter::render` across all pages.
    [[nodiscard]] static int activePaintCount();

signals:
    void documentChanged();
    void indexChanged();
    void bandChanged();
    void paintedChanged();
    void coloursChanged();

protected:
    QSGNode* updatePaintNode(QSGNode* old, UpdatePaintNodeData* data) override;
    void geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) override;
    void itemChange(ItemChange change, const ItemChangeData& value) override;
    void componentComplete() override;

private:
    void followStyle(QQuickWindow* target);
    void schedule();
    void repaint();
    void cancelActive();
    void setPending(bool next);
    void startPaint();
    void finishPaint();
    /// What it shows as the document has it now: its band, or the page.
    [[nodiscard]] std::shared_ptr<const notation::DisplayList> shownList();

    QPointer<ScoreDocument> document_;
    int index_ = -1;
    int band_ = -1;
    QTimer settle_;
    std::uint64_t ticket_ = 0;
    std::shared_ptr<std::atomic<std::uint64_t>> activeTicket_ =
        std::make_shared<std::atomic<std::uint64_t>>(0);
    bool running_ = false; ///< a paint of this page is on a worker now
    bool pending_ = false; ///< a newer paint waits for the running one to finish
    /// The page or band last sent to the painter, and the scale and pixel
    /// ratio it was painted at: what the texture shows, or soon will.
    std::shared_ptr<const notation::DisplayList> shown_;
    /// The cut its band is from, held while it shows one, so that the
    /// document keeps the cuts of the pages shown and lets the others go
    /// (ScoreDocument::bands()).
    std::shared_ptr<const PageBands> cut_;
    double shownScale_ = 0.0;
    double shownRatio_ = 0.0;
    QPointer<ScoreStyleSettings> styleSettings_;
    notation::ScoreStyle shownStyle_;
    ScoreColours shownColours_;
    ScoreColours colours_;     ///< what the next paint uses
    QImage image_;             ///< painted, waiting to become a texture
    bool imageOpaque_ = false; ///< `image_` was painted on opaque paper
    bool painted_ = false;
};

} // namespace ghostnote::app
