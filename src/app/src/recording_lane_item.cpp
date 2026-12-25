// SPDX-License-Identifier: AGPL-3.0-or-later
#include "recording_lane_item.hpp"

#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/song.hpp>

#include "score_document.hpp"
#include <QCursor>
#include <QFocusEvent>
#include <QFontMetricsF>
#include <QHoverEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPen>
#include <QPolygonF>
#include <QRectF>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <ranges>
#include <utility>

namespace ghostnote::app {

namespace {

std::atomic<int> recordingLanePaints{0};

constexpr double kMarkerHitRadiusPx = 8.0;
constexpr double kDragMoveThresholdPx = 1.5;
constexpr double kDragMatchEpsSeconds = 1e-6;
constexpr double kMaxWaveColumns = 4096.0;
constexpr double kHandleTopPad = 2.0;
constexpr double kHandleRadius = 4.5;
constexpr double kActiveHandleRadius = 5.5;
constexpr double kHaloExtra = 3.0;
constexpr double kPillPadX = 6.0;
constexpr double kPillPadY = 2.0;
constexpr double kPillRadius = 4.0;
constexpr double kPillGap = 8.0;

std::vector<audio::RecordingSyncPoint>
normalizeSyncPointsList(std::vector<audio::RecordingSyncPoint> syncPoints, bool followsPlayOrder) {
    audio::RecordingSettings settings;
    settings.followsPlayOrder = followsPlayOrder;
    settings.syncPoints = std::move(syncPoints);
    settings.normalizeSyncPoints();
    return std::move(settings.syncPoints);
}

std::vector<double> normalizeAttackSeconds(std::vector<double> attacks) {
    std::erase_if(attacks, [](double seconds) { return !std::isfinite(seconds) || seconds < 0.0; });
    for (double& seconds : attacks) {
        if (seconds == 0.0) {
            seconds = 0.0;
        }
    }
    if (!std::ranges::is_sorted(attacks)) {
        std::ranges::sort(attacks);
    }
    return attacks;
}

QColor withAlpha(QColor colour, float alpha) {
    colour.setAlphaF(std::clamp(alpha, 0.0f, 1.0f));
    return colour;
}

QFont compactLabelFont(QFont base) {
    const int px = base.pixelSize() > 0 ? std::min(base.pixelSize(), 10) : 10;
    base.setPixelSize(std::max(8, px));
    return base;
}

} // namespace

RecordingLaneView::RecordingLaneView(QQuickItem* parent) : LaneItem(parent) {
    setAntialiasing(true);
    setClip(true);
    setAcceptedMouseButtons(Qt::LeftButton | Qt::RightButton);
    setAcceptHoverEvents(true);
    setActiveFocusOnTab(true);
    setCursor(Qt::ArrowCursor);
}

void RecordingLaneView::setAxis(TimeAxis* axis) {
    if (axis == axis_) {
        return;
    }
    if (axis_ != nullptr) {
        disconnect(axis_, nullptr, this, nullptr);
    }
    axis_ = axis;
    if (axis_ != nullptr) {
        connect(axis_, &TimeAxis::viewChanged, this, &RecordingLaneView::invalidateGeometry);
        connect(axis_, &TimeAxis::timeChanged, this, [this] {
            ++dataVersion_;
            invalidateGeometry();
        });
    }
    ++dataVersion_;
    cancelDrag();
    invalidateGeometry();
    emit axisChanged();
}

void RecordingLaneView::setDocument(ScoreDocument* document) {
    if (document == document_) {
        return;
    }
    if (document_ != nullptr) {
        disconnect(document_, nullptr, this, nullptr);
    }
    document_ = document;
    if (document_ != nullptr) {
        connect(document_, &ScoreDocument::songChanged, this, [this] {
            if (dragging_) {
                cancelDrag();
            }
            ++dataVersion_;
            invalidateGeometry();
        });
        connect(document_, &ScoreDocument::songReplaced, this, [this] {
            if (dragging_) {
                cancelDrag();
            }
            ++dataVersion_;
            invalidateGeometry();
        });
        connect(document_, &ScoreDocument::sequenceChanged, this, [this] {
            if (dragging_) {
                cancelDrag();
            }
            ++dataVersion_;
            invalidateGeometry();
        });
    }
    ++dataVersion_;
    cancelDrag();
    invalidateGeometry();
    emit documentChanged();
}

void RecordingLaneView::setReferenceA4Hz(double referenceA4Hz) {
    if (!std::isfinite(referenceA4Hz)) {
        return;
    }
    const double clamped =
        std::clamp(referenceA4Hz, audio::kMinReferenceA4Hz, audio::kMaxReferenceA4Hz);
    if (clamped == referenceA4Hz_) {
        return;
    }
    referenceA4Hz_ = clamped;
    invalidateGeometry();
    emit referenceA4HzChanged();
}

void RecordingLaneView::setSnapToAttacks(bool snap) {
    if (snap == snapToAttacks_) {
        return;
    }
    snapToAttacks_ = snap;
    scheduleUpdateIfChanged();
    emit snapToAttacksChanged();
}

void RecordingLaneView::setSnapRadiusPx(double radiusPx) {
    if (!std::isfinite(radiusPx)) {
        return;
    }
    const double clamped = std::max(0.0, radiusPx);
    if (clamped == snapRadiusPx_) {
        return;
    }
    snapRadiusPx_ = clamped;
    scheduleUpdateIfChanged();
    emit snapRadiusPxChanged();
}

void RecordingLaneView::setWaveColour(const QColor& colour) {
    if (colour != waveColour_) {
        waveColour_ = colour;
        scheduleUpdateIfChanged();
        emit coloursChanged();
    }
}

void RecordingLaneView::setMarkerColour(const QColor& colour) {
    if (colour != markerColour_) {
        markerColour_ = colour;
        scheduleUpdateIfChanged();
        emit coloursChanged();
    }
}

void RecordingLaneView::setPinnedMarkerColour(const QColor& colour) {
    if (colour != pinnedMarkerColour_) {
        pinnedMarkerColour_ = colour;
        scheduleUpdateIfChanged();
        emit coloursChanged();
    }
}

void RecordingLaneView::setAttackColour(const QColor& colour) {
    if (colour != attackColour_) {
        attackColour_ = colour;
        scheduleUpdateIfChanged();
        emit coloursChanged();
    }
}

void RecordingLaneView::setSurface(const QColor& colour) {
    if (colour != surface_) {
        surface_ = colour;
        scheduleUpdateIfChanged();
        emit coloursChanged();
    }
}

void RecordingLaneView::setLineColour(const QColor& colour) {
    if (colour != lineColour_) {
        lineColour_ = colour;
        scheduleUpdateIfChanged();
        emit coloursChanged();
    }
}

void RecordingLaneView::setInk(const QColor& colour) {
    if (colour != ink_) {
        ink_ = colour;
        scheduleUpdateIfChanged();
        emit coloursChanged();
    }
}

void RecordingLaneView::setFont(const QFont& font) {
    if (font != font_) {
        font_ = font;
        scheduleUpdateIfChanged();
        emit coloursChanged();
    }
}

int RecordingLaneView::paints() {
    return recordingLanePaints.load();
}

void RecordingLaneView::setRecordingData(std::shared_ptr<const audio::RecordingPeaks> peaks,
                                         std::vector<audio::RecordingSyncPoint> syncPoints,
                                         std::vector<double> attackSeconds, QString recordingName,
                                         bool followsPlayOrder) {
    std::vector<audio::RecordingSyncPoint> normalizedSync =
        normalizeSyncPointsList(std::move(syncPoints), followsPlayOrder);
    std::vector<double> normalizedAttacks = normalizeAttackSeconds(std::move(attackSeconds));

    const bool samePeaks = (peaks == peaks_);
    const bool sameSync = normalizedSync == syncPoints_ && followsPlayOrder == followsPlayOrder_;
    const bool sameAttacks = (normalizedAttacks == attackSeconds_);
    const bool sameName = (recordingName == recordingName_);
    if (samePeaks && sameSync && sameAttacks && sameName) {
        return;
    }

    const bool hadRecording = hasRecording();
    if (dragging_) {
        cancelDrag();
    }

    peaks_ = std::move(peaks);
    syncPoints_ = std::move(normalizedSync);
    followsPlayOrder_ = followsPlayOrder;
    attackSeconds_ = std::move(normalizedAttacks);
    recordingName_ = std::move(recordingName);
    if (!hasRecording()) {
        focused_.reset();
        clearHover();
    }
    ++recordingVersion_;
    invalidateGeometry();

    if (hadRecording != hasRecording() || !sameName) {
        emit recordingChanged();
    }
    if (!sameSync) {
        emit syncPointsChanged();
    }
}

void RecordingLaneView::setSyncPoints(std::vector<audio::RecordingSyncPoint> syncPoints,
                                      bool followsPlayOrder) {
    std::vector<audio::RecordingSyncPoint> normalizedSync =
        normalizeSyncPointsList(std::move(syncPoints), followsPlayOrder);
    if (normalizedSync == syncPoints_ && followsPlayOrder == followsPlayOrder_) {
        return;
    }
    if (dragging_) {
        cancelDrag();
    }
    syncPoints_ = std::move(normalizedSync);
    followsPlayOrder_ = followsPlayOrder;
    ++recordingVersion_;
    invalidateGeometry();
    emit syncPointsChanged();
}

void RecordingLaneView::clearRecording() {
    if (!hasRecording() && syncPoints_.empty() && attackSeconds_.empty()) {
        return;
    }
    if (dragging_) {
        cancelDrag();
    }
    const bool hadRecording = hasRecording();
    const bool hadSyncPoints = !syncPoints_.empty();
    peaks_.reset();
    syncPoints_.clear();
    followsPlayOrder_ = false;
    attackSeconds_.clear();
    recordingName_.clear();
    focused_.reset();
    clearHover();
    ++recordingVersion_;
    invalidateGeometry();
    if (hadRecording) {
        emit recordingChanged();
    }
    if (hadSyncPoints) {
        emit syncPointsChanged();
    }
}

TimeWindow RecordingLaneView::timeWindow() const noexcept {
    if (axis_ == nullptr) {
        return {};
    }
    return {.start = axis_->start(), .pixelsPerSecond = axis_->pixelsPerSecond(), .width = width()};
}

std::optional<PlayedTime> RecordingLaneView::played() const {
    return axis_ != nullptr ? axis_->played(width()) : std::nullopt;
}

bool RecordingLaneView::hasSongAndSequence() const noexcept {
    return axis_ != nullptr && document_ != nullptr && axis_->sequence() && axis_->song() &&
           document_->song() && width() > 0.0 && height() > 0.0;
}

bool RecordingLaneView::isPinned(const Place& place) const noexcept {
    return std::ranges::any_of(syncPoints_, [&place](const audio::RecordingSyncPoint& point) {
        return point.measure == place.measure && point.occurrence == place.occurrence;
    });
}

std::optional<std::size_t> RecordingLaneView::markerFocused() const noexcept {
    const std::vector<RecordingSyncMarker>& markers = geometry_.markers;
    const auto here = [this](const RecordingSyncMarker& marker) {
        return focused_ == placeOf(marker);
    };
    if (focusedMarker_ < markers.size() && here(markers[focusedMarker_])) {
        return focusedMarker_;
    }
    const auto found = std::ranges::find_if(markers, here);
    return found == markers.end()
               ? std::nullopt
               : std::optional(static_cast<std::size_t>(found - markers.begin()));
}

RecordingLaneView::VisualSnapshot RecordingLaneView::currentSnapshot() const {
    const TimeWindow win = timeWindow();
    return VisualSnapshot{
        .start = win.start,
        .pixelsPerSecond = win.pixelsPerSecond,
        .width = width(),
        .height = height(),
        .dataVersion = dataVersion_,
        .peaksPtr = peaks_.get(),
        .recordingVersion = recordingVersion_,
        .referenceA4Hz = referenceA4Hz_,
        .snapToAttacks = snapToAttacks_,
        .snapRadiusPx = snapRadiusPx_,
        .waveColour = waveColour_,
        .markerColour = markerColour_,
        .pinnedMarkerColour = pinnedMarkerColour_,
        .attackColour = attackColour_,
        .surface = surface_,
        .lineColour = lineColour_,
        .ink = ink_,
        .font = font_,
        .hasRecording = hasRecording(),
        .dragging = dragging_,
        .drag = dragging_ ? drag_ : RecordingLaneDrag{},
        .hoveredMeasure = hoveredMeasure_,
        .focused = focused_,
        .activeFocus = hasActiveFocus(),
    };
}

void RecordingLaneView::invalidateGeometry() {
    geometryDirty_ = true;
    scheduleUpdateIfChanged();
}

void RecordingLaneView::ensureGeometry() const {
    if (!geometryDirty_) {
        return;
    }
    geometryDirty_ = false;
    geometry_ = {};
    if (!hasRecording() || !hasSongAndSequence()) {
        geometry_.centerY = height() > 0.0 ? height() * 0.5 : 0.0;
        return;
    }
    static const audio::RecordingPeaks kEmptyPeaks{};
    const audio::RecordingPeaks& activePeaks = peaks_ != nullptr ? *peaks_ : kEmptyPeaks;
    geometry_ =
        recordingLaneGeometry(*played(), activePeaks, syncPoints_, attackSeconds_, height(),
                              referenceA4Hz_, dragging_ ? &drag_ : nullptr, followsPlayOrder_);
}

void RecordingLaneView::scheduleUpdateIfChanged() {
    if (!isVisible() || !(width() > 0.0) || !(height() > 0.0)) {
        return;
    }
    const VisualSnapshot next = currentSnapshot();
    if (lastRequestedSnapshot_ && *lastRequestedSnapshot_ == next) {
        return;
    }
    lastRequestedSnapshot_ = next;
    update();
}

void RecordingLaneView::setDragging(bool dragging) {
    if (dragging != dragging_) {
        dragging_ = dragging;
        emit draggingChanged();
    }
}

void RecordingLaneView::setHoveredMeasureValue(int measure) {
    if (measure != hoveredMeasure_) {
        hoveredMeasure_ = measure;
        emit hoveredMeasureChanged();
    }
}

void RecordingLaneView::updateHoverAt(const QPointF& pos) {
    hoverPos_ = pos;
    if (!hovering_ || dragging_) {
        return;
    }
    if (!hasRecording() || !hasSongAndSequence()) {
        clearHover();
        return;
    }
    ensureGeometry();
    const std::optional<std::size_t> hit =
        hitRecordingSyncMarker(geometry_, pos.x(), pos.y(), kMarkerHitRadiusPx);
    const int nextMeasure = hit ? static_cast<int>(geometry_.markers[*hit].measure) : -1;
    const bool hoverChanged = (hit != hoveredMarkerIndex_) || (nextMeasure != hoveredMeasure_);
    hoveredMarkerIndex_ = hit;
    setHoveredMeasureValue(nextMeasure);
    const Qt::CursorShape desiredCursor = hit.has_value() ? Qt::SizeHorCursor : Qt::ArrowCursor;
    if (cursor().shape() != desiredCursor) {
        setCursor(desiredCursor);
    }
    if (hoverChanged) {
        scheduleUpdateIfChanged();
    }
}

void RecordingLaneView::clearHover() {
    const bool hadHover = hoveredMarkerIndex_.has_value() || hoveredMeasure_ != -1;
    hoveredMarkerIndex_.reset();
    setHoveredMeasureValue(-1);
    if (cursor().shape() != Qt::ArrowCursor) {
        setCursor(Qt::ArrowCursor);
    }
    if (hadHover) {
        scheduleUpdateIfChanged();
    }
}

void RecordingLaneView::cancelDrag() {
    if (!dragging_) {
        return;
    }
    setDragging(false);
    drag_ = {};
    dragState_ = {};
    setKeepMouseGrab(false);
    if (hovering_) {
        updateHoverAt(hoverPos_);
    } else {
        setCursor(Qt::ArrowCursor);
    }
    invalidateGeometry();
}

void RecordingLaneView::geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) {
    LaneItem::geometryChange(newGeometry, oldGeometry);
    if (newGeometry.size() != oldGeometry.size()) {
        invalidateGeometry();
    }
}

