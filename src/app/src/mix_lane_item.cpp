// SPDX-License-Identifier: AGPL-3.0-or-later
#include "mix_lane_item.hpp"

#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/mix_changes.hpp>
#include <ghostnote/core/song.hpp>

#include "mix_changes.hpp"
#include "score_document.hpp"
#include <QCursor>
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
#include <utility>

namespace ghostnote::app {

namespace {

std::atomic<int> mixLanePaints{0};

constexpr double kDotRadius = 4.5;
constexpr double kActiveDotRadius = 5.5;
constexpr double kHaloExtra = 3.0;
constexpr double kCurveWidth = 2.0;
constexpr double kPillPadX = 6.0;
constexpr double kPillPadY = 2.5;
constexpr double kPillRadius = 4.0;
constexpr double kPillGap = 10.0;

} // namespace

MixLaneView::MixLaneView(QQuickItem* parent) : QQuickPaintedItem(parent) {
    setAntialiasing(true);
    setAcceptedMouseButtons(Qt::LeftButton | Qt::RightButton);
    setAcceptHoverEvents(true);
}

void MixLaneView::setAxis(TimeAxis* axis) {
    if (axis == axis_) {
        return;
    }
    if (axis_ != nullptr) {
        disconnect(axis_, nullptr, this, nullptr);
    }
    axis_ = axis;
    if (axis_ != nullptr) {
        connect(axis_, &TimeAxis::viewChanged, this, &MixLaneView::invalidateGeometry);
        connect(axis_, &TimeAxis::timeChanged, this, &MixLaneView::invalidateGeometry);
    }
    invalidateGeometry();
    emit axisChanged();
}

void MixLaneView::setDocument(ScoreDocument* document) {
    if (document == document_) {
        return;
    }
    if (document_ != nullptr) {
        disconnect(document_, nullptr, this, nullptr);
    }
    document_ = document;
    lastCaretTrack_ = document_ != nullptr ? document_->caretTrack() : -1;
    if (document_ != nullptr) {
        connect(document_, &ScoreDocument::songChanged, this, [this] {
            if (dragging_) {
                cancelDrag();
            }
            syncSelectionWithSong();
            invalidateGeometry();
        });
        connect(document_, &ScoreDocument::caretChanged, this, [this] {
            const int nowTrack = document_ != nullptr ? document_->caretTrack() : -1;
            if (nowTrack != lastCaretTrack_) {
                lastCaretTrack_ = nowTrack;
                selected_.reset();
                cancelDrag();
                invalidateGeometry();
            }
        });
    }
    selected_.reset();
    cancelDrag();
    invalidateGeometry();
    emit documentChanged();
}

void MixLaneView::setParameter(const QString& parameter) {
    if (parameter == parameter_) {
        return;
    }
    parameter_ = parameter;
    selected_.reset();
    cancelDrag();
    invalidateGeometry();
    emit parameterChanged();
}

void MixLaneView::setHue(const QColor& colour) {
    if (colour != hue_) {
        hue_ = colour;
        update();
        emit coloursChanged();
    }
}

void MixLaneView::setSurface(const QColor& colour) {
    if (colour != surface_) {
        surface_ = colour;
        update();
        emit coloursChanged();
    }
}

void MixLaneView::setLineColour(const QColor& colour) {
    if (colour != lineColour_) {
        lineColour_ = colour;
        update();
        emit coloursChanged();
    }
}

void MixLaneView::setInk(const QColor& colour) {
    if (colour != ink_) {
        ink_ = colour;
        update();
        emit coloursChanged();
    }
}

void MixLaneView::setFont(const QFont& font) {
    if (font != font_) {
        font_ = font;
        update();
        emit coloursChanged();
    }
}

int MixLaneView::paints() {
    return mixLanePaints.load();
}

TimeWindow MixLaneView::timeWindow() const noexcept {
    if (axis_ == nullptr) {
        return {};
    }
    return {.start = axis_->start(), .pixelsPerSecond = axis_->pixelsPerSecond(), .width = width()};
}

int MixLaneView::currentTrack() const noexcept {
    return document_ != nullptr ? document_->caretTrack() : -1;
}

std::optional<core::MixParameter> MixLaneView::resolvedParameter() const {
    return laneParameter(parameter_);
}

bool MixLaneView::hasSongAndSequence() const noexcept {
    return axis_ != nullptr && document_ != nullptr && axis_->sequence() && document_->song() &&
           width() > 0.0 && height() > 0.0;
}

bool MixLaneView::isPointSelected(const MixLanePoint& point) const noexcept {
    if (!selected_ || selected_->measure != point.measure || selected_->offset != point.offset) {
        return false;
    }
    return !selected_->pass || *selected_->pass == point.pass;
}

std::optional<std::size_t> MixLaneView::selectedPointIndex() const noexcept {
    if (!selected_) {
        return std::nullopt;
    }
    std::optional<std::size_t> fallback;
    for (std::size_t i = 0; i < geometry_.points.size(); ++i) {
        const MixLanePoint& point = geometry_.points[i];
        if (point.measure == selected_->measure && point.offset == selected_->offset) {
            if (selected_->pass && point.pass == *selected_->pass) {
                return i;
            }
            if (!fallback) {
                fallback = i;
            }
        }
    }
    return fallback;
}

QString MixLaneView::formatValue(core::MixParameter parameter, double value) const {
    const int percent = static_cast<int>(std::lround(std::abs(value) * 100.0));
    if (parameter == core::MixParameter::Volume) {
        return tr("%1%").arg(percent);
    }
    if (percent == 0) {
        return tr("C", "pan centre");
    }
    return value < 0.0 ? tr("%1% L", "pan left").arg(percent)
                       : tr("%1% R", "pan right").arg(percent);
}

void MixLaneView::invalidateGeometry() {
    geometryDirty_ = true;
    if (isVisible()) {
        update();
    }
}

void MixLaneView::ensureGeometry() const {
    if (!geometryDirty_) {
        return;
    }
    geometryDirty_ = false;
    geometry_ = {};
    const std::optional<core::MixParameter> parameter = resolvedParameter();
    const int track = currentTrack();
    if (!hasSongAndSequence() || !parameter || track < 0 ||
        static_cast<std::size_t>(track) >= document_->song()->trackCount()) {
        return;
    }
    geometry_ =
        mixLaneGeometry(*axis_->sequence(), *document_->song(), static_cast<std::size_t>(track),
                        *parameter, timeWindow(), height(), dragging_ ? &drag_ : nullptr);
}

void MixLaneView::syncSelectionWithSong() {
    const std::optional<core::MixParameter> parameter = resolvedParameter();
    const int track = currentTrack();
    if (!selected_ || document_ == nullptr || !document_->song() || !parameter || track < 0 ||
        static_cast<std::size_t>(track) >= document_->song()->trackCount()) {
        selected_.reset();
        return;
    }
    const std::span<const core::MixChange> changes = core::changesIn(
        document_->song()->track(static_cast<std::size_t>(track)), selected_->measure);
    const bool exists = std::ranges::any_of(changes, [&](const core::MixChange& change) {
        return change.parameter == *parameter && change.offset == selected_->offset;
    });
    if (!exists) {
        selected_.reset();
    }
}

void MixLaneView::updateHover() {
    if (!hovering_ || dragging_) {
        return;
    }
    ensureGeometry();
    const std::optional<std::size_t> hit = hitMixLanePoint(geometry_, hoverPos_.x(), hoverPos_.y());
    if (hit != hoveredIndex_) {
        hoveredIndex_ = hit;
    }
    if (hit) {
        setCursor(Qt::PointingHandCursor);
    } else if (hasSongAndSequence() && mixLanePlaceAt(*axis_->sequence(), *document_->song(),
                                                      timeWindow(), hoverPos_.x())) {
        setCursor(Qt::CrossCursor);
    } else {
        unsetCursor();
    }
}

void MixLaneView::setDragging(bool dragging) {
    if (dragging != dragging_) {
        dragging_ = dragging;
        emit draggingChanged();
    }
}

void MixLaneView::cancelDrag() {
    if (!dragging_) {
        return;
    }
    setDragging(false);
    setKeepMouseGrab(false);
    unsetCursor();
}

void MixLaneView::openContextAt(double x, double y) {
    ensureGeometry();
    const std::optional<core::MixParameter> parameter = resolvedParameter();
    if (!hasSongAndSequence() || !parameter) {
        return;
    }
    if (const std::optional<std::size_t> hit = hitMixLanePoint(geometry_, x, y)) {
        const MixLanePoint& point = geometry_.points[*hit];
        selected_ = PointRef{.measure = point.measure, .offset = point.offset, .pass = point.pass};
        contextPoint_ = selected_;
        contextPlace_.reset();
        invalidateGeometry();
        emit contextMenuRequested(x, y, true, point.gradual);
        return;
    }
    if (const std::optional<MixLanePlace> place =
            mixLanePlaceAt(*axis_->sequence(), *document_->song(), timeWindow(), x)) {
        contextPoint_.reset();
        contextPlace_ = *place;
        contextValue_ = mixValue(*parameter, mixLaneValue(*parameter, y, height()));
        emit contextMenuRequested(x, y, false, false);
    }
}

void MixLaneView::toggleContextGradual() {
    const std::optional<core::MixParameter> parameter = resolvedParameter();
    const int track = currentTrack();
    if (!contextPoint_ || document_ == nullptr || !document_->song() || !parameter || track < 0 ||
        static_cast<std::size_t>(track) >= document_->song()->trackCount()) {
        return;
    }
    const std::span<const core::MixChange> changes = core::changesIn(
        document_->song()->track(static_cast<std::size_t>(track)), contextPoint_->measure);
    for (const core::MixChange& change : changes) {
        if (change.parameter == *parameter && change.offset == contextPoint_->offset) {
            document_->setMixPoint(track, parameter_, static_cast<int>(change.measure),
                                   static_cast<int>(change.offset.numerator()),
                                   static_cast<int>(change.offset.denominator()), change.value,
                                   !change.gradual);
            return;
        }
    }
}

void MixLaneView::removeContextPoint() {
    const int track = currentTrack();
    if (!contextPoint_ || document_ == nullptr || track < 0) {
        return;
    }
    const PointRef target = *contextPoint_;
    contextPoint_.reset();
    if (selected_ && selected_->measure == target.measure && selected_->offset == target.offset) {
        selected_.reset();
    }
    document_->removeMixPoint(track, parameter_, static_cast<int>(target.measure),
                              static_cast<int>(target.offset.numerator()),
                              static_cast<int>(target.offset.denominator()));
}

void MixLaneView::addContextPoint() {
    const int track = currentTrack();
    if (!contextPlace_ || document_ == nullptr || track < 0) {
        return;
    }
    const MixLanePlace target = *contextPlace_;
    contextPlace_.reset();
    selected_ = PointRef{.measure = target.measure, .offset = target.offset, .pass = std::nullopt};
    document_->setMixPoint(track, parameter_, static_cast<int>(target.measure),
                           static_cast<int>(target.offset.numerator()),
                           static_cast<int>(target.offset.denominator()), contextValue_, false);
}

void MixLaneView::geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) {
    QQuickPaintedItem::geometryChange(newGeometry, oldGeometry);
    if (newGeometry.size() != oldGeometry.size()) {
        invalidateGeometry();
    }
}

