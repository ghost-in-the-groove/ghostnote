// SPDX-License-Identifier: AGPL-3.0-or-later
#include "mix_lane_item.hpp"

#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/mix_changes.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/mix_parameter_facts.hpp>
#include <ghostnote/core/song.hpp>

#include "mix_changes.hpp"
#include "score_common.hpp"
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
#include <memory>
#include <string>
#include <tuple>
#include <type_traits>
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
constexpr double kDragThresholdPx = 3.0;

} // namespace

MixLaneView::MixLaneView(QQuickItem* parent) : LaneItem(parent) {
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
    cancelCapture();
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
    cancelDrag();
    if (document_ != nullptr) {
        disconnect(document_, nullptr, this, nullptr);
    }
    cancelCapture();
    document_ = document;
    lastCaretTrack_ = document_ != nullptr ? document_->caretTrack() : -1;
    if (document_ != nullptr) {
        connect(document_, &ScoreDocument::songChanged, this, [this] {
            cancelCapture();
            if (dragging_) {
                cancelDrag(false);
            }
            syncSelectionWithSong();
            invalidateGeometry();
            if (effectId_ > 0) {
                emit parameterChanged();
            }
        });
        connect(document_, &ScoreDocument::caretChanged, this, [this] {
            const int nowTrack = document_ != nullptr ? document_->caretTrack() : -1;
            if (pinnedTrack_ < 0 && nowTrack != lastCaretTrack_) {
                cancelCapture();
                lastCaretTrack_ = nowTrack;
                selected_.reset();
                cancelDrag();
                invalidateGeometry();
                if (effectId_ > 0) {
                    emit parameterChanged();
                }
            }
        });
    }
    selected_.reset();
    invalidateGeometry();
    emit documentChanged();
    emit parameterChanged();
}

void MixLaneView::capture(double share) {
    if (!std::isfinite(share) || !hasSongAndSequence() || !axis_->cursorShown()) {
        return;
    }
    const auto time = played();
    const auto target = resolvedTarget();
    if (!time || !target) {
        return;
    }
    const auto at = mixLanePlaceAt(*time, axis_->cursorX());
    if (!at) {
        return;
    }
    const double position = std::clamp(share, 0.0, 1.0);
    const double value =
        target->mix ? (*target->mix == core::MixParameter::Pan ? 2 * position - 1 : position)
                    : effectValueAt(target->spec, position);
    if (!samples_.empty() && samples_.back().place == *at) {
        samples_.back().value = value;
    } else {
        samples_.push_back({*at, value});
    }
}

bool MixLaneView::finishCapture() {
    return !samples_.empty() && applyCapture(false);
}

bool MixLaneView::clearAutomation() {
    cancelCapture();
    return applyCapture(true);
}