void RecordingLaneView::itemChange(ItemChange change, const ItemChangeData& value) {
    LaneItem::itemChange(change, value);
    if (change == ItemVisibleHasChanged) {
        if (!value.boolValue) {
            hovering_ = false;
            hoverPos_ = {};
            clearHover();
            cancelDrag();
        } else {
            const VisualSnapshot next = currentSnapshot();
            if (!lastPaintedSnapshot_ || *lastPaintedSnapshot_ != next) {
                lastRequestedSnapshot_ = next;
                if (width() > 0.0 && height() > 0.0) {
                    update();
                }
            }
        }
    }
}

void RecordingLaneView::focusInEvent(QFocusEvent* event) {
    LaneItem::focusInEvent(event);
    scheduleUpdateIfChanged();
}

void RecordingLaneView::focusOutEvent(QFocusEvent* event) {
    cancelDrag();
    LaneItem::focusOutEvent(event);
    scheduleUpdateIfChanged();
}

void RecordingLaneView::hoverEnterEvent(QHoverEvent* event) {
    hovering_ = true;
    updateHoverAt(event->position());
}

void RecordingLaneView::hoverMoveEvent(QHoverEvent* event) {
    hovering_ = true;
    updateHoverAt(event->position());
}

void RecordingLaneView::hoverLeaveEvent(QHoverEvent* /*event*/) {
    hovering_ = false;
    hoverPos_ = {};
    clearHover();
}