void MixLaneView::itemChange(ItemChange change, const ItemChangeData& value) {
    QQuickPaintedItem::itemChange(change, value);
    if (change == ItemVisibleHasChanged && !value.boolValue) {
        hovering_ = false;
        hoveredIndex_.reset();
        cancelDrag();
    }
}

void MixLaneView::hoverEnterEvent(QHoverEvent* event) {
    hovering_ = true;
    hoverPos_ = event->position();
    updateHover();
    update();
}

void MixLaneView::hoverMoveEvent(QHoverEvent* event) {
    hovering_ = true;
    hoverPos_ = event->position();
    updateHover();
    update();
}

void MixLaneView::hoverLeaveEvent(QHoverEvent* /*event*/) {
    hovering_ = false;
    hoverPos_ = {};
    hoveredIndex_.reset();
    unsetCursor();
    update();
}

void MixLaneView::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::RightButton) {
        forceActiveFocus(Qt::MouseFocusReason);
        if (dragging_) {
            cancelDrag();
            invalidateGeometry();
        }
        openContextAt(event->position().x(), event->position().y());
        event->accept();
        return;
    }
    if (event->button() != Qt::LeftButton) {
        QQuickPaintedItem::mousePressEvent(event);
        return;
    }
    forceActiveFocus(Qt::MouseFocusReason);
    ensureGeometry();
    const std::optional<core::MixParameter> parameter = resolvedParameter();
    const int track = currentTrack();
    if (!hasSongAndSequence() || !parameter || track < 0) {
        event->accept();
        return;
    }
    if (const std::optional<std::size_t> hit =
            hitMixLanePoint(geometry_, event->position().x(), event->position().y())) {
        const MixLanePoint& point = geometry_.points[*hit];
        selected_ = PointRef{.measure = point.measure, .offset = point.offset, .pass = point.pass};
        setDragging(true);
        drag_ = {.moving = true,
                 .fromMeasure = point.measure,
                 .fromOffset = point.offset,
                 .toMeasure = point.measure,
                 .toOffset = point.offset,
                 .value = point.value,
                 .gradual = point.gradual};
        dragOriginalValue_ = point.value;
        hoverPos_ = point.pos;
        setKeepMouseGrab(true);
        setCursor(Qt::SizeAllCursor);
        invalidateGeometry();
        event->accept();
        return;
    }
    const std::optional<MixLanePlace> place =
        mixLanePlaceAt(*axis_->sequence(), *document_->song(), timeWindow(), event->position().x());
    if (!place) {
        if (selected_) {
            selected_.reset();
            invalidateGeometry();
        }
        event->accept();
        return;
    }
    const double value =
        mixValue(*parameter, mixLaneValue(*parameter, event->position().y(), height()));
    setDragging(true);
    drag_ = {.moving = false,
             .fromMeasure = 0,
             .fromOffset = {},
             .toMeasure = place->measure,
             .toOffset = place->offset,
             .value = value,
             .gradual = false};
    selected_ = PointRef{.measure = place->measure, .offset = place->offset, .pass = std::nullopt};
    hoverPos_ = event->position();
    setKeepMouseGrab(true);
    setCursor(Qt::SizeAllCursor);
    invalidateGeometry();
    event->accept();
}