bool MixLaneView::applyCapture(bool clear) {
    const auto samples = std::exchange(samples_, {});
    const auto target = resolvedTarget();
    const int track = currentTrack();
    if (!document_ || !document_->editedSong() || !target || track < 0) {
        return false;
    }
    const auto t = static_cast<std::size_t>(track);
    const auto& song = *document_->editedSong();
    if (t >= song.trackCount()) {
        return false;
    }
    const auto& of = song.track(t);
    // Keep the last visit to a repeated beat. Other parameters and beats
    // outside this gesture stay intact; the beats it played through keep
    // nothing of the parameter from before.
    const bool glide = target->mix.has_value() || target->spec.glides();
    const auto write = [&](auto& changes, auto parameter, auto before) {
        using Change = typename std::remove_reference_t<decltype(changes)>::value_type;
        if (clear) {
            std::erase_if(changes, [parameter](const Change& change) {
                return change.parameter == parameter;
            });
            return;
        }
        const MixLanePlace* from = nullptr;
        for (const auto& sample : samples) {
            // From the sample before to this one the song played on, unless a
            // repeat or a jump lies between them.
            if (from != nullptr && sample.place.measure <= from->measure + 1) {
                const auto first = std::ranges::partition_point(changes, [&](const Change& change) {
                    return std::tie(change.measure, change.offset) <=
                           std::tie(from->measure, from->offset);
                });
                const auto last = std::ranges::partition_point(changes, [&](const Change& change) {
                    return std::tie(change.measure, change.offset) <
                           std::tie(sample.place.measure, sample.place.offset);
                });
                if (first < last) {
                    changes.erase(std::remove_if(first, last,
                                                 [parameter](const Change& change) {
                                                     return change.parameter == parameter;
                                                 }),
                                  last);
                }
            }
            from = &sample.place;
            const Change point{.measure = sample.place.measure,
                               .offset = sample.place.offset,
                               .parameter = parameter,
                               .value = sample.value,
                               .gradual = glide};
            const auto it = std::lower_bound(changes.begin(), changes.end(), point, before);
            if (it != changes.end() && !before(point, *it)) {
                *it = point;
            } else {
                changes.insert(it, point);
            }
        }
    };
    if (target->mix) {
        auto changes = of.mixChanges();
        write(changes, *target->mix, core::mixChangeBefore);
        return changes != of.mixChanges() &&
               document_->executeEdit(std::make_unique<core::SetMixChanges>(t, std::move(changes)));
    }
    auto effects = of.effects();
    if (target->effectPlace >= effects.size() ||
        effects[target->effectPlace].id != static_cast<core::EffectId>(effectId_)) {
        return false;
    }
    auto& changes = effects[target->effectPlace].changes;
    write(changes, *target->effectParam, core::effectChangeBefore);
    return changes != of.effects()[target->effectPlace].changes &&
           document_->executeEdit(std::make_unique<core::SetEffects>(
               core::ChainPlace::ofTrack(t), std::move(effects),
               std::string(core::edit_names::kChangeEffectChanges)));
}

void MixLaneView::setPinnedTrack(int track) {
    if (track == pinnedTrack_) {
        return;
    }
    cancelDrag();
    cancelCapture();
    pinnedTrack_ = track;
    selected_.reset();
    contextPoint_.reset();
    contextPlace_.reset();
    invalidateGeometry();
    emit parameterChanged();
}

void MixLaneView::setParameter(const QString& parameter) {
    if (parameter == parameter_) {
        return;
    }
    cancelDrag();
    cancelCapture();
    parameter_ = parameter;
    selected_.reset();
    invalidateGeometry();
    emit parameterChanged();
}

void MixLaneView::setEffectId(int effectId) {
    const int known = std::max(effectId, 0);
    if (known == effectId_) {
        return;
    }
    cancelDrag();
    cancelCapture();
    effectId_ = known;
    selected_.reset();
    invalidateGeometry();
    emit effectIdChanged();
    emit parameterChanged();
}

bool MixLaneView::canGlide() const {
    const std::optional<Target> target = resolvedTarget();
    if (!target) {
        return true;
    }
    return target->mix.has_value() || target->spec.glides();
}

QString MixLaneView::minLabel() const {
    const std::optional<Target> target = resolvedTarget();
    if (!target) {
        return {};
    }
    if (target->mix) {
        return *target->mix == core::MixParameter::Pan ? formatMixValue(*target->mix, 1.0)
                                                       : formatMixValue(*target->mix, 0.0);
    }
    return formatEffectValue(target->spec, target->spec.min);
}