void RecordingLaneView::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::RightButton) {
        if (dragging_) {
            cancelDrag();
        }
        const QPointF pos = event->position();
        const bool recording = hasRecording();
        int measure = -1;
        std::size_t occurrence = 0;
        bool pinned = false;
        double recordingSeconds = 0.0;

        if (recording) {
            takeByHand();
            if (hasSongAndSequence()) {
                ensureGeometry();
                if (const std::optional<std::size_t> hit =
                        hitRecordingSyncMarker(geometry_, pos.x(), pos.y(), kMarkerHitRadiusPx)) {
                    const RecordingSyncMarker& marker = geometry_.markers[*hit];
                    measure = static_cast<int>(marker.measure);
                    occurrence = marker.occurrence;
                    pinned = marker.pinned;
                    recordingSeconds = std::max(0.0, marker.recordingSeconds);
                } else {
                    const PlayedTime time = *played();
                    const audio::Sequence& seq = time.sequence();
                    const core::Song& song = time.song();
                    const std::span<const audio::PlayedMeasure> played = seq.measures();
                    if (!played.empty() && song.measureCount() > 0) {
                        const double seqSec = time.seconds(pos.x());
                        const audio::RecordingSyncMap syncMap(song, syncPoints_, referenceA4Hz_,
                                                              followsPlayOrder_);
                        recordingSeconds = std::max(
                            0.0, syncMap.at(time.window().seconds(pos.x())).recordingSeconds);
                        if (seqSec < played.front().start) {
                            measure = static_cast<int>(played.front().measure);
                        } else {
                            const std::size_t idx = seq.playedMeasureAt(seqSec);
                            if (idx < played.size() && played[idx].measure < song.measureCount()) {
                                measure = static_cast<int>(played[idx].measure);
                                occurrence = syncMap.measure(idx).occurrence;
                            }
                        }
                        if (measure >= 0) {
                            pinned = isPinned({.measure = static_cast<std::size_t>(measure),
                                               .occurrence = occurrence});
                        }
                    }
                }
            }
        }
        if (!std::isfinite(recordingSeconds) || recordingSeconds < 0.0) {
            recordingSeconds = 0.0;
        }
        emit contextMenuRequested(pos.x(), pos.y(), recording, measure, pinned, recordingSeconds,
                                  static_cast<int>(occurrence));
        event->accept();
        return;
    }
    if (event->button() != Qt::LeftButton) {
        LaneItem::mousePressEvent(event);
        return;
    }
    if (!hasRecording()) {
        event->ignore();
        return;
    }
    takeByHand();
    if (!hasSongAndSequence()) {
        event->accept();
        return;
    }
    ensureGeometry();
    const QPointF pos = event->position();
    if (const std::optional<std::size_t> hit =
            hitRecordingSyncMarker(geometry_, pos.x(), pos.y(), kMarkerHitRadiusPx)) {
        const RecordingSyncMarker& marker = geometry_.markers[*hit];
        const PlayedTime time = *played();

        audio::RecordingSyncMap baselineSyncMap(time.song(), syncPoints_, referenceA4Hz_,
                                                followsPlayOrder_);
        // Recording seconds per second played: per written-tempo second times the speed.
        const double localStretchRate =
            baselineSyncMap.measure(marker.pass).stretchRate * time.speed();

        dragState_ = DragState{
            .moved = false,
            .wasPinned = marker.pinned,
            .measure = marker.measure,
            .pass = marker.pass,
            .pressPos = pos,
            .pointerOffsetPx = pos.x() - marker.x,
            .originalRecordingSeconds = marker.recordingSeconds,
            .originalSequenceSeconds = marker.sequenceSeconds,
            .localStretchRate = localStretchRate,
            .baselineSyncMap = std::move(baselineSyncMap),
        };
        drag_ = RecordingLaneDrag{
            .moving = marker.pinned,
            .measure = marker.measure,
            .targetRecordingSeconds = marker.recordingSeconds,
            .snappedAttackSeconds = std::nullopt,
            .occurrence = marker.occurrence,
        };
        focused_ = placeOf(marker);
        focusedMarker_ = *hit;
        hoveredMarkerIndex_ = hit;
        setHoveredMeasureValue(static_cast<int>(marker.measure));
        setDragging(true);
        setKeepMouseGrab(true);
        setCursor(Qt::SizeHorCursor);
        invalidateGeometry();
        event->accept();
        return;
    }

    if (focused_.has_value()) {
        focused_.reset();
        scheduleUpdateIfChanged();
    }
    event->accept();
}