void MixLaneView::mouseMoveEvent(QMouseEvent* event) {
    if (!dragging_) {
        QQuickPaintedItem::mouseMoveEvent(event);
        return;
    }
    const std::optional<core::MixParameter> parameter = resolvedParameter();
    if (!hasSongAndSequence() || !parameter) {
        event->accept();
        return;
    }
    const std::span<const audio::PlayedMeasure> played = axis_->sequence()->measures();
    if (played.empty()) {
        event->accept();
        return;
    }
    const double speed = axis_->sequence()->speed();
    const TimeWindow window = timeWindow();
    const double minX = std::max(0.0, window.x(played.front().start * speed));
    const double maxX = std::min(width(), window.x(played.back().end * speed));
    if (!(maxX > minX)) {
        event->accept();
        return;
    }
    const double clampedX = std::clamp(event->position().x(), minX, std::max(minX, maxX - 1e-6));
    const std::optional<MixLanePlace> place =
        mixLanePlaceAt(*axis_->sequence(), *document_->song(), window, clampedX);
    const double value =
        mixValue(*parameter, mixLaneValue(*parameter, event->position().y(), height()));
    const bool movedPlace =
        place && (place->measure != drag_.toMeasure || place->offset != drag_.toOffset);
    if (movedPlace || value != drag_.value || event->position() != hoverPos_) {
        if (place) {
            drag_.toMeasure = place->measure;
            drag_.toOffset = place->offset;
        }
        drag_.value = value;
        hoverPos_ = {clampedX, std::clamp(event->position().y(), kMixLanePad,
                                          std::max(kMixLanePad, height() - kMixLanePad))};
        selected_ =
            PointRef{.measure = drag_.toMeasure, .offset = drag_.toOffset, .pass = std::nullopt};
        invalidateGeometry();
    }
    event->accept();
}

