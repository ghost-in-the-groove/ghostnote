// SPDX-License-Identifier: AGPL-3.0-or-later
#include "tempo_map_view.hpp"

#include <ghostnote/audio/sequence.hpp>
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
constexpr double kTopMargin = 27.0;
constexpr double kBottomMargin = 30.0;

double curveBpm(const TempoMapSnapshot& snap, std::size_t index, double position) {
    const auto& p = snap.points[index];
    if (!p.gradual || index + 1 >= snap.points.size()) {
        return p.bpm;
    }
    const auto& q = snap.points[index + 1];
    return std::lerp(p.bpm, p.bpm * q.wholesPerSecond / p.wholesPerSecond,
                     std::clamp((position - p.position) / (q.position - p.position), 0., 1.));
}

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

double TempoClock::writtenBpm(ScoreDocument* document, double seconds) {
    const auto seq = document ? document->sequence() : nullptr;
    const auto song = document ? document->sequenceSong() : nullptr;
    if (!seq || !song || seq->measures().empty()) {
        song_.reset();
        map_.reset();
        return document ? document->tempo() : 0.;
    }
    const auto played = std::min(seq->playedMeasureAt(seconds), seq->measures().size() - 1);
    const auto& m = seq->measures()[played];
    if (m.measure >= song->measureCount() || m.end <= m.start) {
        return document->tempo();
    }
    const auto& header = song->measureHeader(m.measure);
    // Changing practice speed replaces the sequence, but keeps the written map.
    const bool changed = song_.lock() != song;
    if (changed) {
        song_ = song;
        map_.emplace(*song);
    }
    const double duration =
        map_->secondsInto(m.measure, header.timeSignature.measureLength().toDouble());
    const double local = duration * std::clamp((seconds - m.start) / (m.end - m.start), 0., 1.);
    const auto offset = map_->wholesInto(m.measure, local);
    if (changed || measure_ != m.measure || !header.tempoChanges.empty()) {
        measure_ = m.measure;
        const auto first =
            std::ranges::upper_bound(header.tempoChanges, offset, {},
                                     [](const auto& change) { return change.offset.toDouble(); });
        const auto tempo =
            first == header.tempoChanges.begin() ? song->tempoAt(m.measure) : (first - 1)->tempo;
        denominator_ = denominatorOf(tempo.beatUnit().value());
        dotted_ = tempo.beatUnit().dots() > 0;
        beatLength_ = tempo.beatUnit().length().toDouble();
    }
    const auto segments = map_->segments(m.measure);
    if (segments.empty()) {
        return document->tempo();
    }
    const auto next =
        std::ranges::upper_bound(segments, offset, {}, &core::TempoMap::Segment::offset);
    const auto& active = next == segments.begin() ? segments.front() : *(next - 1);
    return 60. * (active.speed + active.slope * (offset - active.offset)) * active.stretch /
           beatLength_;
}

QString TempoClock::beatSymbol() const {
    return beatUnitSymbol(denominator_, dotted_);
}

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
    return addPoint(QString::number(clampedMeasure + 1), QString::number(clampedBpm, 'g', 15),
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
    return updatePoint(row, QString::number(targetMeasure + 1),
                       QString::number(clampedBpm, 'g', 15), existing.beatDenominator,
                       existing.dotted, existing.gradual, false);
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
    if (miniature_) {
        return boundingRect().adjusted(0, 2, 0, -2);
    }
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
    const double pos =
        (viewStart_ + viewSpan_ * (clampedX - plot.left()) / plot.width()) * snapshot.totalLength;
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
    const auto& effective = model_->snapshot();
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
    const bool dragged = preview_.active && row == preview_.pointIndex;
    const auto position =
        dragged ? effective.measureStarts[static_cast<std::size_t>(preview_.measure)] +
                      preview_.offset.toDouble()
                : pt.position;
    const double x =
        plot.left() + (position / effective.totalLength - viewStart_) / viewSpan_ * plot.width();
    const double t =
        ((dragged ? preview_.bpm : pt.bpm) - range.minBpm) / (range.maxBpm - range.minBpm);
    const double y = plot.bottom() - std::clamp(t, 0.0, 1.0) * plot.height();
    return QPointF(x, y);
}

