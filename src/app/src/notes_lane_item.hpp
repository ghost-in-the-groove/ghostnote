// SPDX-License-Identifier: AGPL-3.0-or-later
// The lower panel's piano roll notes lane and left keyboard/drum header:
// NotesLaneView computes rows, initial scroll, and visible note bars once,
// while PitchHeaderView reads the exact same rows, rowHeight, and scrollY for
// pixel-for-pixel vertical alignment.
#pragma once

#include <ghostnote/core/signature.hpp>

#include "lane_item.hpp"
#include "lower_panel.hpp"
#include "notes_lane.hpp"
#include <QColor>
#include <QFont>
#include <QPointF>
#include <QPointer>
#include <QQuickPaintedItem>
#include <QRectF>
#include <QVariantList>
#include <QtQmlIntegration>

#include <cstddef>
#include <memory>
#include <optional>
#include <vector>

class QFocusEvent;
class QHoverEvent;
class QKeyEvent;
class QMouseEvent;
class QPainter;

namespace ghostnote::audio {
class Sequence;
} // namespace ghostnote::audio

namespace ghostnote::app {

class ScoreDocument;

/// Painted interactive piano roll notes lane in the lower panel.
/// Repaints only on view, song, track, caret, selection, fold, scroll, hover,
/// size, or colour changes — never on playback cursor ticks.
class NotesLaneView : public LaneItem {
    Q_OBJECT
    QML_NAMED_ELEMENT(NotesLaneView)
    Q_PROPERTY(ghostnote::app::TimeAxis* axis READ axis WRITE setAxis NOTIFY axisChanged)
    Q_PROPERTY(ghostnote::app::ScoreDocument* document READ document WRITE setDocument NOTIFY
                   documentChanged)
    Q_PROPERTY(bool folded READ folded WRITE setFolded NOTIFY foldedChanged)
    Q_PROPERTY(bool playedMode READ playedMode WRITE setPlayedMode NOTIFY playedModeChanged)
    Q_PROPERTY(int gridDenominator READ gridDenominator WRITE setGridDenominator NOTIFY gridChanged)
    Q_PROPERTY(double rowHeight READ rowHeight WRITE setRowHeight NOTIFY rowHeightChanged)
    Q_PROPERTY(double scrollY READ scrollY WRITE setScrollY NOTIFY scrollYChanged)
    Q_PROPERTY(double maxScrollY READ maxScrollY NOTIFY scrollRangeChanged)
    Q_PROPERTY(double contentHeight READ contentHeight NOTIFY scrollRangeChanged)
    Q_PROPERTY(bool percussion READ percussion NOTIFY rowsChanged)
    Q_PROPERTY(QVariantList trackHues READ trackHues WRITE setTrackHues NOTIFY coloursChanged)
    Q_PROPERTY(QColor surface READ surface WRITE setSurface NOTIFY coloursChanged)
    Q_PROPERTY(QColor lineColour READ lineColour WRITE setLineColour NOTIFY coloursChanged)
    Q_PROPERTY(QColor ink READ ink WRITE setInk NOTIFY coloursChanged)
    Q_PROPERTY(QColor accent READ accent WRITE setAccent NOTIFY coloursChanged)
    Q_PROPERTY(QColor keyShade READ keyShade WRITE setKeyShade NOTIFY coloursChanged)
    Q_PROPERTY(QFont font READ font WRITE setFont NOTIFY coloursChanged)
    Q_PROPERTY(bool dimInactiveVoices READ dimInactiveVoices WRITE setDimInactiveVoices NOTIFY
                   dimInactiveVoicesChanged)
    Q_PROPERTY(int paints READ paints NOTIFY painted)

public:
    explicit NotesLaneView(QQuickItem* parent = nullptr);

    [[nodiscard]] TimeAxis* axis() const { return axis_; }
    void setAxis(TimeAxis* axis);
    [[nodiscard]] ScoreDocument* document() const { return document_; }
    void setDocument(ScoreDocument* document);
    [[nodiscard]] bool folded() const noexcept { return folded_; }
    void setFolded(bool folded);
    [[nodiscard]] bool playedMode() const noexcept { return playedMode_; }
    void setPlayedMode(bool played);
    [[nodiscard]] int gridDenominator() const noexcept { return gridDenominator_; }
    void setGridDenominator(int denominator);
    [[nodiscard]] double rowHeight() const noexcept { return rowHeight_; }
    void setRowHeight(double rowHeight);
    [[nodiscard]] double scrollY() const noexcept { return scrollY_; }
    void setScrollY(double scrollY);
    [[nodiscard]] double maxScrollY() const noexcept;
    [[nodiscard]] double contentHeight() const noexcept;
    [[nodiscard]] bool percussion() const noexcept;