void MixLaneView::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton || !dragging_) {
        QQuickPaintedItem::mouseReleaseEvent(event);
        return;
    }
    setKeepMouseGrab(false);
    const MixLaneDrag commit = drag_;
    const double original = dragOriginalValue_;
    setDragging(false);
    unsetCursor();
    const int track = currentTrack();
    if (document_ != nullptr && track >= 0) {
        if (commit.moving) {
            if (commit.toMeasure != commit.fromMeasure || commit.toOffset != commit.fromOffset ||
                commit.value != original) {
                document_->moveMixPoint(track, parameter_, static_cast<int>(commit.fromMeasure),
                                        static_cast<int>(commit.fromOffset.numerator()),
                                        static_cast<int>(commit.fromOffset.denominator()),
                                        static_cast<int>(commit.toMeasure),
                                        static_cast<int>(commit.toOffset.numerator()),
                                        static_cast<int>(commit.toOffset.denominator()),
                                        commit.value, commit.gradual);
            }
        } else {
            document_->setMixPoint(track, parameter_, static_cast<int>(commit.toMeasure),
                                   static_cast<int>(commit.toOffset.numerator()),
                                   static_cast<int>(commit.toOffset.denominator()), commit.value,
                                   commit.gradual);
        }
        selected_ =
            PointRef{.measure = commit.toMeasure, .offset = commit.toOffset, .pass = std::nullopt};
    }
    hoverPos_ = event->position();
    invalidateGeometry();
    updateHover();
    event->accept();
}