void RecordingLaneView::mouseMoveEvent(QMouseEvent* event) {
    if (!dragging_) {
        LaneItem::mouseMoveEvent(event);
        return;
    }
    if (!hasRecording() || !hasSongAndSequence()) {
        event->accept();
        return;
    }
    // A click whose hand slips is no drag, however near an attack is.
    dragState_.moved =
        dragState_.moved ||
        std::abs(event->position().x() - dragState_.pressPos.x()) >= kDragMoveThresholdPx;
    if (!dragState_.moved) {
        event->accept();
        return;
    }
    const PlayedTime time = *played();
    const TimeWindow& win = time.window();
    const double adjustedX = event->position().x() - dragState_.pointerOffsetPx;
    const double pointerSeqSeconds = time.seconds(adjustedX);
    const double rawTargetSec = computeDraggedSyncSeconds(
        dragState_.originalSequenceSeconds, dragState_.originalRecordingSeconds, pointerSeqSeconds,
        dragState_.localStretchRate);

    const bool snapEnabled = snapToAttacks_ && !(event->modifiers() & Qt::ShiftModifier);
    std::optional<double> snapped;
    if (snapEnabled && !attackSeconds_.empty()) {
        snapped = snapRecordingTargetSeconds(dragState_.baselineSyncMap, attackSeconds_, win,
                                             rawTargetSec, snapRadiusPx_);
    }
    const double finalTargetSec = snapped.value_or(rawTargetSec);
    if (finalTargetSec != drag_.targetRecordingSeconds || snapped != drag_.snappedAttackSeconds) {
        drag_.targetRecordingSeconds = finalTargetSec;
        drag_.snappedAttackSeconds = snapped;
        invalidateGeometry();
    }
    event->accept();
}

