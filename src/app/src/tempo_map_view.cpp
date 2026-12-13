// SPDX-License-Identifier: AGPL-3.0-or-later
#include "tempo_map_view.hpp"

#include <QFont>
#include <QPainter>
#include <QPainterPath>
#include <QPen>

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace ghostnote::app {

namespace {

constexpr double kLeftMargin = 40.0;
constexpr double kRightMargin = 12.0;
constexpr double kTopMargin = 14.0;
constexpr double kBottomMargin = 20.0;

struct AxisRange {
    double minBpm = 100.0;
    double maxBpm = 140.0;
};

AxisRange computeBpmRange(const TempoMapSnapshot& snapshot) noexcept {
    const double span = std::max(0.0, snapshot.maxBpm - snapshot.minBpm);
    const double pad = std::max(15.0, span * 0.2);
    const double minBpm = std::max(0.0, std::floor((snapshot.minBpm - pad) / 10.0) * 10.0);
    double maxBpm = std::ceil((snapshot.maxBpm + pad) / 10.0) * 10.0;
    if (maxBpm - minBpm < 20.0) {
        maxBpm = minBpm + 20.0;
    }
    return AxisRange{.minBpm = minBpm, .maxBpm = maxBpm};
}

} // namespace

TempoMapModel::TempoMapModel(QObject* parent) : QAbstractListModel(parent) {}

void TempoMapModel::setDocument(ScoreDocument* document) {
    if (document == document_) {
        return;
    }
    if (document_) {
        disconnect(document_, nullptr, this, nullptr);
    }
    document_ = document;
    if (document_) {
        connect(document_, &ScoreDocument::songChanged, this, &TempoMapModel::markDirtyOrRefresh);
        connect(document_, &ScoreDocument::songReplaced, this, &TempoMapModel::markDirtyOrRefresh);
        connect(document_, &ScoreDocument::practiceChanged, this,
                &TempoMapModel::onPracticeChanged);
    }
    emit documentChanged();
    emit practiceChanged();
    markDirtyOrRefresh();
}

void TempoMapModel::setActive(bool active) {
    if (active == active_) {
        return;
    }
    active_ = active;
    emit activeChanged();
    if (active_ && dirty_) {
        refresh();
    }
}

void TempoMapModel::setCurrentMeasure(int measure) {
    const int normalized = std::max(0, measure);
    if (normalized == currentMeasure_) {
        return;
    }
    const int previousActive = activePointIndex_;
    currentMeasure_ = normalized;
    activePointIndex_ = activeTempoPointIndex(snapshot_, currentMeasure_);
    emit currentMeasureChanged();
    emit currentChanged();

    if (previousActive != activePointIndex_) {
        const auto rows = static_cast<int>(snapshot_.points.size());
        if (previousActive >= 0 && previousActive < rows) {
            const QModelIndex idx = index(previousActive);
            emit dataChanged(idx, idx, {IsCurrentRole});
        }
        if (activePointIndex_ >= 0 && activePointIndex_ < rows) {
            const QModelIndex idx = index(activePointIndex_);
            emit dataChanged(idx, idx, {IsCurrentRole});
        }
    }
}

int TempoMapModel::practiceSpeed() const noexcept {
    return document_ ? document_->speed() : 100;
}

const TempoMapPoint* TempoMapModel::activePoint() const noexcept {
    if (activePointIndex_ < 0 ||
        static_cast<std::size_t>(activePointIndex_) >= snapshot_.points.size()) {
        return nullptr;
    }
    return &snapshot_.points[static_cast<std::size_t>(activePointIndex_)];
}

double TempoMapModel::currentWrittenBpm() const noexcept {
    if (const TempoMapPoint* point = activePoint()) {
        return point->bpm;
    }
    return document_ ? static_cast<double>(document_->tempo()) : 120.0;
}

QString TempoMapModel::currentWrittenBpmText() const {
    return formatTempoBpm(currentWrittenBpm());
}

double TempoMapModel::currentEffectiveBpm() const noexcept {
    return effectiveTempoBpm(currentWrittenBpm(), practiceSpeed());
}

QString TempoMapModel::currentEffectiveBpmText() const {
    return formatTempoBpm(currentEffectiveBpm());
}

int TempoMapModel::currentBeatDenominator() const noexcept {
    if (const TempoMapPoint* point = activePoint()) {
        return point->beatDenominator;
    }
    return 4;
}

bool TempoMapModel::currentBeatDotted() const noexcept {
    if (const TempoMapPoint* point = activePoint()) {
        return point->dotted;
    }
    return false;
}

QString TempoMapModel::currentBeatSymbol() const {
    return beatUnitSymbol(currentBeatDenominator(), currentBeatDotted());
}

QString TempoMapModel::currentBeatLabel() const {
    return beatUnitLabel(currentBeatDenominator(), currentBeatDotted());
}

int TempoMapModel::rowCount(const QModelIndex& parent) const {
    if (parent.isValid()) {
        return 0;
    }
    return static_cast<int>(snapshot_.points.size());
}

QVariant TempoMapModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() < 0 ||
        static_cast<std::size_t>(index.row()) >= snapshot_.points.size()) {
        return {};
    }
    const TempoMapPoint& point = snapshot_.points[static_cast<std::size_t>(index.row())];
    switch (role) {
    case MeasureNumberRole:
        return point.measure + 1;
    case MeasureIndexRole:
        return point.measure;
    case PositionLabelRole:
        return measurePositionLabel(point.measure, point.offset);
    case BeatDenominatorRole:
        return point.beatDenominator;
    case BeatDottedRole:
        return point.dotted;
    case BeatSymbolRole:
        return beatUnitSymbol(point.beatDenominator, point.dotted);
    case BeatLabelRole:
        return beatUnitLabel(point.beatDenominator, point.dotted);
    case WrittenBpmRole:
        return point.bpm;
    case WrittenBpmTextRole:
        return formatTempoBpm(point.bpm);
    case EffectiveBpmRole:
        return effectiveTempoBpm(point.bpm, practiceSpeed());
    case EffectiveBpmTextRole:
        return formatTempoBpm(effectiveTempoBpm(point.bpm, practiceSpeed()));
    case GradualRole:
        return point.gradual;
    case TransitionRole:
        return transitionKey(point.transition);
    case TransitionLabelRole:
        return transitionLabel(point.transition);
    case FirstRole:
        return point.first;
    case PlayCountRole:
        return point.playCount;
    case IsCurrentRole:
        return index.row() == activePointIndex_;
    default:
        return {};
    }
}