void MixLaneView::mouseUngrabEvent() {
    if (dragging_) {
        const bool wasMoving = drag_.moving;
        const PointRef orig{
            .measure = drag_.fromMeasure, .offset = drag_.fromOffset, .pass = std::nullopt};
        cancelDrag();
        if (wasMoving) {
            selected_ = orig;
        } else {
            selected_.reset();
        }
        invalidateGeometry();
    }
    QQuickPaintedItem::mouseUngrabEvent();
}

void MixLaneView::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Escape) {
        if (dragging_) {
            const bool wasMoving = drag_.moving;
            const PointRef orig{
                .measure = drag_.fromMeasure, .offset = drag_.fromOffset, .pass = std::nullopt};
            cancelDrag();
            if (wasMoving) {
                selected_ = orig;
            } else {
                selected_.reset();
            }
            invalidateGeometry();
            event->accept();
            return;
        }
        if (selected_) {
            selected_.reset();
            invalidateGeometry();
            event->accept();
            return;
        }
    }
    if (dragging_) {
        QQuickPaintedItem::keyPressEvent(event);
        return;
    }
    const std::optional<core::MixParameter> parameter = resolvedParameter();
    const int track = currentTrack();
    if (!hasSongAndSequence() || !parameter || track < 0 ||
        static_cast<std::size_t>(track) >= document_->song()->trackCount()) {
        QQuickPaintedItem::keyPressEvent(event);
        return;
    }
    if (event->key() == Qt::Key_Delete || event->key() == Qt::Key_Backspace) {
        if (selected_) {
            const PointRef target = *selected_;
            selected_.reset();
            document_->removeMixPoint(track, parameter_, static_cast<int>(target.measure),
                                      static_cast<int>(target.offset.numerator()),
                                      static_cast<int>(target.offset.denominator()));
            invalidateGeometry();
            event->accept();
            return;
        }
    } else if (event->key() == Qt::Key_G) {
        if (selected_) {
            const std::span<const core::MixChange> changes = core::changesIn(
                document_->song()->track(static_cast<std::size_t>(track)), selected_->measure);
            for (const core::MixChange& change : changes) {
                if (change.parameter == *parameter && change.offset == selected_->offset) {
                    document_->setMixPoint(track, parameter_, static_cast<int>(change.measure),
                                           static_cast<int>(change.offset.numerator()),
                                           static_cast<int>(change.offset.denominator()),
                                           change.value, !change.gradual);
                    event->accept();
                    return;
                }
            }
        }
    } else if (event->key() == Qt::Key_Left || event->key() == Qt::Key_Right) {
        ensureGeometry();
        if (!geometry_.points.empty()) {
            const std::size_t n = geometry_.points.size();
            const std::optional<std::size_t> current = selectedPointIndex();
            std::size_t next = 0;
            if (event->key() == Qt::Key_Right) {
                next = current ? (*current + 1) % n : 0;
            } else {
                next = current ? (*current + n - 1) % n : n - 1;
            }
            const MixLanePoint& point = geometry_.points[next];
            selected_ =
                PointRef{.measure = point.measure, .offset = point.offset, .pass = point.pass};
            invalidateGeometry();
            event->accept();
            return;
        }
    } else if (event->key() == Qt::Key_Menu ||
               (event->key() == Qt::Key_F10 && (event->modifiers() & Qt::ShiftModifier))) {
        ensureGeometry();
        if (const std::optional<std::size_t> idx = selectedPointIndex()) {
            const MixLanePoint& point = geometry_.points[*idx];
            contextPoint_ =
                PointRef{.measure = point.measure, .offset = point.offset, .pass = point.pass};
            contextPlace_.reset();
            emit contextMenuRequested(point.pos.x(), point.pos.y(), true, point.gradual);
        } else {
            openContextAt(width() * 0.5, height() * 0.5);
        }
        event->accept();
        return;
    }
    QQuickPaintedItem::keyPressEvent(event);
}