void RecordingLaneView::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton || !dragging_) {
        LaneItem::mouseReleaseEvent(event);
        return;
    }
    setKeepMouseGrab(false);
    const RecordingLaneDrag commit = drag_;
    const bool moved = dragState_.moved;
    const bool wasPinned = dragState_.wasPinned;
    const double origRec = dragState_.originalRecordingSeconds;
    const bool changedValue =
        std::abs(commit.targetRecordingSeconds - origRec) > kDragMatchEpsSeconds;
    const bool snappedToAttack = commit.snappedAttackSeconds.has_value();

    drag_ = {};
    dragState_ = {};
    setDragging(false);
    focused_ = Place{.measure = commit.measure, .occurrence = commit.occurrence};
    hoverPos_ = event->position();
    if (hovering_) {
        updateHoverAt(hoverPos_);
    } else {
        setCursor(Qt::ArrowCursor);
    }
    invalidateGeometry();

    if (moved && (changedValue || !wasPinned || snappedToAttack)) {
        emit syncPointDragged(static_cast<int>(commit.measure), commit.targetRecordingSeconds,
                              snappedToAttack, static_cast<int>(commit.occurrence));
    }
    event->accept();
}

void RecordingLaneView::mouseDoubleClickEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton || !hasRecording() || !hasSongAndSequence()) {
        LaneItem::mouseDoubleClickEvent(event);
        return;
    }
    takeByHand();
    ensureGeometry();
    const QPointF pos = event->position();
    if (const std::optional<std::size_t> hit =
            hitRecordingSyncMarker(geometry_, pos.x(), pos.y(), kMarkerHitRadiusPx)) {
        const RecordingSyncMarker& marker = geometry_.markers[*hit];
        focused_ = placeOf(marker);
        scheduleUpdateIfChanged();
        emit syncPointPinned(static_cast<int>(marker.measure), marker.recordingSeconds,
                             static_cast<int>(marker.occurrence));
        event->accept();
        return;
    }

    const PlayedTime time = *played();
    const audio::Sequence& seq = time.sequence();
    const core::Song& song = time.song();
    const std::span<const audio::PlayedMeasure> played = seq.measures();
    if (played.empty() || song.measureCount() == 0) {
        event->accept();
        return;
    }
    const TimeWindow& win = time.window();
    const double seqSec = time.seconds(pos.x());
    const audio::RecordingSyncMap syncMap(song, syncPoints_, referenceA4Hz_, followsPlayOrder_);
    double targetRec = std::max(0.0, syncMap.at(win.seconds(pos.x())).recordingSeconds);
    if (snapToAttacks_ && !(event->modifiers() & Qt::ShiftModifier) && !attackSeconds_.empty()) {
        if (const std::optional<double> snapped = snapRecordingTargetSeconds(
                syncMap, attackSeconds_, win, targetRec, snapRadiusPx_)) {
            targetRec = *snapped;
        }
    }
    if (seqSec < played.front().start) {
        focused_ = Place{.measure = played.front().measure};
        scheduleUpdateIfChanged();
        emit firstDownbeatRequested(targetRec);
        event->accept();
        return;
    }
    const std::size_t idx = seq.playedMeasureAt(seqSec);
    if (idx < played.size() && played[idx].measure < song.measureCount()) {
        const Place place{.measure = played[idx].measure,
                          .occurrence = syncMap.measure(idx).occurrence};
        focused_ = place;
        scheduleUpdateIfChanged();
        emit syncPointPinned(static_cast<int>(place.measure), targetRec,
                             static_cast<int>(place.occurrence));
    }
    event->accept();
}