    [[nodiscard]] QVariantList trackHues() const { return trackHues_; }
    void setTrackHues(const QVariantList& trackHues);
    [[nodiscard]] QColor surface() const { return surface_; }
    void setSurface(const QColor& colour);
    [[nodiscard]] QColor lineColour() const { return lineColour_; }
    void setLineColour(const QColor& colour);
    [[nodiscard]] QColor ink() const { return ink_; }
    void setInk(const QColor& colour);
    [[nodiscard]] QColor accent() const { return accent_; }
    void setAccent(const QColor& colour);
    [[nodiscard]] QColor keyShade() const { return keyShade_; }
    void setKeyShade(const QColor& colour);
    [[nodiscard]] QFont font() const { return font_; }
    void setFont(const QFont& font);
    [[nodiscard]] bool dimInactiveVoices() const noexcept { return dimInactiveVoices_; }
    void setDimInactiveVoices(bool dim);
    [[nodiscard]] static int paints();

    [[nodiscard]] const std::vector<PitchRow>& rows() const noexcept { return rows_; }
    [[nodiscard]] const std::vector<NoteBar>& bars() const noexcept { return geometry_.bars; }
    [[nodiscard]] const NotesLaneGeometry& geometry() const noexcept { return geometry_; }

    void paint(QPainter* painter) override;

    Q_INVOKABLE void centreOnCaret();
    Q_INVOKABLE void scrollVerticalBy(double deltaY);
    Q_INVOKABLE void addContextNote();
    Q_INVOKABLE void pasteAtContext();
    Q_INVOKABLE void moveSelectionByGrid(int steps);
    Q_INVOKABLE void resizeSelectionByGrid(int steps);

signals:
    void axisChanged();
    void documentChanged();
    void foldedChanged();
    void playedModeChanged();
    void gridChanged();
    void rowHeightChanged();
    void scrollYChanged();
    void scrollRangeChanged();
    void rowsChanged();
    void coloursChanged();
    void dimInactiveVoicesChanged();
    void painted();
    void contextMenuRequested(qreal x, qreal y, bool onNote, bool fretted, bool canAddHere);

protected:
    void geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) override;
    void itemChange(ItemChange change, const ItemChangeData& value) override;
    void focusOutEvent(QFocusEvent* event) override;
    void hoverEnterEvent(QHoverEvent* event) override;
    void hoverMoveEvent(QHoverEvent* event) override;
    void hoverLeaveEvent(QHoverEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseUngrabEvent() override;
    void keyPressEvent(QKeyEvent* event) override;

private:
    struct DragState {
        bool pressed = false;
        bool moved = false;
        bool selectionUpdatedOnPress = false;
        bool playedMode = false;
        NoteBarHitZone zone = NoteBarHitZone::Body;
        core::RollNoteRef anchorRef{};
        double anchorOrigX = 0.0;
        double anchorOrigWidth = 0.0;
        int anchorOrigRow = 0;
        double grabOffsetX = 0.0;
        QPointF pressPos{};
        NoteBar anchorBar{};
        std::optional<NotesLanePlace> targetPlace{};
        core::Fraction targetLength{};
        int targetStartDeltaTicks = 0;
        int targetAnchorPlayedLength = 0;
        int targetLengthDeltaTicks = 0;
        int anchorOrigLengthTicks = 0;
        NotesLaneDrag preview{};
    };
    [[nodiscard]] bool hasSongAndSequence() const noexcept;
    // The song as the axis's sequence plays it across this lane, with the song
    // it was built from: what the lane draws and places gestures by.
    [[nodiscard]] std::optional<PlayedTime> played() const;
    [[nodiscard]] int currentTrack() const noexcept;
    [[nodiscard]] core::KeySignature currentKey() const;
    [[nodiscard]] QColor hueForTrack(std::uint32_t track) const;
    [[nodiscard]] std::optional<int> caretFocusKey() const;

    void invalidateRows();
    void invalidateGeometry();
    void ensureRows();
    void ensureGeometry();
    void updateHover();
    void cancelDrag();
    void updateDragPreview(const QPointF& pos);
    void openContextAt(const QPointF& pos);
    void insertNote(const NotesLanePlace& place);
    [[nodiscard]] core::Fraction fixedStep() const noexcept;
    void ensureFocusedRowVisible();
    [[nodiscard]] core::Fraction currentGridStep() const noexcept;
    void clampScrollY();
    void drawRowBackgrounds(QPainter* painter) const;
    void drawSubdivisions(QPainter* painter) const;
    void drawDragLabel(QPainter* painter) const;
    void drawSelectionBand(QPainter* painter) const;
    void drawBars(QPainter* painter) const;
    void drawLegatoJoins(QPainter* painter) const;
    void drawPitchLines(QPainter* painter) const;

    QPointer<TimeAxis> axis_;
    QPointer<ScoreDocument> document_;
    bool folded_ = false;
    bool playedMode_ = false;
    int gridDenominator_ = 0;
    double rowHeight_ = 14.0;
    double scrollY_ = 0.0;
    bool customRowHeight_ = false;
    bool pendingCentre_ = true;

    QVariantList trackHues_;
    QColor surface_{Qt::white};
    QColor lineColour_{Qt::gray};
    QColor ink_{Qt::black};
    QColor accent_{Qt::blue};
    QColor keyShade_{Qt::blue};
    QFont font_;

    int lastCaretTrack_ = -1;
    core::KeySignature lastKey_{};
    std::shared_ptr<const audio::Sequence> cachedSequence_;
    double maxNoteDur_ = 0.0;

    std::vector<PitchRow> rows_;
    NotesLaneGeometry geometry_;
    bool rowsDirty_ = true;
    bool geometryDirty_ = true;

    bool hovering_ = false;
    bool dimInactiveVoices_ = true;
    QPointF hoverPos_{};
    QRectF insertionPreview_{};
    std::optional<std::size_t> hoveredIndex_;
    std::optional<NotesLanePlace> contextPlace_{};
    DragState drag_{};
};

/// Left keyboard / drum piece header aligned 1:1 with `NotesLaneView`.
class PitchHeaderView : public QQuickPaintedItem {
    Q_OBJECT
    QML_NAMED_ELEMENT(PitchHeaderView)
    Q_PROPERTY(ghostnote::app::NotesLaneView* notesLane READ notesLane WRITE setNotesLane NOTIFY
                   notesLaneChanged)
    Q_PROPERTY(QColor surface READ surface WRITE setSurface NOTIFY coloursChanged)
    Q_PROPERTY(QColor lineColour READ lineColour WRITE setLineColour NOTIFY coloursChanged)
    Q_PROPERTY(QColor ink READ ink WRITE setInk NOTIFY coloursChanged)
    Q_PROPERTY(QColor inkSoft READ inkSoft WRITE setInkSoft NOTIFY coloursChanged)
    Q_PROPERTY(QColor keyShade READ keyShade WRITE setKeyShade NOTIFY coloursChanged)
    Q_PROPERTY(QColor accent READ accent WRITE setAccent NOTIFY coloursChanged)
    Q_PROPERTY(QFont font READ font WRITE setFont NOTIFY coloursChanged)
    Q_PROPERTY(int paints READ paints NOTIFY painted)

public:
    explicit PitchHeaderView(QQuickItem* parent = nullptr);