void MixLaneView::paint(QPainter* painter) {
    mixLanePaints.fetch_add(1);
    painter->setRenderHint(QPainter::Antialiasing, true);

    const std::optional<core::MixParameter> parameter = resolvedParameter();
    const int track = currentTrack();
    if (!hasSongAndSequence() || !parameter || track < 0 ||
        static_cast<std::size_t>(track) >= document_->song()->trackCount()) {
        emit painted();
        return;
    }
    ensureGeometry();

    if (*parameter == core::MixParameter::Pan) {
        drawPanCentre(painter);
    }
    drawAreaFill(painter, *parameter);
    drawCurve(painter);
    drawPoints(painter);
    drawValuePill(painter, *parameter);

    emit painted();
}

void MixLaneView::drawPanCentre(QPainter* painter) const {
    const qreal y = std::floor(mixLaneY(core::MixParameter::Pan, 0.0, height())) + 0.5;
    QColor guide = lineColour_;
    guide.setAlphaF(0.6f);
    QPen pen(guide, 1.0, Qt::DashLine);
    painter->setPen(pen);
    painter->drawLine(QPointF(0.0, y), QPointF(width(), y));
}

void MixLaneView::drawAreaFill(QPainter* painter, core::MixParameter parameter) const {
    if (geometry_.line.size() < 2) {
        return;
    }
    const qreal baseY = mixLaneY(parameter, 0.0, height());
    QPolygonF polygon;
    polygon.reserve(static_cast<qsizetype>(geometry_.line.size()) + 2);
    for (const QPointF& pt : geometry_.line) {
        polygon.append(pt);
    }
    polygon.append(QPointF(geometry_.line.back().x(), baseY));
    polygon.append(QPointF(geometry_.line.front().x(), baseY));
    QColor fill = hue_;
    fill.setAlphaF(0.16f);
    painter->setPen(Qt::NoPen);
    painter->setBrush(fill);
    painter->drawPolygon(polygon, Qt::OddEvenFill);
}