QHash<int, QByteArray> TempoMapModel::roleNames() const {
    return {
        {MeasureNumberRole, QByteArrayLiteral("measureNumber")},
        {MeasureIndexRole, QByteArrayLiteral("measureIndex")},
        {PositionLabelRole, QByteArrayLiteral("positionLabel")},
        {BeatDenominatorRole, QByteArrayLiteral("beatDenominator")},
        {BeatDottedRole, QByteArrayLiteral("beatDotted")},
        {BeatSymbolRole, QByteArrayLiteral("beatSymbol")},
        {BeatLabelRole, QByteArrayLiteral("beatLabel")},
        {WrittenBpmRole, QByteArrayLiteral("writtenBpm")},
        {WrittenBpmTextRole, QByteArrayLiteral("writtenBpmText")},
        {EffectiveBpmRole, QByteArrayLiteral("effectiveBpm")},
        {EffectiveBpmTextRole, QByteArrayLiteral("effectiveBpmText")},
        {GradualRole, QByteArrayLiteral("gradual")},
        {TransitionRole, QByteArrayLiteral("transition")},
        {TransitionLabelRole, QByteArrayLiteral("transitionLabel")},
        {FirstRole, QByteArrayLiteral("first")},
        {PlayCountRole, QByteArrayLiteral("playCount")},
        {IsCurrentRole, QByteArrayLiteral("isCurrent")},
    };
}

void TempoMapModel::markDirtyOrRefresh() {
    dirty_ = true;
    if (active_) {
        refresh();
    }
}