int TempoMapGraph::pointIndexAt(double x, double y, double radius) const {
    if (!model_) {
        return -1;
    }
    const auto& effective = model_->snapshot();
    if (effective.points.empty() || effective.totalLength <= 0.0) {
        return -1;
    }
    const auto plot = plotRect();
    if (plot.width() <= 0 || x < plot.left() - radius || x > plot.right() + radius) {
        return -1;
    }
    const auto position = [&](double px) {
        return effective.totalLength * (viewStart_ + (px - plot.left()) * viewSpan_ / plot.width());
    };
    const auto end = position(x + radius);
    const auto& points = effective.points;
    auto it = std::ranges::lower_bound(points, position(x - radius), {}, &TempoMapPoint::position);
    double bestDistSq = radius * radius;
    int bestIndex = -1;
    for (; it != points.end() && it->position <= end; ++it) {
        const auto row = static_cast<int>(it - points.begin());
        const auto centre = pointPosition(row);
        if (centre.x() < plot.left() || centre.x() > plot.right()) {
            continue;
        }
        const auto delta = centre - QPointF(x, y);
        const auto distance = QPointF::dotProduct(delta, delta);
        if (distance <= bestDistSq) {
            bestDistSq = distance;
            bestIndex = row;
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
    const auto guide = guideAt(x, y);
    if (guide.isEmpty()) {
        return QVariantMap{{QStringLiteral("ok"), false}};
    }
    return model_->addPointAt(guide.value("measure").toInt(), guide.value("bpm").toDouble(),
                              guide.value("gradual").toBool());
}

// Hit-testing and painting use the same visible measure numbers. The
// unlabelled parts of the ruler and a continuous scrub seek by fraction.
std::vector<TempoMapGraph::RulerMark> TempoMapGraph::rulerMarks() const {
    const auto& snap = model_->snapshot();
    const auto plot = plotRect();
    int stride = 1;
    while (stride * plot.width() < 46 * viewSpan_ * snap.measureCount) {
        stride *= 2;
    }
    std::vector<RulerMark> marks;
    const int first = measureAtX(plot.left());
    const int last = measureAtX(plot.right());
    for (int i = first - first % stride; i <= last; i += stride) {
        const auto position = snap.measureStarts[static_cast<std::size_t>(i)];
        const auto x =
            plot.left() + (position / snap.totalLength - viewStart_) / viewSpan_ * plot.width();
        if (x >= plot.left() && x <= plot.right() && (marks.empty() || x - marks.back().x >= 34)) {
            marks.push_back({i, x});
        }
    }
    if (viewStart_ + viewSpan_ >= 1 &&
        (marks.empty() ||
         (marks.back().measure != snap.measureCount - 1 && marks.back().x < plot.right() - 42))) {
        marks.push_back({snap.measureCount - 1, plot.right() - 8});
    }
    return marks;
}

double TempoMapGraph::secondsAtX(double x, bool snapToLabel) const {
    const int m = measureAtX(x);
    if (m < 0 || !model_->document()) {
        return -1;
    }
    const auto seq = model_->document()->sequence();
    if (!seq) {
        return -1;
    }
    if (snapToLabel) {
        for (const auto& mark : rulerMarks()) {
            if (std::abs(x - mark.x) <= 11) {
                return seq->secondsAt(static_cast<std::size_t>(mark.measure), 0.).value_or(-1.);
            }
        }
    }
    const auto& snap = model_->snapshot();
    const auto plot = plotRect();
    const auto i = static_cast<std::size_t>(m);
    const auto at = snap.totalLength * (viewStart_ + viewSpan_ * (x - plot.left()) / plot.width());
    const auto fraction =
        (at - snap.measureStarts[i]) / (snap.measureStarts[i + 1] - snap.measureStarts[i]);
    return seq->secondsAt(i, std::clamp(fraction, 0., 1.)).value_or(-1.);
}

double TempoMapGraph::cursorX(double seconds) const {
    if (!model_ || !model_->document()) {
        return -1;
    }
    const auto seq = model_->document()->sequence();
    if (!seq) {
        return -1;
    }
    const auto played = seq->playedMeasureAt(seconds);
    if (played >= seq->measures().size()) {
        return -1;
    }
    const auto& m = seq->measures()[played];
    const auto& snap = model_->snapshot();
    if (m.measure + 1 >= snap.measureStarts.size() || snap.totalLength <= 0 || m.end <= m.start) {
        return -1;
    }
    const auto position =
        std::lerp(snap.measureStarts[m.measure], snap.measureStarts[m.measure + 1],
                  seq->shareAt(played, seconds));
    return plotRect().left() +
           (position / snap.totalLength - viewStart_) / viewSpan_ * plotRect().width();
}

QVariantMap TempoMapGraph::measureGuide(int measure) const {
    if (!model_ || measure < 0 || measure >= model_->measureCount()) {
        return {};
    }
    const auto& snap = model_->snapshot();
    const auto row = activeTempoPointIndex(snap, measure);
    if (row < 0 || snap.totalLength <= 0.) {
        return {};
    }
    const auto index = static_cast<std::size_t>(row);
    const auto& point = snap.points[index];
    const auto position = snap.measureStarts[static_cast<std::size_t>(measure)];
    return {{"position", position / snap.totalLength},
            {"bpm", curveBpm(snap, index, position)},
            {"gradual", point.gradual},
            {"occupied", point.measure == measure && point.offset == core::Fraction{}}};
}

QVariantMap TempoMapGraph::guideAt(double x, double y) const {
    int m = measureAtX(x);
    if (m < 0) {
        return {};
    }
    const auto& snap = model_->snapshot();
    const auto plot = plotRect();
    const auto xOf = [&](int i) {
        return plot.left() +
               (snap.measureStarts[static_cast<std::size_t>(i)] / snap.totalLength - viewStart_) /
                   viewSpan_ * plot.width();
    };
    if (m + 1 < snap.measureCount && xOf(m + 1) < plot.right() &&
        (xOf(m) < plot.left() || x > (xOf(m) + xOf(m + 1)) / 2)) {
        ++m;
    }
    const auto i = activeTempoPointIndex(snap, m);
    if (i < 0) {
        return {};
    }
    const auto& p = snap.points[static_cast<std::size_t>(i)];
    const auto axis = currentAxisRange(snap);
    const auto yOf = [&](double v) {
        return plot.bottom() - (v - axis.minBpm) / (axis.maxBpm - axis.minBpm) * plot.height();
    };
    const double position =
        (viewStart_ + viewSpan_ * (x - plot.left()) / plot.width()) * snap.totalLength;
    const auto index = static_cast<std::size_t>(i);
    const bool nearCurve = std::abs(yOf(curveBpm(snap, index, position)) - y) <= 5.;
    const double proposed = curveBpm(snap, index, snap.measureStarts[static_cast<std::size_t>(m)]);
    const bool snapped = nearCurve && core::Tempo::inRange(proposed);
    const bool occupied = p.measure == m && p.offset == core::Fraction{};
    const double bpm = (snapped || occupied) ? proposed : bpmAtY(y);
    return {{"measure", m},  {"bpm", bpm},         {"gradual", p.gradual}, {"x", xOf(m)},
            {"y", yOf(bpm)}, {"snapped", snapped}, {"occupied", occupied}};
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
    const auto moved =
        preview_.active ? applyTempoDragPreview(baseSnapshot, preview_) : TempoMapSnapshot{};
    const auto& snapshot = preview_.active ? moved : baseSnapshot;
    const AxisRange range = currentAxisRange(snapshot);
    const std::vector<TempoCurveSegment> segments = buildTempoCurveSegments(snapshot, {});

    painter->setRenderHint(QPainter::Antialiasing, true);

    const auto xOf = [&](double songPos) {
        return plot.left() +
               (songPos / snapshot.totalLength - viewStart_) / viewSpan_ * plot.width();
    };
    const auto yOf = [&](double bpm) {
        const double t = (bpm - range.minBpm) / (range.maxBpm - range.minBpm);
        return plot.bottom() - std::clamp(t, 0.0, 1.0) * plot.height();
    };

    QFont labelFont = painter->font();
    labelFont.setPixelSize(11);
    painter->setFont(labelFont);
    if (!miniature_) {
        for (int i = 0; i <= 4; ++i) {
            const auto v = std::lerp(range.minBpm, range.maxBpm, i / 4.);
            const double y = yOf(v);
            painter->setPen(QPen(gridColor_, 1, Qt::DashLine));
            painter->drawLine(QPointF(plot.left(), y), QPointF(plot.right(), y));
            painter->setPen(textColor_);
            painter->drawText(QRectF(0, y - 9, kLeftMargin - 6, 18),
                              Qt::AlignRight | Qt::AlignVCenter, formatTempoBpm(v));
        }
        painter->setPen(Qt::NoPen);
        painter->setBrush(areaColor_);
        painter->drawRoundedRect(QRectF(plot.left() - 10, plot.bottom() + 2, plot.width() + 20, 27),
                                 5, 5);
        for (const auto& mark : rulerMarks()) {
            painter->setPen(QPen(gridColor_, 1));
            const auto x = xOf(snapshot.measureStarts[static_cast<std::size_t>(mark.measure)]);
            if (x >= plot.left() && x <= plot.right()) {
                painter->drawLine(QPointF(x, plot.top()), QPointF(x, plot.bottom()));
            }
            painter->setPen(textColor_);
            painter->drawText(QRectF(mark.x - 24, plot.bottom() + 3, 48, 24), Qt::AlignCenter,
                              QString::number(mark.measure + 1));
        }
    }
    painter->save();
    painter->setClipRect(plot.adjusted(-1, -1, 1, 1));
    // Build tempo curve path and area fill path from computed segments.
    QPainterPath curve;
    if (!segments.empty()) {
        curve.moveTo(xOf(segments.front().startPosition), yOf(segments.front().startBpm));
        for (std::size_t i = 0; i < segments.size(); ++i) {
            const TempoCurveSegment& seg = segments[i];
            const double endX = xOf(seg.endPosition);
            curve.lineTo(endX, yOf(seg.endBpm));
            if (i + 1 < segments.size() && seg.endBpm != segments[i + 1].startBpm) {
                curve.lineTo(endX, yOf(segments[i + 1].startBpm));
            }
        }
    }

    QPainterPath fillPath = curve;
    fillPath.lineTo(xOf(snapshot.totalLength), plot.bottom());
    fillPath.lineTo(xOf(snapshot.points.front().position), plot.bottom());
    fillPath.closeSubpath();
    painter->fillPath(fillPath, areaColor_);

    painter->setPen(QPen(lineColor_, 2.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter->setBrush(Qt::NoBrush); // the line alone: a brush would close it and fill it
    painter->drawPath(curve);

    painter->restore();
    if (miniature_) {
        return;
    }
    labelFont.setPixelSize(12);
    labelFont.setWeight(QFont::DemiBold);
    painter->setFont(labelFont);
    const QFontMetricsF metrics(labelFont);
    // Check just the pieces under a candidate label. A path intersection
    // would close the polyline and count parts of the shaded area as ink.
    const auto intersects = [&](const QRectF& box) {
        const double left = snapshot.totalLength *
                            (viewStart_ + (box.left() - plot.left()) * viewSpan_ / plot.width());
        auto it = std::ranges::lower_bound(segments, left, {}, &TempoCurveSegment::endPosition);
        for (; it != segments.end(); ++it) {
            const auto x1 = xOf(it->startPosition), x2 = xOf(it->endPosition);
            if (x1 > box.right()) {
                break;
            }
            if (x2 <= x1) {
                continue;
            }
            const auto y1 = yOf(it->startBpm), y2 = yOf(it->endBpm);
            const auto crosses = [&](double a, double b) {
                return std::min(a, b) <= box.bottom() && std::max(a, b) >= box.top();
            };
            const auto valueAt = [&](double x) {
                return std::lerp(y1, y2, std::clamp((x - x1) / (x2 - x1), 0., 1.));
            };
            if (crosses(valueAt(box.left()), valueAt(box.right()))) {
                return true;
            }
            if (it + 1 != segments.end() && x2 <= box.right() &&
                crosses(y2, yOf((it + 1)->startBpm))) {
                return true;
            }
        }
        return false;
    };
    double lastRight = -1;
    // Written tempo point markers.
    const int activeIdx = model_->activePointIndex();
    for (std::size_t i = 0; i < snapshot.points.size(); ++i) {
        const TempoMapPoint& point = snapshot.points[i];
        const QPointF center(xOf(point.position), yOf(point.bpm));
        if (center.x() < plot.left() || center.x() > plot.right()) {
            continue;
        }
        const int rowIdx = static_cast<int>(i);
        const bool isDragged = preview_.active && preview_.pointIndex == rowIdx;
        const bool isSelected = selectedRow_ == rowIdx;
        const bool isActive = activeIdx == rowIdx;
        const bool hot = isDragged || isSelected || isActive;
        painter->setBrush(hot ? activePointColor_ : surfaceColor_);
        painter->setPen(QPen(lineColor_, 2));
        const double radius = hot ? 5.5 : 4.2;
        painter->drawEllipse(center, radius, radius);
        if (center.x() < lastRight && !hot) {
            continue;
        }
        const auto label = formatTempoBpm(point.bpm);
        const auto half = metrics.horizontalAdvance(label) * .5 + 3;
        for (const auto offset : {QPointF(0, -17), QPointF(half + 6, -17), QPointF(-half - 6, -17),
                                  QPointF(0, 17), QPointF(half + 6, 17), QPointF(-half - 6, 17)}) {
            const auto c = center + offset;
            QRectF box(c.x() - half, c.y() - 8, half * 2, 16);
            if (box.left() < 32 || box.right() > width() || box.top() < 0 ||
                box.bottom() >= plot.bottom() || box.left() < lastRight + 3) {
                continue;
            }
            if (intersects(box)) {
                continue;
            }
            painter->setPen(hot ? lineColor_ : textColor_);
            painter->drawText(box, Qt::AlignCenter, label);
            lastRight = box.right();
            break;
        }
    }
}

} // namespace ghostnote::app