void MixLaneView::drawCurve(QPainter* painter) const {
    if (geometry_.line.size() < 2) {
        return;
    }
    QPen pen(hue_, kCurveWidth, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    painter->setPen(pen);
    painter->setBrush(Qt::NoBrush);
    painter->drawPolyline(geometry_.line.data(), static_cast<int>(geometry_.line.size()));
}

void MixLaneView::drawPoints(QPainter* painter) const {
    for (std::size_t i = 0; i < geometry_.points.size(); ++i) {
        const MixLanePoint& point = geometry_.points[i];
        const bool selected = isPointSelected(point);
        const bool hovered = !dragging_ && hoveredIndex_ && *hoveredIndex_ == i;
        const bool dragged =
            dragging_ && point.measure == drag_.toMeasure && point.offset == drag_.toOffset;
        const bool active = selected || hovered || dragged;
        const qreal radius = active ? kActiveDotRadius : kDotRadius;

        if (active) {
            QColor halo = hue_;
            halo.setAlphaF(selected || dragged ? 0.32f : 0.2f);
            painter->setPen(Qt::NoPen);
            painter->setBrush(halo);
            painter->drawEllipse(point.pos, radius + kHaloExtra, radius + kHaloExtra);
        }

        if (point.gradual) {
            painter->setPen(QPen(hue_, 2.0));
            painter->setBrush(surface_);
        } else {
            painter->setPen(QPen(surface_, 1.5));
            painter->setBrush(hue_);
        }
        painter->drawEllipse(point.pos, radius, radius);
    }
}

void MixLaneView::drawValuePill(QPainter* painter, core::MixParameter parameter) const {
    if (!dragging_ && !hovering_) {
        return;
    }
    QPointF anchor;
    double value = 0.0;
    bool show = false;
    if (dragging_) {
        value = drag_.value;
        anchor = QPointF(hoverPos_.x(), mixLaneY(parameter, drag_.value, height()));
        for (const MixLanePoint& pt : geometry_.points) {
            if (pt.measure == drag_.toMeasure && pt.offset == drag_.toOffset) {
                anchor = pt.pos;
                break;
            }
        }
        show = true;
    } else if (hoveredIndex_ && *hoveredIndex_ < geometry_.points.size()) {
        const MixLanePoint& pt = geometry_.points[*hoveredIndex_];
        anchor = pt.pos;
        value = pt.value;
        show = true;
    } else if (hovering_ && mixLanePlaceAt(*axis_->sequence(), *document_->song(), timeWindow(),
                                           hoverPos_.x())) {
        value = mixValue(parameter, mixLaneValue(parameter, hoverPos_.y(), height()));
        anchor = hoverPos_;
        show = true;
    }
    if (!show) {
        return;
    }
    const QString label = formatValue(parameter, value);
    painter->setFont(font_);
    const QFontMetricsF metrics(font_);
    const qreal pillW = metrics.horizontalAdvance(label) + 2.0 * kPillPadX;
    const qreal pillH = metrics.height() + 2.0 * kPillPadY;
    qreal x = anchor.x() - pillW * 0.5;
    x = std::clamp(x, 4.0, std::max(4.0, width() - pillW - 4.0));
    qreal y = anchor.y() - pillH - kPillGap;
    if (y < 2.0) {
        y = std::min(anchor.y() + kPillGap, std::max(2.0, height() - pillH - 2.0));
    }
    const QRectF box(x, y, pillW, pillH);
    painter->setPen(QPen(lineColour_, 1.0));
    painter->setBrush(surface_);
    painter->drawRoundedRect(box, kPillRadius, kPillRadius);
    painter->setPen(ink_);
    painter->drawText(box, Qt::AlignCenter, label);
}

} // namespace ghostnote::app
