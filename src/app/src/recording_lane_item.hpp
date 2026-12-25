// SPDX-License-Identifier: AGPL-3.0-or-later
// Painted interactive recording waveform lane for the lower panel (ADR-0383):
// renders O(visible pixels) waveform peaks, sync markers, and onset ticks,
// previews sync-point drags without copying song or peak buffers, and emits
// decoupled edit signals on commit.
#pragma once

#include <ghostnote/audio/recording_stream.hpp>
#include <ghostnote/audio/recording_sync.hpp>

#include "lane_item.hpp"
#include "lower_panel.hpp"
#include "recording_lane.hpp"
#include <QColor>
#include <QFont>
#include <QPointF>
#include <QPointer>
#include <QString>
#include <QtQmlIntegration>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

class QFocusEvent;
class QHoverEvent;
class QKeyEvent;
class QMouseEvent;
class QPainter;

namespace ghostnote::app {

class ScoreDocument;

/// Painted interactive recording waveform and sync-marker lane in the lower
/// panel. Skips redundant repaints when visual inputs are unchanged (never
/// repainting on playback cursor ticks or caret-only moves).
class RecordingLaneView : public LaneItem {
    Q_OBJECT
    QML_NAMED_ELEMENT(RecordingLaneView)
    Q_PROPERTY(ghostnote::app::TimeAxis* axis READ axis WRITE setAxis NOTIFY axisChanged)
    Q_PROPERTY(ghostnote::app::ScoreDocument* document READ document WRITE setDocument NOTIFY
                   documentChanged)
    Q_PROPERTY(
        double referenceA4Hz READ referenceA4Hz WRITE setReferenceA4Hz NOTIFY referenceA4HzChanged)
    Q_PROPERTY(
        bool snapToAttacks READ snapToAttacks WRITE setSnapToAttacks NOTIFY snapToAttacksChanged)
    Q_PROPERTY(
        double snapRadiusPx READ snapRadiusPx WRITE setSnapRadiusPx NOTIFY snapRadiusPxChanged)
    Q_PROPERTY(QColor waveColour READ waveColour WRITE setWaveColour NOTIFY coloursChanged)
    Q_PROPERTY(QColor markerColour READ markerColour WRITE setMarkerColour NOTIFY coloursChanged)
    Q_PROPERTY(QColor pinnedMarkerColour READ pinnedMarkerColour WRITE setPinnedMarkerColour NOTIFY
                   coloursChanged)
    Q_PROPERTY(QColor attackColour READ attackColour WRITE setAttackColour NOTIFY coloursChanged)
    Q_PROPERTY(QColor surface READ surface WRITE setSurface NOTIFY coloursChanged)
    Q_PROPERTY(QColor lineColour READ lineColour WRITE setLineColour NOTIFY coloursChanged)
    Q_PROPERTY(QColor ink READ ink WRITE setInk NOTIFY coloursChanged)
    Q_PROPERTY(QFont font READ font WRITE setFont NOTIFY coloursChanged)
    Q_PROPERTY(int paints READ paints NOTIFY painted)
    Q_PROPERTY(bool dragging READ dragging NOTIFY draggingChanged)
    Q_PROPERTY(bool hasRecording READ hasRecording NOTIFY recordingChanged)
    Q_PROPERTY(QString recordingName READ recordingName NOTIFY recordingChanged)
    Q_PROPERTY(int syncPointCount READ syncPointCount NOTIFY syncPointsChanged)
    Q_PROPERTY(int hoveredMeasure READ hoveredMeasure NOTIFY hoveredMeasureChanged)

public:
    explicit RecordingLaneView(QQuickItem* parent = nullptr);

    [[nodiscard]] TimeAxis* axis() const { return axis_; }
    void setAxis(TimeAxis* axis);

    [[nodiscard]] ScoreDocument* document() const { return document_; }
    void setDocument(ScoreDocument* document);

    [[nodiscard]] double referenceA4Hz() const noexcept { return referenceA4Hz_; }
    void setReferenceA4Hz(double referenceA4Hz);

    [[nodiscard]] bool snapToAttacks() const noexcept { return snapToAttacks_; }
    void setSnapToAttacks(bool snap);

    [[nodiscard]] double snapRadiusPx() const noexcept { return snapRadiusPx_; }
    void setSnapRadiusPx(double radiusPx);