QString MixLaneView::maxLabel() const {
    const std::optional<Target> target = resolvedTarget();
    if (!target) {
        return {};
    }
    if (target->mix) {
        return *target->mix == core::MixParameter::Pan ? formatMixValue(*target->mix, -1.0)
                                                       : formatMixValue(*target->mix, 1.0);
    }
    return formatEffectValue(target->spec, target->spec.max);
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

std::optional<PlayedTime> MixLaneView::played() const {
    return axis_ != nullptr ? axis_->played(width()) : std::nullopt;
}

int MixLaneView::currentTrack() const noexcept {
    if (pinnedTrack_ >= 0) {
        return document_ && document_->song() &&
                       static_cast<std::size_t>(pinnedTrack_) < document_->song()->trackCount()
                   ? pinnedTrack_
                   : -1;
    }
    return document_ != nullptr ? document_->caretTrack() : -1;
}

std::optional<MixLaneView::Target> MixLaneView::resolvedTarget() const {
    if (effectId_ > 0) {
        const int track = currentTrack();
        if (document_ == nullptr || !document_->song() || track < 0) {
            return std::nullopt;
        }
        const core::Song& song = *document_->song();
        const auto t = static_cast<std::size_t>(track);
        if (t >= song.trackCount()) {
            return std::nullopt;
        }
        const std::span<const core::Effect> effects = song.track(t).effects();
        const std::optional<std::size_t> place =
            core::effectIndexOf(effects, static_cast<core::EffectId>(effectId_));
        if (!place) {
            return std::nullopt;
        }
        const std::size_t e = *place;
        const QByteArray utf8 = parameter_.toUtf8();
        const std::optional<std::size_t> p = core::parameterIndex(
            effects[e].kind,
            std::string_view(utf8.constData(), static_cast<std::size_t>(utf8.size())));
        if (!p) {
            return std::nullopt;
        }
        return Target{.effectParam = *p,
                      .effectPlace = e,
                      .spec = core::effectParameters(effects[e].kind)[*p]};
    }
    if (const std::optional<core::MixParameter> param = laneParameter(parameter_)) {
        return Target{.mix = *param};
    }
    return std::nullopt;
}

bool MixLaneView::hasSongAndSequence() const noexcept {
    return axis_ != nullptr && document_ != nullptr && axis_->sequence() && axis_->song() &&
           document_->song() && width() > 0.0 && height() > 0.0;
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

double MixLaneView::yForValue(const Target& target, double value) const noexcept {
    return target.mix ? mixLaneY(*target.mix, value, height())
                      : effectLaneY(target.spec, value, height());
}

double MixLaneView::valueAtY(const Target& target, double y) const noexcept {
    return target.mix ? mixValue(*target.mix, mixLaneValue(*target.mix, y, height()))
                      : effectLaneValue(target.spec, y, height());
}

double MixLaneView::baselineValue(const Target& target) const noexcept {
    if (target.mix) {
        return 0.0;
    }
    return (target.spec.min < 0.0 && target.spec.max > 0.0) ? 0.0 : target.spec.min;
}

bool MixLaneView::hasZeroGuide(const Target& target) const noexcept {
    if (target.mix) {
        return *target.mix == core::MixParameter::Pan;
    }
    return target.spec.min < 0.0 && target.spec.max > 0.0;
}

QString PanText::written(double value) {
    const int percent = static_cast<int>(std::lround(std::abs(value) * 100.0));
    if (percent == 0) {
        return tr("C", "centre");
    }
    return value < 0.0 ? tr("%1 L").arg(percent) : tr("%1 R").arg(percent);
}

QString MixLaneView::formatMixValue(core::MixParameter parameter, double value) const {
    if (parameter == core::MixParameter::Pan) {
        return PanText::written(value);
    }
    return tr("%1%").arg(static_cast<int>(std::lround(std::abs(value) * 100.0)));
}

QString MixLaneView::formatTargetValue(const Target& target, double value) const {
    return target.mix ? formatMixValue(*target.mix, value) : formatEffectValue(target.spec, value);
}

std::optional<std::pair<double, bool>>
MixLaneView::pointStateAt(const Target& target, std::size_t measure,
                          const core::Fraction& offset) const {
    const int track = currentTrack();
    if (document_ == nullptr || !document_->song() || track < 0 ||
        static_cast<std::size_t>(track) >= document_->song()->trackCount()) {
        return std::nullopt;
    }
    const core::Track& of = document_->song()->track(static_cast<std::size_t>(track));
    if (target.mix) {
        for (const core::MixChange& change : core::changesIn(of, measure)) {
            if (change.parameter == *target.mix && change.offset == offset) {
                return std::pair{change.value, change.gradual};
            }
        }
        return std::nullopt;
    }
    if (target.effectParam && target.effectPlace < of.effects().size()) {
        const core::Effect& effect = of.effects()[target.effectPlace];
        for (const core::EffectChange& change : effect.changes) {
            if (change.measure == measure && change.offset == offset &&
                change.parameter == *target.effectParam) {
                return std::pair{change.value, change.gradual};
            }
        }
    }
    return std::nullopt;
}

void MixLaneView::commitSetPoint(const Target& target, int track, std::size_t measure,
                                 const core::Fraction& offset, double value, bool gradual) {
    if (document_ == nullptr) {
        return;
    }
    if (target.mix) {
        document_->setMixPoint(track, parameter_, static_cast<int>(measure),
                               static_cast<int>(offset.numerator()),
                               static_cast<int>(offset.denominator()), value, gradual);
    } else {
        document_->setEffectPoint(track, effectId_, parameter_, static_cast<int>(measure),
                                  static_cast<int>(offset.numerator()),
                                  static_cast<int>(offset.denominator()), value, gradual);
    }
}

void MixLaneView::commitMovePoint(const Target& target, int track, const MixLaneDrag& commit) {
    if (document_ == nullptr) {
        return;
    }
    if (target.mix) {
        document_->moveMixPoint(
            track, parameter_, static_cast<int>(commit.fromMeasure),
            static_cast<int>(commit.fromOffset.numerator()),
            static_cast<int>(commit.fromOffset.denominator()), static_cast<int>(commit.toMeasure),
            static_cast<int>(commit.toOffset.numerator()),
            static_cast<int>(commit.toOffset.denominator()), commit.value, commit.gradual);
    } else {
        document_->moveEffectPoint(
            track, effectId_, parameter_, static_cast<int>(commit.fromMeasure),
            static_cast<int>(commit.fromOffset.numerator()),
            static_cast<int>(commit.fromOffset.denominator()), static_cast<int>(commit.toMeasure),
            static_cast<int>(commit.toOffset.numerator()),
            static_cast<int>(commit.toOffset.denominator()), commit.value, commit.gradual);
    }
}

void MixLaneView::commitRemovePoint(const Target& target, int track, std::size_t measure,
                                    const core::Fraction& offset) {
    if (document_ == nullptr) {
        return;
    }
    if (target.mix) {
        document_->removeMixPoint(track, parameter_, static_cast<int>(measure),
                                  static_cast<int>(offset.numerator()),
                                  static_cast<int>(offset.denominator()));
    } else {
        document_->removeEffectPoint(track, effectId_, parameter_, static_cast<int>(measure),
                                     static_cast<int>(offset.numerator()),
                                     static_cast<int>(offset.denominator()));
    }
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
    const std::optional<Target> target = resolvedTarget();
    const int track = currentTrack();
    if (!hasSongAndSequence() || !target || track < 0 ||
        static_cast<std::size_t>(track) >= document_->song()->trackCount()) {
        return;
    }
    const auto t = static_cast<std::size_t>(track);
    if (target->mix) {
        geometry_ =
            mixLaneGeometry(*played(), t, *target->mix, height(), dragging_ ? &drag_ : nullptr);
    } else if (target->effectParam) {
        geometry_ = effectLaneGeometry(*played(), t, target->effectPlace, *target->effectParam,
                                       height(), dragging_ ? &drag_ : nullptr);
    }
}

void MixLaneView::syncSelectionWithSong() {
    const std::optional<Target> target = resolvedTarget();
    if (!selected_ || !target || !pointStateAt(*target, selected_->measure, selected_->offset)) {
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
    } else if (hasSongAndSequence() && mixLanePlaceAt(*played(), hoverPos_.x())) {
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

void MixLaneView::previewDragValue(const Target& target, int track, double value) {
    if (document_ == nullptr || !document_->song() || track < 0 ||
        static_cast<std::size_t>(track) >= document_->song()->trackCount() ||
        !std::isfinite(value)) {
        return;
    }
    const auto t = static_cast<std::size_t>(track);
    if (target.mix) {
        if (*target.mix != core::MixParameter::Volume && *target.mix != core::MixParameter::Pan) {
            return;
        }
        std::pair<std::size_t, core::TrackMix> change{t, document_->song()->track(t).mix()};
        (*target.mix == core::MixParameter::Volume ? change.second.volume : change.second.pan) =
            std::clamp(value, core::mixParameterFacts(*target.mix).low,
                       core::mixParameterFacts(*target.mix).high);
        document_->previewTrackMixes({&change, 1});
        dragPreviewed_ = true;
        return;
    }
    if (target.effectParam && effectId_ > 0) {
        const double clamped = effectLaneClampValue(target.spec, value);
        document_->previewEffect({.place = core::ChainPlace::ofTrack(t),
                                  .id = static_cast<core::EffectId>(effectId_),
                                  .parameter = *target.effectParam,
                                  .value = clamped});
        dragPreviewed_ = true;
    }
}

void MixLaneView::restoreDragPreview() {
    if (!dragPreviewed_ || !dragTarget_ || document_ == nullptr || !document_->song() ||
        dragTrack_ < 0 || static_cast<std::size_t>(dragTrack_) >= document_->song()->trackCount()) {
        return;
    }
    const auto t = static_cast<std::size_t>(dragTrack_);
    if (dragTarget_->mix) {
        document_->previewTrackMixes({});
        return;
    }
    if (dragTarget_->effectParam && dragEffectId_ > 0) {
        const std::span<const core::Effect> effects = document_->song()->track(t).effects();
        if (const std::optional<std::size_t> place =
                core::effectIndexOf(effects, static_cast<core::EffectId>(dragEffectId_));
            place && *dragTarget_->effectParam < effects[*place].values.size()) {
            const double rest = effectLaneClampValue(
                dragTarget_->spec, effects[*place].values[*dragTarget_->effectParam]);
            document_->previewEffect({.place = core::ChainPlace::ofTrack(t),
                                      .id = static_cast<core::EffectId>(dragEffectId_),
                                      .parameter = *dragTarget_->effectParam,
                                      .value = rest});
        }
    }
}

void MixLaneView::cancelDrag(bool restorePreview) {
    if (!dragging_) {
        return;
    }
    if (restorePreview) {
        restoreDragPreview();
    }
    dragPreviewed_ = false;
    dragTrack_ = -1;
    dragEffectId_ = 0;
    dragTarget_.reset();
    setDragging(false);
    setKeepMouseGrab(false);
    unsetCursor();
}

void MixLaneView::openContextAt(double x, double y) {
    ensureGeometry();
    const std::optional<Target> target = resolvedTarget();
    if (!hasSongAndSequence() || !target) {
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
    if (const std::optional<MixLanePlace> place = mixLanePlaceAt(*played(), x)) {
        contextPoint_.reset();
        contextPlace_ = *place;
        contextValue_ = valueAtY(*target, y);
        emit contextMenuRequested(x, y, false, false);
    }
}

void MixLaneView::toggleContextGradual() {
    const std::optional<Target> target = resolvedTarget();
    const int track = currentTrack();
    if (!contextPoint_ || !target || track < 0) {
        return;
    }
    if (!target->mix && !target->spec.glides()) {
        return;
    }
    if (const auto ptState = pointStateAt(*target, contextPoint_->measure, contextPoint_->offset)) {
        commitSetPoint(*target, track, contextPoint_->measure, contextPoint_->offset,
                       ptState->first, !ptState->second);
    }
}

void MixLaneView::removeContextPoint() {
    const std::optional<Target> target = resolvedTarget();
    const int track = currentTrack();
    if (!contextPoint_ || !target || track < 0) {
        return;
    }
    const PointRef ref = *contextPoint_;
    contextPoint_.reset();
    if (selected_ && selected_->measure == ref.measure && selected_->offset == ref.offset) {
        selected_.reset();
    }
    commitRemovePoint(*target, track, ref.measure, ref.offset);
}

void MixLaneView::addContextPoint() {
    const std::optional<Target> target = resolvedTarget();
    const int track = currentTrack();
    if (!contextPlace_ || !target || track < 0) {
        return;
    }
    const MixLanePlace place = *contextPlace_;
    contextPlace_.reset();
    selected_ = PointRef{.measure = place.measure, .offset = place.offset, .pass = std::nullopt};
    commitSetPoint(*target, track, place.measure, place.offset, contextValue_, false);
}

void MixLaneView::geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) {
    LaneItem::geometryChange(newGeometry, oldGeometry);
    if (newGeometry.size() != oldGeometry.size()) {
        invalidateGeometry();
    }
}

void MixLaneView::itemChange(ItemChange change, const ItemChangeData& value) {
    LaneItem::itemChange(change, value);
    if (change == ItemVisibleHasChanged) {
        if (value.boolValue) {
            update(); // what changed while it was hidden is not painted yet
        } else {
            hovering_ = false;
            hoveredIndex_.reset();
            cancelDrag();
        }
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
        takeByHand();
        if (dragging_) {
            cancelDrag();
            invalidateGeometry();
        }
        openContextAt(event->position().x(), event->position().y());
        event->accept();
        return;
    }
    if (event->button() != Qt::LeftButton) {
        LaneItem::mousePressEvent(event);
        return;
    }
    takeByHand();
    ensureGeometry();
    const std::optional<Target> target = resolvedTarget();
    const int track = currentTrack();
    if (!hasSongAndSequence() || !target || track < 0) {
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
        pressPos_ = event->position();
        grab_ = pressPos_ - point.pos;
        pressPlace_ = {.measure = point.measure, .offset = point.offset};
        dragMoved_ = false;
        dragTrack_ = track;
        dragEffectId_ = effectId_;
        dragTarget_ = *target;
        dragPreviewed_ = false;
        hoverPos_ = point.pos;
        setKeepMouseGrab(true);
        setCursor(Qt::SizeAllCursor);
        invalidateGeometry();
        event->accept();
        return;
    }
    const std::optional<MixLanePlace> place = mixLanePlaceAt(*played(), event->position().x());
    if (!place) {
        if (selected_) {
            selected_.reset();
            invalidateGeometry();
        }
        event->accept();
        return;
    }
    const double value = valueAtY(*target, event->position().y());
    setDragging(true);
    drag_ = {.moving = false,
             .fromMeasure = 0,
             .fromOffset = {},
             .toMeasure = place->measure,
             .toOffset = place->offset,
             .value = value,
             .gradual = false};
    pressPos_ = event->position();
    grab_ = {};
    pressPlace_ = *place;
    dragMoved_ = false;
    dragTrack_ = track;
    dragEffectId_ = effectId_;
    dragTarget_ = *target;
    dragPreviewed_ = false;
    selected_ = PointRef{.measure = place->measure, .offset = place->offset, .pass = std::nullopt};
    hoverPos_ = event->position();
    setKeepMouseGrab(true);
    setCursor(Qt::SizeAllCursor);
    invalidateGeometry();
    event->accept();
}

void MixLaneView::mouseMoveEvent(QMouseEvent* event) {
    if (!dragging_) {
        LaneItem::mouseMoveEvent(event);
        return;
    }
    const std::optional<Target> target = resolvedTarget();
    const int track = currentTrack();
    if (!hasSongAndSequence() || !target || track < 0) {
        event->accept();
        return;
    }
    const PlayedTime time = *played();
    const std::span<const audio::PlayedMeasure> measures = time.sequence().measures();
    if (measures.empty()) {
        event->accept();
        return;
    }
    const double minX = std::max(0.0, time.x(measures.front().start));
    const double maxX = std::min(width(), time.x(measures.back().end));
    if (!(maxX > minX)) {
        event->accept();
        return;
    }
    // A click whose hand slips is no drag. A point taken off its middle stays
    // that far from the hand, and on its beat while the drag goes up or down.
    const QPointF gone = event->position() - pressPos_;
    dragMoved_ = dragMoved_ || std::hypot(gone.x(), gone.y()) >= kDragThresholdPx;
    if (!dragMoved_) {
        event->accept();
        return;
    }
    const QPointF at = event->position() - grab_;
    const double clampedX = std::clamp(at.x(), minX, std::max(minX, maxX - 1e-6));
    const std::optional<MixLanePlace> place = std::abs(gone.x()) < kDragThresholdPx
                                                  ? std::optional(pressPlace_)
                                                  : mixLanePlaceAt(time, clampedX);
    const double value =
        drag_.moving && gone.y() == 0.0 ? dragOriginalValue_ : valueAtY(*target, at.y());
    const bool movedPlace =
        place && (place->measure != drag_.toMeasure || place->offset != drag_.toOffset);
    if (movedPlace || value != drag_.value || at != hoverPos_) {
        if (place) {
            drag_.toMeasure = place->measure;
            drag_.toOffset = place->offset;
        }
        const bool valueChanged = value != drag_.value;
        drag_.value = value;
        hoverPos_ = {clampedX, std::clamp(at.y(), kMixLanePad,
                                          std::max(kMixLanePad, height() - kMixLanePad))};
        selected_ =
            PointRef{.measure = drag_.toMeasure, .offset = drag_.toOffset, .pass = std::nullopt};
        invalidateGeometry();
        if (valueChanged || !dragPreviewed_) {
            previewDragValue(*target, track, drag_.value);
        }
    }
    event->accept();
}

void MixLaneView::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton || !dragging_) {
        LaneItem::mouseReleaseEvent(event);
        return;
    }
    setKeepMouseGrab(false);
    const MixLaneDrag commit = drag_;
    const double original = dragOriginalValue_;
    setDragging(false);
    unsetCursor();
    const std::optional<Target> target = resolvedTarget();
    const int track = currentTrack();
    bool committed = false;
    if (document_ != nullptr && target && track >= 0) {
        const std::uint64_t revBefore = document_->editRevision();
        if (commit.moving) {
            if (commit.toMeasure != commit.fromMeasure || commit.toOffset != commit.fromOffset ||
                commit.value != original) {
                commitMovePoint(*target, track, commit);
            }
        } else {
            commitSetPoint(*target, track, commit.toMeasure, commit.toOffset, commit.value,
                           commit.gradual);
        }
        committed = document_->editRevision() != revBefore;
        selected_ =
            PointRef{.measure = commit.toMeasure, .offset = commit.toOffset, .pass = std::nullopt};
    }
    if (!committed) {
        restoreDragPreview();
    }
    dragPreviewed_ = false;
    dragTrack_ = -1;
    dragEffectId_ = 0;
    dragTarget_.reset();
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
    LaneItem::mouseUngrabEvent();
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
        LaneItem::keyPressEvent(event);
        return;
    }
    const std::optional<Target> target = resolvedTarget();
    const int track = currentTrack();
    if (!hasSongAndSequence() || !target || track < 0 ||
        static_cast<std::size_t>(track) >= document_->song()->trackCount()) {
        LaneItem::keyPressEvent(event);
        return;
    }
    if (event->key() == Qt::Key_Delete || event->key() == Qt::Key_Backspace) {
        if (selected_) {
            const PointRef ref = *selected_;
            selected_.reset();
            commitRemovePoint(*target, track, ref.measure, ref.offset);
            invalidateGeometry();
            event->accept();
            return;
        }
    } else if (event->key() == Qt::Key_G) {
        if (selected_ && (target->mix || target->spec.glides())) {
            if (const auto ptState = pointStateAt(*target, selected_->measure, selected_->offset)) {
                commitSetPoint(*target, track, selected_->measure, selected_->offset,
                               ptState->first, !ptState->second);
                event->accept();
                return;
            }
        }
    } else if (event->key() == Qt::Key_Up || event->key() == Qt::Key_Down) {
        if (selected_) {
            if (const auto ptState = pointStateAt(*target, selected_->measure, selected_->offset)) {
                const bool up = event->key() == Qt::Key_Up;
                double nextValue = ptState->first;
                if (!target->mix && (target->spec.unit == core::ParameterUnit::Switch ||
                                     target->spec.unit == core::ParameterUnit::Choice)) {
                    nextValue = std::clamp(std::round(ptState->first) + (up ? 1.0 : -1.0),
                                           target->spec.min, target->spec.max);
                } else {
                    const double stepPx = (event->modifiers() & Qt::ShiftModifier) ? 1.0 : 5.0;
                    const double curY = yForValue(*target, ptState->first);
                    const double nextY = std::clamp(curY + (up ? -stepPx : stepPx), kMixLanePad,
                                                    std::max(kMixLanePad, height() - kMixLanePad));
                    nextValue = valueAtY(*target, nextY);
                }
                commitSetPoint(*target, track, selected_->measure, selected_->offset, nextValue,
                               ptState->second);
                event->accept();
                return;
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
    LaneItem::keyPressEvent(event);
}

void MixLaneView::paint(QPainter* painter) {
    mixLanePaints.fetch_add(1);
    painter->setRenderHint(QPainter::Antialiasing, true);

    const std::optional<Target> target = resolvedTarget();
    const int track = currentTrack();
    if (!hasSongAndSequence() || !target || track < 0 ||
        static_cast<std::size_t>(track) >= document_->song()->trackCount()) {
        emit painted();
        return;
    }
    ensureGeometry();

    if (hasZeroGuide(*target)) {
        drawZeroGuide(painter, *target);
    }
    drawAreaFill(painter, *target);
    drawCurve(painter);
    drawPoints(painter);
    drawValuePill(painter, *target);

    emit painted();
}

void MixLaneView::drawZeroGuide(QPainter* painter, const Target& target) const {
    const qreal y = std::floor(yForValue(target, 0.0)) + 0.5;
    QColor guide = lineColour_;
    guide.setAlphaF(0.6f);
    QPen pen(guide, 1.0, Qt::DashLine);
    painter->setPen(pen);
    painter->drawLine(QPointF(0.0, y), QPointF(width(), y));
}

void MixLaneView::drawAreaFill(QPainter* painter, const Target& target) const {
    if (geometry_.line.size() < 2) {
        return;
    }
    const qreal baseY = yForValue(target, baselineValue(target));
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

void MixLaneView::drawValuePill(QPainter* painter, const Target& target) const {
    if (!dragging_ && !hovering_) {
        return;
    }
    QPointF anchor;
    double value = 0.0;
    bool show = false;
    if (dragging_) {
        value = drag_.value;
        anchor = QPointF(hoverPos_.x(), yForValue(target, drag_.value));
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
    } else if (hovering_ && hasSongAndSequence() && mixLanePlaceAt(*played(), hoverPos_.x())) {
        value = valueAtY(target, hoverPos_.y());
        anchor = hoverPos_;
        show = true;
    }
    if (!show) {
        return;
    }
    const QString label = formatTargetValue(target, value);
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