void TempoMapModel::refresh() {
    dirty_ = false;
    beginResetModel();
    const core::Song* songPtr = nullptr;
    std::shared_ptr<const core::Song> held;
    if (document_) {
        held = document_->song();
        songPtr = held ? held.get() : document_->editedSong();
    }
    if (songPtr != nullptr) {
        snapshot_ = buildTempoMapSnapshot(*songPtr);
    } else {
        snapshot_ = TempoMapSnapshot{};
    }
    activePointIndex_ = activeTempoPointIndex(snapshot_, currentMeasure_);
    ++revision_;
    endResetModel();
    emit mapChanged();
    emit currentChanged();
}

void TempoMapModel::onPracticeChanged() {
    emit practiceChanged();
    emit currentChanged();
    if (active_ && !snapshot_.points.empty()) {
        emit dataChanged(index(0), index(static_cast<int>(snapshot_.points.size()) - 1),
                         {EffectiveBpmRole, EffectiveBpmTextRole});
    }
}

// ---- TempoMapGraph -----------------------------------------------------------

TempoMapGraph::TempoMapGraph(QQuickItem* parent) : QQuickPaintedItem(parent) {
    connect(this, &TempoMapGraph::appearanceChanged, this, [this] { update(); });
}

void TempoMapGraph::setModel(TempoMapModel* model) {
    if (model == model_) {
        return;
    }
    if (model_) {
        disconnect(model_, nullptr, this, nullptr);
    }
    model_ = model;
    if (model_) {
        connect(model_, &TempoMapModel::mapChanged, this, [this] { update(); });
        connect(model_, &TempoMapModel::currentMeasureChanged, this, [this] { update(); });
    }
    emit modelChanged();
    update();
}

QRectF TempoMapGraph::plotRect() const {
    const double w = std::max(0.0, width() - kLeftMargin - kRightMargin);
    const double h = std::max(0.0, height() - kTopMargin - kBottomMargin);
    return QRectF(kLeftMargin, kTopMargin, w, h);
}

int TempoMapGraph::measureAtX(double x) const {
    if (!model_) {
        return -1;
    }
    const TempoMapSnapshot& snapshot = model_->snapshot();
    if (snapshot.measureCount <= 0 || snapshot.totalLength <= 0.0 ||
        snapshot.measureStarts.size() < 2) {
        return -1;
    }
    const QRectF plot = plotRect();
    if (plot.width() <= 0.0) {
        return -1;
    }
    const double clampedX = std::clamp(x, plot.left(), plot.right());
    const double pos = ((clampedX - plot.left()) / plot.width()) * snapshot.totalLength;
    const auto begin = snapshot.measureStarts.begin() + 1;
    const auto end = snapshot.measureStarts.end() - 1;
    const auto it = std::upper_bound(begin, end, pos);
    const int idx = static_cast<int>(std::distance(snapshot.measureStarts.begin(), it)) - 1;
    return std::clamp(idx, 0, snapshot.measureCount - 1);
}