    [[nodiscard]] QColor waveColour() const { return waveColour_; }
    void setWaveColour(const QColor& colour);

    [[nodiscard]] QColor markerColour() const { return markerColour_; }
    void setMarkerColour(const QColor& colour);

    [[nodiscard]] QColor pinnedMarkerColour() const { return pinnedMarkerColour_; }
    void setPinnedMarkerColour(const QColor& colour);

    [[nodiscard]] QColor attackColour() const { return attackColour_; }
    void setAttackColour(const QColor& colour);

    [[nodiscard]] QColor surface() const { return surface_; }
    void setSurface(const QColor& colour);

    [[nodiscard]] QColor lineColour() const { return lineColour_; }
    void setLineColour(const QColor& colour);

    [[nodiscard]] QColor ink() const { return ink_; }
    void setInk(const QColor& colour);

    [[nodiscard]] QFont font() const { return font_; }
    void setFont(const QFont& font);

    [[nodiscard]] static int paints();
    [[nodiscard]] bool dragging() const noexcept { return dragging_; }
    [[nodiscard]] bool hasRecording() const noexcept {
        return peaks_ != nullptr || !recordingName_.isEmpty();
    }
    [[nodiscard]] QString recordingName() const { return recordingName_; }
    [[nodiscard]] int syncPointCount() const noexcept {
        return static_cast<int>(syncPoints_.size());
    }
    [[nodiscard]] int hoveredMeasure() const noexcept { return hoveredMeasure_; }

    [[nodiscard]] const RecordingLaneGeometry& geometry() const noexcept { return geometry_; }
    [[nodiscard]] const std::shared_ptr<const audio::RecordingPeaks>& peaks() const noexcept {
        return peaks_;
    }
    [[nodiscard]] const std::vector<audio::RecordingSyncPoint>& syncPoints() const noexcept {
        return syncPoints_;
    }
    [[nodiscard]] const std::vector<double>& attackSeconds() const noexcept {
        return attackSeconds_;
    }
    [[nodiscard]] std::optional<std::size_t> focusedMeasure() const noexcept {
        return focused_ ? std::optional(focused_->measure) : std::nullopt;
    }

    void setRecordingData(std::shared_ptr<const audio::RecordingPeaks> peaks,
                          std::vector<audio::RecordingSyncPoint> syncPoints,
                          std::vector<double> attackSeconds, QString recordingName = {},
                          bool followsPlayOrder = false);
    void setSyncPoints(std::vector<audio::RecordingSyncPoint> syncPoints,
                       bool followsPlayOrder = false);
    Q_INVOKABLE void clearRecording();