void RecordingLaneView::mouseUngrabEvent() {
    if (dragging_) {
        cancelDrag();
    }
    LaneItem::mouseUngrabEvent();
}

void RecordingLaneView::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Escape) {
        if (dragging_) {
            cancelDrag();
            event->accept();
            return;
        }
        if (focused_.has_value()) {
            focused_.reset();
            scheduleUpdateIfChanged();
            event->accept();
            return;
        }
    }
    if (dragging_) {
        LaneItem::keyPressEvent(event);
        return;
    }
    if (!hasRecording()) {
        LaneItem::keyPressEvent(event);
        return;
    }

    if (event->key() == Qt::Key_Delete || event->key() == Qt::Key_Backspace) {
        ensureGeometry(); // the marker lit under the pointer, wherever the lane is now
        std::optional<Place> target;
        if (focused_.has_value() && isPinned(*focused_)) {
            target = focused_;
        } else if (hoveredMarkerIndex_ && *hoveredMarkerIndex_ < geometry_.markers.size() &&
                   isPinned(placeOf(geometry_.markers[*hoveredMarkerIndex_]))) {
            target = placeOf(geometry_.markers[*hoveredMarkerIndex_]);
        }
        if (target.has_value()) {
            emit syncPointRemoved(static_cast<int>(target->measure),
                                  static_cast<int>(target->occurrence));
            event->accept();
            return;
        }
    } else if (event->key() == Qt::Key_Left || event->key() == Qt::Key_Right) {
        if (hasSongAndSequence()) {
            ensureGeometry();
            if (!geometry_.markers.empty()) {
                const std::size_t n = geometry_.markers.size();
                const std::optional<std::size_t> currentIdx = markerFocused();
                std::size_t nextIdx = 0;
                if (event->key() == Qt::Key_Right) {
                    nextIdx = currentIdx ? (*currentIdx + 1) % n : 0;
                } else {
                    nextIdx = currentIdx ? (*currentIdx + n - 1) % n : n - 1;
                }
                focused_ = placeOf(geometry_.markers[nextIdx]);
                focusedMarker_ = nextIdx;
                scheduleUpdateIfChanged();
                event->accept();
                return;
            }
        }
    } else if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter ||
               event->key() == Qt::Key_Space) {
        if (focused_.has_value() && hasSongAndSequence()) {
            ensureGeometry();
            if (const std::optional<std::size_t> at = markerFocused()) {
                const RecordingSyncMarker& marker = geometry_.markers[*at];
                emit syncPointPinned(static_cast<int>(marker.measure), marker.recordingSeconds,
                                     static_cast<int>(marker.occurrence));
                event->accept();
                return;
            }
        }
    }
    LaneItem::keyPressEvent(event);
}