void TempoMapGraph::paint(QPainter* painter) {
    if (!model_) {
        return;
    }
    const QRectF plot = plotRect();
    if (plot.width() < 8.0 || plot.height() < 8.0) {
        return;
    }
    const TempoMapSnapshot& snapshot = model_->snapshot();
    if (snapshot.points.empty() || snapshot.totalLength <= 0.0) {
        return;
    }

    painter->setRenderHint(QPainter::Antialiasing, true);

    const AxisRange range = computeBpmRange(snapshot);
    const auto xOf = [&](double songPos) {
        return plot.left() + (songPos / snapshot.totalLength) * plot.width();
    };
    const auto yOf = [&](double bpm) {
        const double t = (bpm - range.minBpm) / (range.maxBpm - range.minBpm);
        return plot.bottom() - std::clamp(t, 0.0, 1.0) * plot.height();
    };

    QFont labelFont = painter->font();
    labelFont.setPixelSize(10);
    labelFont.setStyleHint(QFont::SansSerif);
    painter->setFont(labelFont);

    // Horizontal gridlines and BPM labels (min, mid, max).
    const double midBpm = 0.5 * (range.minBpm + range.maxBpm);
    for (const double tickBpm : {range.minBpm, midBpm, range.maxBpm}) {
        const double y = yOf(tickBpm);
        painter->setPen(QPen(gridColor_, 1.0));
        painter->drawLine(QPointF(plot.left(), y), QPointF(plot.right(), y));
        painter->setPen(textColor_);
        painter->drawText(QRectF(2.0, y - 7.0, kLeftMargin - 8.0, 14.0),
                          Qt::AlignRight | Qt::AlignVCenter,
                          QString::number(static_cast<int>(std::round(tickBpm))));
    }

    // Plot border baseline and measure axis labels.
    painter->setPen(QPen(borderColor_, 1.0));
    painter->drawLine(QPointF(plot.left(), plot.top()), QPointF(plot.left(), plot.bottom()));
    painter->drawLine(QPointF(plot.left(), plot.bottom()), QPointF(plot.right(), plot.bottom()));

    painter->setPen(textColor_);
    painter->drawText(QRectF(plot.left() - 8.0, plot.bottom() + 2.0, 24.0, 16.0), Qt::AlignCenter,
                      QStringLiteral("1"));
    if (snapshot.measureCount > 1) {
        painter->drawText(QRectF(plot.right() - 28.0, plot.bottom() + 2.0, 36.0, 16.0),
                          Qt::AlignRight | Qt::AlignVCenter,
                          QString::number(snapshot.measureCount));
        if (snapshot.measureCount >= 4 && plot.width() >= 180.0) {
            const int midMeasure = snapshot.measureCount / 2;
            const double midX = xOf(snapshot.measureStarts[static_cast<std::size_t>(midMeasure)]);
            painter->drawText(QRectF(midX - 16.0, plot.bottom() + 2.0, 32.0, 16.0), Qt::AlignCenter,
                              QString::number(midMeasure + 1));
        }
    }

    // Build tempo curve path and area fill path.
    QPainterPath curve;
    curve.moveTo(xOf(snapshot.points.front().position), yOf(snapshot.points.front().bpm));
    for (std::size_t i = 0; i < snapshot.points.size(); ++i) {
        const TempoMapPoint& cur = snapshot.points[i];
        const bool hasNext = i + 1 < snapshot.points.size();
        const double nextX = hasNext ? xOf(snapshot.points[i + 1].position) : plot.right();
        const double curY = yOf(cur.bpm);
        if (!hasNext || cur.transition == TempoTransition::Hold) {
            curve.lineTo(nextX, curY);
            if (hasNext) {
                curve.lineTo(nextX, yOf(snapshot.points[i + 1].bpm));
            }
        } else {
            curve.lineTo(nextX, yOf(snapshot.points[i + 1].bpm));
        }
    }

    QPainterPath fillPath = curve;
    fillPath.lineTo(plot.right(), plot.bottom());
    fillPath.lineTo(xOf(snapshot.points.front().position), plot.bottom());
    fillPath.closeSubpath();
    painter->fillPath(fillPath, areaColor_);

    painter->setPen(QPen(lineColor_, 2.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter->drawPath(curve);

    // Current playback / caret measure vertical indicator.
    if (snapshot.measureCount > 0 && !snapshot.measureStarts.empty()) {
        const int clamped = std::clamp(model_->currentMeasure(), 0, snapshot.measureCount - 1);
        const double cursorX = xOf(snapshot.measureStarts[static_cast<std::size_t>(clamped)]);
        painter->setPen(QPen(cursorColor_, 1.5));
        painter->drawLine(QPointF(cursorX, plot.top()), QPointF(cursorX, plot.bottom()));
        painter->setBrush(cursorColor_);
        painter->setPen(Qt::NoPen);
        painter->drawEllipse(QPointF(cursorX, plot.top()), 3.0, 3.0);
    }

    // Written tempo point markers.
    const int activeIdx = model_->activePointIndex();
    for (std::size_t i = 0; i < snapshot.points.size(); ++i) {
        const TempoMapPoint& point = snapshot.points[i];
        const QPointF center(xOf(point.position), yOf(point.bpm));
        const bool isActive = static_cast<int>(i) == activeIdx;
        if (isActive) {
            painter->setBrush(surfaceColor_);
            painter->setPen(QPen(activePointColor_, 2.2));
            painter->drawEllipse(center, 4.5, 4.5);
        } else {
            painter->setBrush(lineColor_);
            painter->setPen(QPen(surfaceColor_, 1.2));
            painter->drawEllipse(center, 3.2, 3.2);
        }
    }
}

} // namespace ghostnote::app