    void paint(QPainter* painter) override;

signals:
    void axisChanged();
    void documentChanged();
    void referenceA4HzChanged();
    void snapToAttacksChanged();
    void snapRadiusPxChanged();
    void coloursChanged();
    void painted();
    void draggingChanged();
    void recordingChanged();
    void syncPointsChanged();
    void hoveredMeasureChanged();
    // `occurrence`: which time the measure is played, in a recording that
    // follows the play order; 0 otherwise.
    void syncPointDragged(int measure, double recordingSeconds, bool snappedToAttack,
                          int occurrence = 0);
    void syncPointPinned(int measure, double recordingSeconds, int occurrence = 0);
    void syncPointRemoved(int measure, int occurrence = 0);
    void firstDownbeatRequested(double recordingSeconds);
    void contextMenuRequested(double x, double y, bool hasRecording, int measure, bool pinned,
                              double recordingSeconds, int occurrence);

protected:
    void geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) override;
    void itemChange(ItemChange change, const ItemChangeData& value) override;
    void focusInEvent(QFocusEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;
    void hoverEnterEvent(QHoverEvent* event) override;
    void hoverMoveEvent(QHoverEvent* event) override;
    void hoverLeaveEvent(QHoverEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void mouseUngrabEvent() override;
    void keyPressEvent(QKeyEvent* event) override;

private:
    // A measure the time its pins name.
    struct Place {
        std::size_t measure = 0;
        std::size_t occurrence = 0;

        friend bool operator==(const Place&, const Place&) = default;
    };

    [[nodiscard]] static Place placeOf(const RecordingSyncMarker& marker) noexcept {
        return {.measure = marker.measure, .occurrence = marker.occurrence};
    }

    struct DragState {
        bool moved = false;
        bool wasPinned = false;
        std::size_t measure = 0;
        std::size_t pass = 0;
        QPointF pressPos{};
        double pointerOffsetPx = 0.0;
        double originalRecordingSeconds = 0.0;
        double originalSequenceSeconds = 0.0;
        double localStretchRate = 1.0;
        audio::RecordingSyncMap baselineSyncMap{};
    };

    struct VisualSnapshot {
        double start = 0.0;
        double pixelsPerSecond = 0.0;
        double width = 0.0;
        double height = 0.0;
        std::uint64_t dataVersion = 0;
        const audio::RecordingPeaks* peaksPtr = nullptr;
        std::uint64_t recordingVersion = 0;
        double referenceA4Hz = 440.0;
        bool snapToAttacks = true;
        double snapRadiusPx = 10.0;
        QColor waveColour;
        QColor markerColour;
        QColor pinnedMarkerColour;
        QColor attackColour;
        QColor surface;
        QColor lineColour;
        QColor ink;
        QFont font;
        bool hasRecording = false;
        bool dragging = false;
        RecordingLaneDrag drag{};
        int hoveredMeasure = -1;
        std::optional<Place> focused{};
        bool activeFocus = false;

        friend bool operator==(const VisualSnapshot&, const VisualSnapshot&) = default;
    };

    // The song as the axis's sequence plays it across this lane, with the song
    // it was built from: what the lane draws and places gestures by.
    [[nodiscard]] std::optional<PlayedTime> played() const;
    // The axis's window across this lane, in seconds at the written tempo.
    [[nodiscard]] TimeWindow timeWindow() const noexcept;
    [[nodiscard]] bool hasSongAndSequence() const noexcept;
    [[nodiscard]] bool isPinned(const Place& place) const noexcept;
    /// The marker of `focused_` the keys are on: the times a measure is played
    /// share a place unless the recording follows the play order.
    [[nodiscard]] std::optional<std::size_t> markerFocused() const noexcept;
    [[nodiscard]] VisualSnapshot currentSnapshot() const;

    void invalidateGeometry();
    void ensureGeometry() const;
    void scheduleUpdateIfChanged();
    void setDragging(bool dragging);
    void setHoveredMeasureValue(int measure);
    void updateHoverAt(const QPointF& pos);
    void clearHover();
    void cancelDrag();

    void drawEmptyHint(QPainter* painter) const;
    void drawWaveform(QPainter* painter) const;
    void drawAttacks(QPainter* painter) const;
    void drawMarkers(QPainter* painter) const;
    void drawDragPill(QPainter* painter) const;

    QPointer<TimeAxis> axis_;
    QPointer<ScoreDocument> document_;
    double referenceA4Hz_ = 440.0;
    bool snapToAttacks_ = true;
    double snapRadiusPx_ = 10.0;

    QColor waveColour_{0x2e, 0x86, 0xde};
    QColor markerColour_{Qt::darkGray};
    QColor pinnedMarkerColour_{0x6c, 0x4c, 0xf5};
    QColor attackColour_{0xd9, 0x77, 0x06};
    QColor surface_{Qt::white};
    QColor lineColour_{Qt::gray};
    QColor ink_{Qt::black};
    QFont font_;

    std::shared_ptr<const audio::RecordingPeaks> peaks_;
    std::vector<audio::RecordingSyncPoint> syncPoints_;
    bool followsPlayOrder_ = false;
    std::vector<double> attackSeconds_;
    QString recordingName_;

    std::uint64_t dataVersion_ = 0;
    std::uint64_t recordingVersion_ = 0;
    mutable RecordingLaneGeometry geometry_;
    mutable bool geometryDirty_ = true;
    std::optional<VisualSnapshot> lastRequestedSnapshot_;
    std::optional<VisualSnapshot> lastPaintedSnapshot_;

    bool hovering_ = false;
    QPointF hoverPos_{};
    int hoveredMeasure_ = -1;
    std::optional<std::size_t> hoveredMarkerIndex_;
    std::optional<Place> focused_;
    std::size_t focusedMarker_ = 0; ///< which of the markers there: markerFocused()

    bool dragging_ = false;
    RecordingLaneDrag drag_{};
    DragState dragState_{};
};

} // namespace ghostnote::app