void RecordingLaneView::paint(QPainter* painter) {
    recordingLanePaints.fetch_add(1);
    const VisualSnapshot snapshot = currentSnapshot();
    lastPaintedSnapshot_ = snapshot;
    lastRequestedSnapshot_ = snapshot;

    painter->setRenderHint(QPainter::Antialiasing, true);

    const qreal w = width();
    const qreal h = height();
    if (!(w > 0.0) || !(h > 0.0)) {
        emit painted();
        return;
    }

    // Subtle surface background lets the shared TimeGrid lines show through.
    painter->fillRect(QRectF(0.0, 0.0, w, h), withAlpha(surface_, 0.35f));

    ensureGeometry();

    const qreal rawCenter = geometry_.centerY > 0.0 ? geometry_.centerY : (h * 0.5);
    const qreal centerY = std::floor(rawCenter) + 0.5;
    painter->setPen(QPen(withAlpha(lineColour_, 0.55f), 1.0));
    painter->drawLine(QPointF(0.0, centerY), QPointF(w, centerY));

    if (!hasRecording()) {
        drawEmptyHint(painter);
        emit painted();
        return;
    }

    drawWaveform(painter);
    drawAttacks(painter);
    drawMarkers(painter);
    drawDragPill(painter);

    emit painted();
}

void RecordingLaneView::drawEmptyHint(QPainter* painter) const {
    painter->setFont(font_);
    painter->setPen(withAlpha(ink_, 0.60f));
    painter->drawText(QRectF(12.0, 0.0, std::max(0.0, width() - 24.0), height()),
                      Qt::AlignCenter | Qt::TextWordWrap, tr("No recording attached"));
}

void RecordingLaneView::drawWaveform(QPainter* painter) const {
    if (geometry_.columns.empty()) {
        return;
    }
    const qreal step = width() > kMaxWaveColumns ? std::ceil(width() / kMaxWaveColumns) : 1.0;
    const QColor fill = withAlpha(waveColour_, 0.88f);
    painter->setPen(Qt::NoPen);
    painter->setBrush(fill);
    for (const RecordingWaveColumn& col : geometry_.columns) {
        const qreal top = static_cast<qreal>(col.topY);
        const qreal bottom = static_cast<qreal>(col.bottomY);
        if (bottom - top < 0.25) {
            continue;
        }
        painter->fillRect(QRectF(static_cast<qreal>(col.x), top, step, bottom - top), fill);
    }
}

void RecordingLaneView::drawAttacks(QPainter* painter) const {
    if (geometry_.attacks.empty()) {
        return;
    }
    const qreal topY = std::min(kRecordingLanePad, height() * 0.5);
    const qreal bottomY = std::max(topY, height() - kRecordingLanePad);
    for (const RecordingAttackTick& tick : geometry_.attacks) {
        const qreal tx = std::floor(tick.x) + 0.5;
        if (tick.suggested) {
            painter->setPen(QPen(withAlpha(attackColour_, 0.28f), 5.0, Qt::SolidLine, Qt::FlatCap));
            painter->drawLine(QPointF(tx, 0.0), QPointF(tx, height()));

            painter->setPen(QPen(withAlpha(attackColour_, 0.95f), 2.0, Qt::SolidLine, Qt::FlatCap));
            painter->drawLine(QPointF(tx, 0.0), QPointF(tx, height()));

            const qreal tri = 4.0;
            painter->setPen(Qt::NoPen);
            painter->setBrush(attackColour_);
            const QPolygonF topCap(
                {QPointF(tx - tri, 0.0), QPointF(tx + tri, 0.0), QPointF(tx, tri)});
            painter->drawPolygon(topCap);
        } else {
            painter->setPen(QPen(withAlpha(attackColour_, 0.40f), 1.0, Qt::DotLine));
            painter->drawLine(QPointF(tx, topY), QPointF(tx, bottomY));
        }
    }
}