    [[nodiscard]] NotesLaneView* notesLane() const { return notesLane_; }
    void setNotesLane(NotesLaneView* notesLane);
    [[nodiscard]] QColor surface() const { return surface_; }
    void setSurface(const QColor& colour);
    [[nodiscard]] QColor lineColour() const { return lineColour_; }
    void setLineColour(const QColor& colour);
    [[nodiscard]] QColor ink() const { return ink_; }
    void setInk(const QColor& colour);
    [[nodiscard]] QColor inkSoft() const { return inkSoft_; }
    void setInkSoft(const QColor& colour);
    [[nodiscard]] QColor keyShade() const { return keyShade_; }
    void setKeyShade(const QColor& colour);
    [[nodiscard]] QColor accent() const { return accent_; }
    void setAccent(const QColor& colour);
    [[nodiscard]] QFont font() const { return font_; }
    void setFont(const QFont& font);
    [[nodiscard]] static int paints();

    void paint(QPainter* painter) override;

signals:
    void notesLaneChanged();
    void coloursChanged();
    void painted();

protected:
    void itemChange(ItemChange change, const ItemChangeData& value) override;

private:
    QPointer<NotesLaneView> notesLane_;
    QColor surface_{Qt::white};
    QColor lineColour_{Qt::gray};
    QColor ink_{Qt::black};
    QColor inkSoft_{Qt::darkGray};
    QColor keyShade_{Qt::blue};
    QColor accent_{Qt::blue};
    QFont font_;
};

} // namespace ghostnote::app
