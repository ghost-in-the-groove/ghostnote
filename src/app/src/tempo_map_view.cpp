// SPDX-License-Identifier: AGPL-3.0-or-later
#include "tempo_map_view.hpp"

#include <ghostnote/core/tempo.hpp>
#include <ghostnote/core/tempo_edit.hpp>

#include "score_common.hpp"
#include <QCoreApplication>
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

struct AxisRangeData {
    double minBpm = 100.0;
    double maxBpm = 140.0;
};

AxisRangeData computeBpmRange(const TempoMapSnapshot& snapshot) noexcept {
    const double span = std::max(0.0, snapshot.maxBpm - snapshot.minBpm);
    const double pad = std::max(25.0, span * 0.25);
    const double minBpm = std::max(0.0, std::floor((snapshot.minBpm - pad) / 10.0) * 10.0);
    double maxBpm = std::ceil((snapshot.maxBpm + pad) / 10.0) * 10.0;
    if (maxBpm - minBpm < 20.0) {
        maxBpm = minBpm + 20.0;
    }
    return AxisRangeData{.minBpm = minBpm, .maxBpm = maxBpm};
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
    case OffsetNumeratorRole:
        return static_cast<int>(point.offset.numerator());
    case OffsetDenominatorRole:
        return static_cast<int>(point.offset.denominator());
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
    case CanRemoveRole:
        return !point.first;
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
        {OffsetNumeratorRole, QByteArrayLiteral("offsetNumerator")},
        {OffsetDenominatorRole, QByteArrayLiteral("offsetDenominator")},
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
        {CanRemoveRole, QByteArrayLiteral("canRemove")},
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

namespace {

QVariantMap makeEditReply(bool ok, bool changed, bool occupied, const QString& status,
                          const QString& message) {
    return QVariantMap{
        {QStringLiteral("ok"), ok},
        {QStringLiteral("changed"), changed},
        {QStringLiteral("occupied"), occupied},
        {QStringLiteral("status"), status},
        {QStringLiteral("message"), message},
    };
}

QVariantMap replyFromTempoEditStatus(const core::TempoEditResult& result, int measureCount) {
    using Status = core::TempoEditStatus;
    switch (result.status) {
    case Status::Ok:
        return makeEditReply(true, true, false, QStringLiteral("ok"), {});
    case Status::NoChange:
        return makeEditReply(true, false, false, QStringLiteral("no-change"), {});
    case Status::PositionOccupied: {
        QVariantMap reply = makeEditReply(false, false, true, QStringLiteral("occupied"), {});
        if (result.existingAtTarget) {
            const core::TempoPointSummary& existing = *result.existingAtTarget;
            const int denom = denominatorOf(existing.tempo.beatUnit().value());
            const bool dotted = existing.tempo.beatUnit().dots() > 0;
            const QString pos =
                measurePositionLabel(static_cast<int>(existing.at.measure), existing.at.offset);
            const QString bpmText = formatTempoBpm(existing.tempo.bpm());
            const QString beatText = beatUnitLabel(denom, dotted);
            reply.insert(QStringLiteral("existingMeasure"),
                         static_cast<int>(existing.at.measure) + 1);
            reply.insert(QStringLiteral("existingPosition"), pos);
            reply.insert(QStringLiteral("existingBpmText"), bpmText);
            reply.insert(QStringLiteral("existingBeatLabel"), beatText);
            reply.insert(QStringLiteral("message"),
                         QCoreApplication::translate(
                             "ghostnote::app::TempoMap",
                             "Measure %1 already has a tempo point (%2 BPM, %3). Replace it or "
                             "choose another position.")
                             .arg(pos, bpmText, beatText));
        }
        return reply;
    }
    case Status::InvalidMeasure:
        return makeEditReply(false, false, false, QStringLiteral("invalid-measure"),
                             QCoreApplication::translate("ghostnote::app::TempoMap",
                                                         "Enter a measure number from 1 to %1.")
                                 .arg(std::max(1, measureCount)));
    case Status::InvalidOffset:
        return makeEditReply(
            false, false, false, QStringLiteral("invalid-offset"),
            QCoreApplication::translate("ghostnote::app::TempoMap",
                                        "Tempo position must fall within the chosen measure."));
    case Status::InvalidBpm:
        return makeEditReply(
            false, false, false, QStringLiteral("invalid-bpm"),
            QCoreApplication::translate("ghostnote::app::TempoMap",
                                        "Enter a tempo between %1 and %2 BPM.")
                .arg(formatTempoBpm(core::Tempo::kMinBpm), formatTempoBpm(core::Tempo::kMaxBpm)));
    case Status::InvalidBeatUnit:
        return makeEditReply(
            false, false, false, QStringLiteral("invalid-beat-unit"),
            QCoreApplication::translate("ghostnote::app::TempoMap", "Choose a valid beat unit."));
    case Status::CannotRemoveInitial:
        return makeEditReply(
            false, false, false, QStringLiteral("cannot-remove-initial"),
            QCoreApplication::translate(
                "ghostnote::app::TempoMap",
                "Preserve the initial tempo on measure 1 instead of removing it."));
    case Status::CannotMoveInitial:
        return makeEditReply(false, false, false, QStringLiteral("cannot-move-initial"),
                             QCoreApplication::translate(
                                 "ghostnote::app::TempoMap",
                                 "The initial tempo on measure 1 stays at the start of the song."));
    case Status::PointNotFound:
        return makeEditReply(false, false, false, QStringLiteral("point-not-found"),
                             QCoreApplication::translate("ghostnote::app::TempoMap",
                                                         "That tempo point no longer exists."));
    }
    return makeEditReply(false, false, false, QStringLiteral("edit-failed"), {});
}

} // namespace

double TempoMapModel::minBpm() const noexcept {
    return core::Tempo::kMinBpm;
}

double TempoMapModel::maxBpm() const noexcept {
    return core::Tempo::kMaxBpm;
}

QVariantList TempoMapModel::beatUnitOptions() const {
    QVariantList options;
    const auto& defs = standardTempoBeatUnits();
    options.reserve(static_cast<int>(defs.size()));
    for (const TempoBeatUnitOption& opt : defs) {
        const QString symbol = beatUnitSymbol(opt.denominator, opt.dotted);
        const QString label = beatUnitLabel(opt.denominator, opt.dotted);
        options.append(QVariantMap{
            {QStringLiteral("denominator"), opt.denominator},
            {QStringLiteral("dotted"), opt.dotted},
            {QStringLiteral("symbol"), symbol},
            {QStringLiteral("label"), label},
        });
    }
    return options;
}

int TempoMapModel::beatUnitOptionIndex(int denominator, bool dotted) const {
    const auto& defs = standardTempoBeatUnits();
    for (std::size_t i = 0; i < defs.size(); ++i) {
        if (defs[i].denominator == denominator && defs[i].dotted == dotted) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

TempoMapSnapshot TempoMapModel::currentOrLiveSnapshot() const {
    if (active_ && !dirty_) {
        return snapshot_;
    }
    if (document_) {
        if (const core::Song* song = document_->editedSong()) {
            return buildTempoMapSnapshot(*song);
        }
    }
    return {};
}

int TempoMapModel::defaultNewMeasureNumber() const {
    const TempoMapSnapshot snap = currentOrLiveSnapshot();
    if (snap.measureCount <= 0) {
        return 1;
    }
    const auto occupiedAtStart = [&](int zeroBasedMeasure) {
        for (const TempoMapPoint& pt : snap.points) {
            if (pt.measure == zeroBasedMeasure && pt.offset == core::Fraction{}) {
                return true;
            }
        }
        return false;
    };
    const int clampedCurrent = std::clamp(currentMeasure_, 0, snap.measureCount - 1);
    if (!occupiedAtStart(clampedCurrent)) {
        return clampedCurrent + 1;
    }
    for (int m = 1; m < snap.measureCount; ++m) {
        if (!occupiedAtStart(m)) {
            return m + 1;
        }
    }
    return clampedCurrent + 1;
}

QVariantMap TempoMapModel::addPoint(const QString& measureText, const QString& bpmText,
                                    int beatDenominator, bool dotted, bool gradual,
                                    bool replaceExisting) {
    if (!document_ || !document_->editedSong()) {
        return makeEditReply(
            false, false, false, QStringLiteral("no-document"),
            QCoreApplication::translate("ghostnote::app::TempoMap", "No score is open to edit."));
    }
    const core::Song& song = *document_->editedSong();
    const int totalMeasures = static_cast<int>(song.measureCount());

    const std::optional<int> oneBasedMeasure = parseMeasureNumberInput(measureText);
    if (!oneBasedMeasure || *oneBasedMeasure > totalMeasures) {
        return makeEditReply(false, false, false, QStringLiteral("invalid-measure"),
                             QCoreApplication::translate("ghostnote::app::TempoMap",
                                                         "Enter a measure number from 1 to %1.")
                                 .arg(std::max(1, totalMeasures)));
    }
    const std::optional<double> bpm = parseTempoBpmInput(bpmText);
    if (!bpm) {
        return makeEditReply(
            false, false, false, QStringLiteral("invalid-bpm"),
            QCoreApplication::translate("ghostnote::app::TempoMap",
                                        "Enter a tempo between %1 and %2 BPM.")
                .arg(formatTempoBpm(core::Tempo::kMinBpm), formatTempoBpm(core::Tempo::kMaxBpm)));
    }
    const std::optional<core::Duration> beatUnit =
        core::tempoBeatUnitFromDenominator(beatDenominator, dotted);
    if (!beatUnit) {
        return makeEditReply(
            false, false, false, QStringLiteral("invalid-beat-unit"),
            QCoreApplication::translate("ghostnote::app::TempoMap", "Choose a valid beat unit."));
    }

    const core::TempoPointSpec spec{
        .at = {.measure = static_cast<std::size_t>(*oneBasedMeasure - 1), .offset = {}},
        .bpm = *bpm,
        .beatUnit = *beatUnit,
        .gradual = gradual,
    };
    core::TempoEditResult result = core::planAddTempoPoint(song, spec, replaceExisting);
    QVariantMap reply = replyFromTempoEditStatus(result, totalMeasures);
    if (result.status == core::TempoEditStatus::Ok && result.command) {
        if (!document_->executeEdit(std::move(result.command))) {
            return makeEditReply(false, false, false, QStringLiteral("edit-failed"),
                                 QCoreApplication::translate("ghostnote::app::TempoMap",
                                                             "Could not apply the tempo edit."));
        }
    }
    return reply;
}

QVariantMap TempoMapModel::updatePoint(int row, const QString& measureText, const QString& bpmText,
                                       int beatDenominator, bool dotted, bool gradual,
                                       bool replaceExisting) {
    if (!document_ || !document_->editedSong()) {
        return makeEditReply(
            false, false, false, QStringLiteral("no-document"),
            QCoreApplication::translate("ghostnote::app::TempoMap", "No score is open to edit."));
    }
    const TempoMapSnapshot snap = currentOrLiveSnapshot();
    if (row < 0 || static_cast<std::size_t>(row) >= snap.points.size()) {
        return makeEditReply(false, false, false, QStringLiteral("point-not-found"),
                             QCoreApplication::translate("ghostnote::app::TempoMap",
                                                         "That tempo point no longer exists."));
    }
    const core::Song& song = *document_->editedSong();
    const int totalMeasures = static_cast<int>(song.measureCount());
    const TempoMapPoint& existing = snap.points[static_cast<std::size_t>(row)];

    const std::optional<int> oneBasedMeasure = parseMeasureNumberInput(measureText);
    if (!oneBasedMeasure || *oneBasedMeasure > totalMeasures) {
        return makeEditReply(false, false, false, QStringLiteral("invalid-measure"),
                             QCoreApplication::translate("ghostnote::app::TempoMap",
                                                         "Enter a measure number from 1 to %1.")
                                 .arg(std::max(1, totalMeasures)));
    }
    const std::optional<double> bpm = parseTempoBpmInput(bpmText);
    if (!bpm) {
        return makeEditReply(
            false, false, false, QStringLiteral("invalid-bpm"),
            QCoreApplication::translate("ghostnote::app::TempoMap",
                                        "Enter a tempo between %1 and %2 BPM.")
                .arg(formatTempoBpm(core::Tempo::kMinBpm), formatTempoBpm(core::Tempo::kMaxBpm)));
    }
    const std::optional<core::Duration> beatUnit =
        core::tempoBeatUnitFromDenominator(beatDenominator, dotted);
    if (!beatUnit) {
        return makeEditReply(
            false, false, false, QStringLiteral("invalid-beat-unit"),
            QCoreApplication::translate("ghostnote::app::TempoMap", "Choose a valid beat unit."));
    }

    const std::size_t targetMeasure = static_cast<std::size_t>(*oneBasedMeasure - 1);
    const core::TempoPointKey originalKey{
        .measure = static_cast<std::size_t>(existing.measure),
        .offset = existing.offset,
    };
    const core::Fraction targetOffset =
        targetMeasure == originalKey.measure ? originalKey.offset : core::Fraction{};
    const core::TempoPointSpec updatedSpec{
        .at = {.measure = targetMeasure, .offset = targetOffset},
        .bpm = *bpm,
        .beatUnit = *beatUnit,
        .gradual = gradual,
    };

    core::TempoEditResult result =
        core::planEditTempoPoint(song, originalKey, updatedSpec, replaceExisting);
    QVariantMap reply = replyFromTempoEditStatus(result, totalMeasures);
    if (result.status == core::TempoEditStatus::Ok && result.command) {
        if (!document_->executeEdit(std::move(result.command))) {
            return makeEditReply(false, false, false, QStringLiteral("edit-failed"),
                                 QCoreApplication::translate("ghostnote::app::TempoMap",
                                                             "Could not apply the tempo edit."));
        }
    }
    return reply;
}

QVariantMap TempoMapModel::addPointAt(int measureIndex, double bpm, bool gradual) {
    if (!document_ || !document_->editedSong()) {
        return makeEditReply(
            false, false, false, QStringLiteral("no-document"),
            QCoreApplication::translate("ghostnote::app::TempoMap", "No score is open to edit."));
    }
    const TempoMapSnapshot snap = currentOrLiveSnapshot();
    const int clampedMeasure =
        snap.measureCount > 0 ? std::clamp(measureIndex, 0, snap.measureCount - 1) : measureIndex;
    const TempoMapPoint* reference = tempoPointAtMeasure(snap, clampedMeasure);
    const int beatDenominator = reference ? reference->beatDenominator : 4;
    const bool dotted = reference ? reference->dotted : false;
    const double clampedBpm = std::clamp(bpm, core::Tempo::kMinBpm, core::Tempo::kMaxBpm);
    return addPoint(QString::number(clampedMeasure + 1), formatTempoBpm(clampedBpm),
                    beatDenominator, dotted, gradual, false);
}

QVariantMap TempoMapModel::movePoint(int row, int measureIndex, double bpm) {
    if (!document_ || !document_->editedSong()) {
        return makeEditReply(
            false, false, false, QStringLiteral("no-document"),
            QCoreApplication::translate("ghostnote::app::TempoMap", "No score is open to edit."));
    }
    const TempoMapSnapshot snap = currentOrLiveSnapshot();
    if (row < 0 || static_cast<std::size_t>(row) >= snap.points.size()) {
        return makeEditReply(false, false, false, QStringLiteral("point-not-found"),
                             QCoreApplication::translate("ghostnote::app::TempoMap",
                                                         "That tempo point no longer exists."));
    }
    const TempoMapPoint& existing = snap.points[static_cast<std::size_t>(row)];
    const int targetMeasure =
        row == 0 ? 0
                 : (snap.measureCount > 0 ? std::clamp(measureIndex, 0, snap.measureCount - 1)
                                          : measureIndex);
    const double clampedBpm = std::clamp(bpm, core::Tempo::kMinBpm, core::Tempo::kMaxBpm);
    return updatePoint(row, QString::number(targetMeasure + 1), formatTempoBpm(clampedBpm),
                       existing.beatDenominator, existing.dotted, existing.gradual, false);
}

QVariantMap TempoMapModel::setPointGradual(int row, bool gradual) {
    if (!document_ || !document_->editedSong()) {
        return makeEditReply(
            false, false, false, QStringLiteral("no-document"),
            QCoreApplication::translate("ghostnote::app::TempoMap", "No score is open to edit."));
    }
    const TempoMapSnapshot snap = currentOrLiveSnapshot();
    if (row < 0 || static_cast<std::size_t>(row) >= snap.points.size()) {
        return makeEditReply(false, false, false, QStringLiteral("point-not-found"),
                             QCoreApplication::translate("ghostnote::app::TempoMap",
                                                         "That tempo point no longer exists."));
    }
    const TempoMapPoint& existing = snap.points[static_cast<std::size_t>(row)];
    return updatePoint(row, QString::number(existing.measure + 1), formatTempoBpm(existing.bpm),
                       existing.beatDenominator, existing.dotted, gradual, false);
}

bool TempoMapModel::isFinalPoint(int row) const noexcept {
    return row >= 0 && static_cast<std::size_t>(row) + 1 == snapshot_.points.size();
}

QString TempoMapModel::previewTransitionLabel(int row, int measureNumber, double bpm,
                                              int beatDenominator, bool dotted,
                                              bool gradual) const {
    if (!gradual) {
        return transitionLabel(TempoTransition::Hold);
    }
    const std::optional<core::Duration> beatUnit =
        core::tempoBeatUnitFromDenominator(beatDenominator, dotted);
    if (!beatUnit || !std::isfinite(bpm) || !core::Tempo::inRange(bpm)) {
        return transitionLabel(TempoTransition::Hold);
    }
    const TempoMapSnapshot snap = currentOrLiveSnapshot();
    const double candidateSpeed = core::Tempo(bpm, *beatUnit).wholesPerSecond();
    const double targetPos = (measureNumber >= 1 && static_cast<std::size_t>(measureNumber - 1) <
                                                        snap.measureStarts.size())
                                 ? snap.measureStarts[static_cast<std::size_t>(measureNumber - 1)]
                                 : -1.0;

    const TempoMapPoint* nextPoint = nullptr;
    if (row >= 0 && static_cast<std::size_t>(row) + 1 < snap.points.size()) {
        nextPoint = &snap.points[static_cast<std::size_t>(row) + 1];
    } else if (row < 0 && targetPos >= 0.0) {
        for (const TempoMapPoint& pt : snap.points) {
            if (pt.position > targetPos) {
                nextPoint = &pt;
                break;
            }
        }
    }
    if (nextPoint == nullptr) {
        return transitionLabel(TempoTransition::Hold);
    }
    return transitionLabel(
        classifyTempoTransition(true, candidateSpeed, nextPoint->wholesPerSecond));
}

QVariantMap TempoMapModel::removePoint(int row) {
    if (!document_ || !document_->editedSong()) {
        return makeEditReply(
            false, false, false, QStringLiteral("no-document"),
            QCoreApplication::translate("ghostnote::app::TempoMap", "No score is open to edit."));
    }
    const TempoMapSnapshot snap = currentOrLiveSnapshot();
    if (row < 0 || static_cast<std::size_t>(row) >= snap.points.size()) {
        return makeEditReply(false, false, false, QStringLiteral("point-not-found"),
                             QCoreApplication::translate("ghostnote::app::TempoMap",
                                                         "That tempo point no longer exists."));
    }
    const core::Song& song = *document_->editedSong();
    const int totalMeasures = static_cast<int>(song.measureCount());
    const TempoMapPoint& target = snap.points[static_cast<std::size_t>(row)];
    const core::TempoPointKey key{
        .measure = static_cast<std::size_t>(target.measure),
        .offset = target.offset,
    };

    core::TempoEditResult result = core::planRemoveTempoPoint(song, key);
    QVariantMap reply = replyFromTempoEditStatus(result, totalMeasures);
    if (result.status == core::TempoEditStatus::Ok && result.command) {
        if (!document_->executeEdit(std::move(result.command))) {
            return makeEditReply(false, false, false, QStringLiteral("edit-failed"),
                                 QCoreApplication::translate("ghostnote::app::TempoMap",
                                                             "Could not remove the tempo point."));
        }
    }
    return reply;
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
        connect(model_, &TempoMapModel::mapChanged, this, &TempoMapGraph::handleModelReset);
        connect(model_, &TempoMapModel::currentMeasureChanged, this, [this] { update(); });
    }
    handleModelReset();
    emit modelChanged();
}

void TempoMapGraph::handleModelReset() {
    if (preview_.active) {
        preview_ = {};
        dragBounds_ = {};
        emit previewChanged();
    }
    update();
}

void TempoMapGraph::setSelectedRow(int row) {
    if (row == selectedRow_) {
        return;
    }
    selectedRow_ = row;
    emit selectedRowChanged();
    update();
}

QString TempoMapGraph::previewTransition() const {
    if (!preview_.active || !model_) {
        return {};
    }
    const TempoMapSnapshot effective = applyTempoDragPreview(model_->snapshot(), preview_);
    if (preview_.pointIndex < 0 ||
        static_cast<std::size_t>(preview_.pointIndex) >= effective.points.size()) {
        return {};
    }
    return transitionKey(
        effective.points[static_cast<std::size_t>(preview_.pointIndex)].transition);
}

QString TempoMapGraph::previewLabel() const {
    if (!preview_.active || !model_) {
        return {};
    }
    const TempoMapSnapshot effective = applyTempoDragPreview(model_->snapshot(), preview_);
    if (preview_.pointIndex < 0 ||
        static_cast<std::size_t>(preview_.pointIndex) >= effective.points.size()) {
        return {};
    }
    const TempoMapPoint& pt = effective.points[static_cast<std::size_t>(preview_.pointIndex)];
    const QString pos = measurePositionLabel(pt.measure, pt.offset);
    const QString bpmText = formatTempoBpm(pt.bpm);
    const QString dir = transitionLabel(pt.transition);
    return QCoreApplication::translate("ghostnote::app::TempoMap", "Measure %1: %2 BPM (%3)")
        .arg(pos, bpmText, dir);
}

QRectF TempoMapGraph::plotRect() const {
    const double w = std::max(0.0, width() - kLeftMargin - kRightMargin);
    const double h = std::max(0.0, height() - kTopMargin - kBottomMargin);
    return QRectF(kLeftMargin, kTopMargin, w, h);
}

TempoMapGraph::AxisRange
TempoMapGraph::currentAxisRange(const TempoMapSnapshot& snapshot) const noexcept {
    if (preview_.active) {
        return dragRange_;
    }
    const AxisRangeData range = computeBpmRange(snapshot);
    return AxisRange{.minBpm = range.minBpm, .maxBpm = range.maxBpm};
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

double TempoMapGraph::bpmAtY(double y) const {
    if (!model_) {
        return 120.0;
    }
    const QRectF plot = plotRect();
    if (plot.height() <= 0.0) {
        return 120.0;
    }
    const AxisRange range = currentAxisRange(model_->snapshot());
    const double t = (plot.bottom() - y) / plot.height();
    const double rawBpm = range.minBpm + t * (range.maxBpm - range.minBpm);
    return std::clamp(std::round(rawBpm), core::Tempo::kMinBpm, core::Tempo::kMaxBpm);
}

QPointF TempoMapGraph::pointPosition(int row) const {
    if (!model_) {
        return QPointF(-1.0, -1.0);
    }
    const TempoMapSnapshot effective =
        preview_.active ? applyTempoDragPreview(model_->snapshot(), preview_) : model_->snapshot();
    if (row < 0 || static_cast<std::size_t>(row) >= effective.points.size() ||
        effective.totalLength <= 0.0) {
        return QPointF(-1.0, -1.0);
    }
    const QRectF plot = plotRect();
    if (plot.width() <= 0.0 || plot.height() <= 0.0) {
        return QPointF(-1.0, -1.0);
    }
    const AxisRange range = currentAxisRange(effective);
    const TempoMapPoint& pt = effective.points[static_cast<std::size_t>(row)];
    const double x = plot.left() + (pt.position / effective.totalLength) * plot.width();
    const double t = (pt.bpm - range.minBpm) / (range.maxBpm - range.minBpm);
    const double y = plot.bottom() - std::clamp(t, 0.0, 1.0) * plot.height();
    return QPointF(x, y);
}

int TempoMapGraph::pointIndexAt(double x, double y, double radius) const {
    if (!model_) {
        return -1;
    }
    const TempoMapSnapshot effective =
        preview_.active ? applyTempoDragPreview(model_->snapshot(), preview_) : model_->snapshot();
    if (effective.points.empty() || effective.totalLength <= 0.0) {
        return -1;
    }
    const double maxDistSq = radius * radius;
    double bestDistSq = maxDistSq;
    int bestIndex = -1;
    for (std::size_t i = 0; i < effective.points.size(); ++i) {
        const QPointF center = pointPosition(static_cast<int>(i));
        if (center.x() < 0.0) {
            continue;
        }
        const double dx = x - center.x();
        const double dy = y - center.y();
        const double distSq = dx * dx + dy * dy;
        if (distSq <= bestDistSq) {
            bestDistSq = distSq;
            bestIndex = static_cast<int>(i);
        }
    }
    return bestIndex;
}

bool TempoMapGraph::beginDrag(int row) {
    if (!model_) {
        return false;
    }
    const TempoMapSnapshot& snapshot = model_->snapshot();
    if (row < 0 || static_cast<std::size_t>(row) >= snapshot.points.size() ||
        snapshot.measureCount <= 0) {
        return false;
    }
    const AxisRangeData computed = computeBpmRange(snapshot);
    dragRange_ = AxisRange{.minBpm = computed.minBpm, .maxBpm = computed.maxBpm};
    dragBounds_ = tempoPointDragBounds(snapshot, row);
    const TempoMapPoint& pt = snapshot.points[static_cast<std::size_t>(row)];
    preview_ = TempoDragPreview{
        .active = true,
        .pointIndex = row,
        .measure = pt.measure,
        .offset = pt.offset,
        .bpm = pt.bpm,
    };
    emit previewChanged();
    update();
    return true;
}

void TempoMapGraph::updateDrag(double x, double y) {
    if (!preview_.active || !model_) {
        return;
    }
    const TempoMapSnapshot& snapshot = model_->snapshot();
    if (preview_.pointIndex < 0 ||
        static_cast<std::size_t>(preview_.pointIndex) >= snapshot.points.size()) {
        return;
    }
    const int rawMeasure = measureAtX(x);
    if (rawMeasure < 0) {
        return;
    }
    const int clampedMeasure =
        std::clamp(rawMeasure, dragBounds_.minMeasure, dragBounds_.maxMeasure);
    const double nextBpm = bpmAtY(y);
    const TempoMapPoint& orig = snapshot.points[static_cast<std::size_t>(preview_.pointIndex)];
    const core::Fraction nextOffset =
        (clampedMeasure == orig.measure) ? orig.offset : core::Fraction{};

    if (clampedMeasure == preview_.measure && nextOffset == preview_.offset &&
        std::abs(nextBpm - preview_.bpm) < 1e-6) {
        return;
    }
    preview_.measure = clampedMeasure;
    preview_.offset = nextOffset;
    preview_.bpm = nextBpm;
    emit previewChanged();
    update();
}

QVariantMap TempoMapGraph::commitDrag() {
    if (!preview_.active || !model_) {
        return QVariantMap{{QStringLiteral("ok"), false}};
    }
    const int row = preview_.pointIndex;
    const int targetMeasure = preview_.measure;
    const double targetBpm = preview_.bpm;
    preview_ = {};
    dragBounds_ = {};
    emit previewChanged();
    update();
    return model_->movePoint(row, targetMeasure, targetBpm);
}

void TempoMapGraph::cancelDrag() {
    if (!preview_.active) {
        return;
    }
    preview_ = {};
    dragBounds_ = {};
    emit previewChanged();
    update();
}

QVariantMap TempoMapGraph::addPointAtPosition(double x, double y) {
    if (!model_) {
        return QVariantMap{{QStringLiteral("ok"), false}};
    }
    const int measure = measureAtX(x);
    if (measure < 0) {
        return QVariantMap{{QStringLiteral("ok"), false}};
    }
    const double bpm = bpmAtY(y);
    return model_->addPointAt(measure, bpm, false);
}

void TempoMapGraph::paint(QPainter* painter) {
    if (!model_) {
        return;
    }
    const QRectF plot = plotRect();
    if (plot.width() < 8.0 || plot.height() < 8.0) {
        return;
    }
    const TempoMapSnapshot& baseSnapshot = model_->snapshot();
    if (baseSnapshot.points.empty() || baseSnapshot.totalLength <= 0.0) {
        return;
    }
    const TempoMapSnapshot snapshot =
        preview_.active ? applyTempoDragPreview(baseSnapshot, preview_) : baseSnapshot;
    const AxisRange range = currentAxisRange(snapshot);
    const std::vector<TempoCurveSegment> segments = buildTempoCurveSegments(baseSnapshot, preview_);

    painter->setRenderHint(QPainter::Antialiasing, true);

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

    // Build tempo curve path and area fill path from computed segments.
    QPainterPath curve;
    if (!segments.empty()) {
        curve.moveTo(xOf(segments.front().startPosition), yOf(segments.front().startBpm));
        for (std::size_t i = 0; i < segments.size(); ++i) {
            const TempoCurveSegment& seg = segments[i];
            const double endX = xOf(seg.endPosition);
            if (seg.gradual) {
                curve.lineTo(endX, yOf(seg.endBpm));
            } else {
                curve.lineTo(endX, yOf(seg.startBpm));
                if (i + 1 < segments.size()) {
                    curve.lineTo(endX, yOf(segments[i + 1].startBpm));
                }
            }
        }
    }

    QPainterPath fillPath = curve;
    fillPath.lineTo(plot.right(), plot.bottom());
    fillPath.lineTo(xOf(snapshot.points.front().position), plot.bottom());
    fillPath.closeSubpath();
    painter->fillPath(fillPath, areaColor_);

    painter->setPen(QPen(lineColor_, 2.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter->drawPath(curve);

    // Draw "accel." / "rit." direction labels centered along wide-enough gradual ramps.
    QFont rampFont = labelFont;
    rampFont.setItalic(true);
    painter->setFont(rampFont);
    painter->setPen(lineColor_);
    for (const TempoCurveSegment& seg : segments) {
        if (!seg.gradual || seg.transition == TempoTransition::Hold) {
            continue;
        }
        const double startX = xOf(seg.startPosition);
        const double endX = xOf(seg.endPosition);
        if (endX - startX < 28.0) {
            continue;
        }
        const QString text = transitionShortLabel(seg.transition);
        if (text.isEmpty()) {
            continue;
        }
        const double midX = 0.5 * (startX + endX);
        const double midY = 0.5 * (yOf(seg.startBpm) + yOf(seg.endBpm));
        const double labelY = std::clamp(midY - 16.0, plot.top(), plot.bottom() - 14.0);
        const double labelX = std::clamp(midX - 24.0, plot.left(), plot.right() - 48.0);
        painter->drawText(QRectF(labelX, labelY, 48.0, 14.0), Qt::AlignCenter, text);
    }
    painter->setFont(labelFont);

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
        const int rowIdx = static_cast<int>(i);
        const bool isDragged = preview_.active && preview_.pointIndex == rowIdx;
        const bool isSelected = selectedRow_ == rowIdx;
        const bool isActive = activeIdx == rowIdx;
        if (isDragged || isSelected) {
            painter->setBrush(activePointColor_);
            painter->setPen(QPen(surfaceColor_, 2.0));
            painter->drawEllipse(center, isDragged ? 5.5 : 4.8, isDragged ? 5.5 : 4.8);
        } else if (isActive) {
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