void RecordingLaneView::drawMarkers(QPainter* painter) const {
    if (geometry_.markers.empty()) {
        return;
    }
    const QFont labelFont = compactLabelFont(font_);
    const QFontMetricsF metrics(labelFont);
    const qreal labelH = metrics.height();
    const bool showLabels = height() >= 28.0;
    qreal lastLabelRight = -1e9;

    for (std::size_t i = 0; i < geometry_.markers.size(); ++i) {
        const RecordingSyncMarker& marker = geometry_.markers[i];
        const bool isDragged =
            dragging_ && marker.measure == dragState_.measure && marker.pass == dragState_.pass;
        const bool isHovered = !dragging_ && hoveredMarkerIndex_ && *hoveredMarkerIndex_ == i;
        const bool isFocused = focused_ == placeOf(marker);
        const bool active = isDragged || isHovered || isFocused;
        const qreal mx = marker.x;
        const qreal lineX = std::floor(mx) + 0.5;
        const qreal radius = active ? kActiveHandleRadius : kHandleRadius;
        const qreal handleCy = std::min(height() * 0.5, kHandleTopPad + radius + 1.0);
        const QColor baseCol = marker.pinned ? pinnedMarkerColour_ : markerColour_;

        // Vertical guide line: solid for pinned anchors, dashed for inferred boundaries.
        QColor lineCol = baseCol;
        lineCol.setAlphaF(marker.pinned ? (active ? 0.95f : 0.78f) : (active ? 0.80f : 0.45f));
        QPen linePen(lineCol, marker.pinned ? (active ? 2.0 : 1.5) : (active ? 1.5 : 1.0),
                     marker.pinned ? Qt::SolidLine : Qt::DashLine);
        painter->setPen(linePen);
        painter->drawLine(QPointF(lineX, handleCy + radius), QPointF(lineX, height()));

        // Active halo around handle.
        if (active) {
            painter->setPen(Qt::NoPen);
            painter->setBrush(withAlpha(baseCol, 0.25f));
            if (marker.pinned) {
                const qreal hr = radius + kHaloExtra;
                const QPolygonF halo({QPointF(mx, handleCy - hr), QPointF(mx + hr, handleCy),
                                      QPointF(mx, handleCy + hr), QPointF(mx - hr, handleCy)});
                painter->drawPolygon(halo);
            } else {
                painter->drawEllipse(QPointF(mx, handleCy), radius + kHaloExtra,
                                     radius + kHaloExtra);
            }
        }

        // Distinct top handle geometry + fill/border (never conveyed by colour alone):
        // pinned = filled diamond, inferred = hollow circle.
        if (marker.pinned) {
            const QPolygonF diamond({QPointF(mx, handleCy - radius), QPointF(mx + radius, handleCy),
                                     QPointF(mx, handleCy + radius),
                                     QPointF(mx - radius, handleCy)});
            QPen borderPen(isFocused ? ink_ : surface_, isFocused ? 1.6 : 1.2);
            borderPen.setJoinStyle(Qt::MiterJoin);
            painter->setPen(borderPen);
            painter->setBrush(pinnedMarkerColour_);
            painter->drawPolygon(diamond);
        } else {
            const qreal circleR = std::max(2.5, radius - 0.5);
            painter->setPen(QPen(markerColour_, active ? 1.8 : 1.4));
            painter->setBrush(surface_);
            painter->drawEllipse(QPointF(mx, handleCy), circleR, circleR);
            if (isFocused) {
                painter->setPen(QPen(ink_, 1.0));
                painter->setBrush(Qt::NoBrush);
                painter->drawEllipse(QPointF(mx, handleCy), circleR + 1.5, circleR + 1.5);
            }
        }

        if (showLabels) {
            const QString label = QString::number(marker.measure + 1);
            const qreal textW = metrics.horizontalAdvance(label);
            const qreal labelX = mx + radius + 3.0;
            if (labelX >= lastLabelRight + 4.0 && labelX + textW <= width() - 2.0) {
                painter->setFont(labelFont);
                painter->setPen(withAlpha(ink_, marker.pinned ? 0.90f : 0.62f));
                painter->drawText(QRectF(labelX, 1.0, textW + 2.0, labelH),
                                  Qt::AlignLeft | Qt::AlignVCenter, label);
                lastLabelRight = labelX + textW;
            }
        }
    }
}

void RecordingLaneView::drawDragPill(QPainter* painter) const {
    if (!dragging_ || height() < 24.0) {
        return;
    }
    qreal anchorX = dragState_.pressPos.x();
    for (const RecordingSyncMarker& marker : geometry_.markers) {
        if (marker.measure == dragState_.measure && marker.pass == dragState_.pass) {
            anchorX = marker.x;
            break;
        }
    }
    const QString label = tr("%1 s", "recording sync timestamp in seconds")
                              .arg(drag_.targetRecordingSeconds, 0, 'f', 2);
    const QFont pillFont = compactLabelFont(font_);
    painter->setFont(pillFont);
    const QFontMetricsF metrics(pillFont);
    const qreal pillW = metrics.horizontalAdvance(label) + 2.0 * kPillPadX;
    const qreal pillH = metrics.height() + 2.0 * kPillPadY;
    const qreal x = std::clamp(anchorX + kPillGap, 4.0, std::max(4.0, width() - pillW - 4.0));
    const qreal y = std::clamp(height() - pillH - 4.0, 2.0, std::max(2.0, height() - pillH - 2.0));
    const QRectF box(x, y, pillW, pillH);
    painter->setPen(QPen(drag_.snappedAttackSeconds ? attackColour_ : pinnedMarkerColour_, 1.0));
    painter->setBrush(surface_);
    painter->drawRoundedRect(box, kPillRadius, kPillRadius);
    painter->setPen(ink_);
    painter->drawText(box, Qt::AlignCenter, label);
}

} // namespace ghostnote::app
