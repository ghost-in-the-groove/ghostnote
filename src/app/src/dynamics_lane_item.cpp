// SPDX-License-Identifier: AGPL-3.0-or-later
#include "dynamics_lane_item.hpp"

#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/entry.hpp>
#include <ghostnote/core/midi.hpp>
#include <ghostnote/core/names.hpp>
#include <ghostnote/core/percussion.hpp>
#include <ghostnote/core/song.hpp>

#include "score_common.hpp"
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
#include <QString>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <ranges>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace ghostnote::app {

namespace {

std::atomic<int> dynamicsLanePaints{0};

constexpr double kDragThresholdPx = 3.0;
constexpr double kMarkHitRadiusPx = 14.0;
/// Struck closer than this on the whole, the notes are plain stalks.
constexpr double kCrowdedRoom = 3.0;
/// How much an arrow key opens a hi-hat: more than half a step of the kits
/// recorded in eight.
constexpr int kHatNudge = 10;
constexpr double kPillPadX = 6.0;
constexpr double kPillPadY = 2.5;
constexpr double kPillRadius = 4.0;
constexpr double kPillGap = 8.0;

QString dynamicLabel(core::Dynamic dynamic) {
    const std::string_view name = core::nameOf(dynamic);
    return QString::fromLatin1(name.data(), static_cast<qsizetype>(name.size()));
}

int hairpinAtBeat(const core::Song& song, std::size_t track, std::size_t staff, std::size_t measure,
                  std::size_t voice, std::size_t beat) noexcept {
    if (track >= song.trackCount() || voice >= core::Measure::kMaxVoices) {
        return static_cast<int>(core::Hairpin::None);
    }
    const core::Track& trackObj = song.track(track);
    if (staff >= trackObj.staffCount()) {
        return static_cast<int>(core::Hairpin::None);
    }
    const core::Staff& staffObj = trackObj.staff(staff);
    if (measure >= staffObj.measureCount()) {
        return static_cast<int>(core::Hairpin::None);
    }
    const std::size_t src = core::repeatSource(song, staffObj, measure);
    if (src >= staffObj.measureCount()) {
        return static_cast<int>(core::Hairpin::None);
    }
    const std::vector<core::Beat>& beats = staffObj.measure(src).voices[voice].beats;
    if (beat >= beats.size()) {
        return static_cast<int>(core::Hairpin::None);
    }
    return static_cast<int>(beats[beat].effects.hairpin);
}

void drawVelocityPill(QPainter* painter, const QFont& baseFont, const QColor& accent,
                      const QColor& surface, const QColor& ink, double itemWidth, double itemHeight,
                      double anchorX, double anchorY, const QString& label, bool preferLeft) {
    QFont badgeFont = baseFont;
    badgeFont.setItalic(false);
    badgeFont.setBold(true);
    painter->setFont(badgeFont);
    const QFontMetricsF metrics(badgeFont);
    const qreal pillW = metrics.horizontalAdvance(label) + 2.0 * kPillPadX;
    const qreal pillH = metrics.height() + 2.0 * kPillPadY;
    qreal x = preferLeft ? (anchorX - pillW - kPillGap) : (anchorX + kPillGap);
    if (preferLeft && x < 4.0) {
        x = anchorX + kPillGap;
    } else if (!preferLeft && x + pillW > itemWidth - 4.0) {
        x = anchorX - pillW - kPillGap;
    }
    x = std::clamp(x, 4.0, std::max(4.0, itemWidth - pillW - 4.0));
    const qreal minY = kDynamicsMarkBand + 2.0;
    const qreal maxY = std::max(minY, itemHeight - pillH - 2.0);
    const qreal y = std::clamp(anchorY - pillH * 0.5, minY, maxY);
    const QRectF box(x, y, pillW, pillH);
    painter->setPen(QPen(accent, 1.0));
    painter->setBrush(surface);
    painter->drawRoundedRect(box, kPillRadius, kPillRadius);
    painter->setPen(ink);
    painter->drawText(box, Qt::AlignCenter, label);
}

} // namespace

DynamicsLaneView::DynamicsLaneView(QQuickItem* parent) : LaneItem(parent) {
    setAntialiasing(true);
    setClip(true);
    setAcceptedMouseButtons(Qt::LeftButton | Qt::RightButton);
    setAcceptHoverEvents(true);
}

void DynamicsLaneView::setAxis(TimeAxis* axis) {
    if (axis == axis_) {
        return;
    }
    if (axis_ != nullptr) {
        disconnect(axis_, nullptr, this, nullptr);
    }
    axis_ = axis;
    if (axis_ != nullptr) {
        connect(axis_, &TimeAxis::viewChanged, this, &DynamicsLaneView::invalidateGeometry);
        connect(axis_, &TimeAxis::timeChanged, this, &DynamicsLaneView::invalidateGeometry);
    }
    invalidateGeometry();
    emit axisChanged();
}

void DynamicsLaneView::setDocument(ScoreDocument* document) {
    if (document == document_) {
        return;
    }
    if (document_ != nullptr) {
        disconnect(document_, nullptr, this, nullptr);
    }
    document_ = document;
    lastCaretTrack_ = currentTrack();
    if (document_ != nullptr) {
        connect(document_, &ScoreDocument::songChanged, this, [this] {
            if (dragging_ || pressedStalk_ || lineDraft_) {
                cancelDrag();
            }
            lastCaretTrack_ = currentTrack();
            invalidateGeometry();
        });
        connect(document_, &ScoreDocument::trackChanged, this, [this] {
            const int trackNow = currentTrack();
            if (trackNow != lastCaretTrack_) {
                lastCaretTrack_ = trackNow;
                cancelDrag();
                invalidateGeometry();
            }
        });
        connect(document_, &ScoreDocument::caretChanged, this, [this] {
            const int trackNow = currentTrack();
            if (trackNow != lastCaretTrack_) {
                lastCaretTrack_ = trackNow;
                cancelDrag();
            }
            invalidateGeometry();
        });
        connect(document_, &ScoreDocument::selectionChanged, this,
                &DynamicsLaneView::invalidateGeometry);
    }
    cancelDrag();
    invalidateGeometry();
    emit documentChanged();
}

void DynamicsLaneView::setHue(const QColor& colour) {
    if (colour != hue_) {
        hue_ = colour;
        update();
        emit coloursChanged();
    }
}

void DynamicsLaneView::setSurface(const QColor& colour) {
    if (colour != surface_) {
        surface_ = colour;
        update();
        emit coloursChanged();
    }
}

void DynamicsLaneView::setLineColour(const QColor& colour) {
    if (colour != lineColour_) {
        lineColour_ = colour;
        update();
        emit coloursChanged();
    }
}

void DynamicsLaneView::setInk(const QColor& colour) {
    if (colour != ink_) {
        ink_ = colour;
        update();
        emit coloursChanged();
    }
}

void DynamicsLaneView::setInkSoft(const QColor& colour) {
    if (colour != inkSoft_) {
        inkSoft_ = colour;
        update();
        emit coloursChanged();
    }
}

void DynamicsLaneView::setAccent(const QColor& colour) {
    if (colour != accent_) {
        accent_ = colour;
        update();
        emit coloursChanged();
    }
}

void DynamicsLaneView::setFont(const QFont& font) {
    if (font != font_) {
        font_ = font;
        update();
        emit coloursChanged();
    }
}

int DynamicsLaneView::paints() {
    return dynamicsLanePaints.load();
}

bool DynamicsLaneView::hasSongAndSequence() const noexcept {
    const int track = currentTrack();
    return axis_ != nullptr && document_ != nullptr && axis_->sequence() && axis_->song() &&
           document_->song() && track >= 0 &&
           static_cast<std::size_t>(track) < document_->song()->trackCount() && width() > 0.0 &&
           height() > 0.0;
}

std::optional<PlayedTime> DynamicsLaneView::played() const {
    return axis_ != nullptr ? axis_->played(width()) : std::nullopt;
}

int DynamicsLaneView::currentTrack() const noexcept {
    return document_ != nullptr ? document_->caretTrack() : -1;
}

double DynamicsLaneView::stalkTop() const noexcept {
    return dynamicsStalkTop(height());
}

double DynamicsLaneView::stalkBottom() const noexcept {
    return dynamicsStalkBottom(height());
}

QList<double> DynamicsLaneView::scaleYs(double height) const {
    if (hatOpenings_) { // up, half-open's middle and shut
        const auto at = [&](int pedal) {
            return dynamicsVelocityY(hatOpeningFrom(pedal), dynamicsStalkTop(height),
                                     dynamicsStalkBottom(height));
        };
        return {at(0), at((core::kHatClosed + core::kHatHalfOpen) / 2), at(core::kMidiMax)};
    }
    const std::array<double, 3> at = dynamicsScaleYs(height);
    return {at.begin(), at.end()};
}

bool DynamicsLaneView::hasSelectionFilter() const noexcept {
    return document_ != nullptr && (document_->hasRollSelection() || document_->hasSelection());
}

bool DynamicsLaneView::dragTargetMatches(const VelocityStalk& stalk) const noexcept {
    if (!pressedStalk_) {
        return false;
    }
    return stalk.grace == pressedStalk_->grace && stalk.track == pressedStalk_->track &&
           stalk.staff == pressedStalk_->staff && stalk.measure == pressedStalk_->measure &&
           stalk.voice == pressedStalk_->voice && stalk.beat == pressedStalk_->beat &&
           stalk.noteIndex == pressedStalk_->noteIndex;
}

void DynamicsLaneView::invalidateGeometry() {
    geometryDirty_ = true;
    update();
}

void DynamicsLaneView::ensureGeometry() const {
    if (!geometryDirty_) {
        return;
    }
    geometryDirty_ = false;
    geometry_ = {};
    if (!hasSongAndSequence()) {
        return;
    }
    std::optional<std::pair<std::size_t, std::size_t>> selection;
    if (document_->hasSelection() && document_->selectionFirst() >= 0 &&
        document_->selectionLast() >= document_->selectionFirst()) {
        selection = std::pair{static_cast<std::size_t>(document_->selectionFirst()),
                              static_cast<std::size_t>(document_->selectionLast())};
    }
    geometry_ = dynamicsLaneGeometry(*played(), static_cast<std::size_t>(currentTrack()),
                                     document_->caret(), selection, document_->rollSelection());
    if (hatOpenings_) {
        showHatOpenings(geometry_);
    }
}

QString DynamicsLaneView::valueText(int value) const {
    if (!hatOpenings_) {
        return QString::number(value);
    }
    const int pedal = hatPedalFrom(value);
    return QStringLiteral("%1 · CC4 %2")
        .arg(drumSoundName(core::drumSound(core::hatStrokeAt(pedal)).name))
        .arg(pedal);
}

std::optional<std::size_t> DynamicsLaneView::markAt(double x) const {
    std::optional<std::size_t> found;
    double nearest = kMarkHitRadiusPx;
    for (std::size_t i = 0; i < geometry_.marks.size(); ++i) {
        const double dx = std::abs(static_cast<double>(geometry_.marks[i].x) - x);
        if (dx <= nearest) {
            nearest = dx;
            found = i;
        }
    }
    return found;
}

QString DynamicsLaneView::pointing() const {
    return hoveredStalk_   ? QStringLiteral("stalk")
           : hoveredWedge_ ? QStringLiteral("wedge")
           : hoveredMark_  ? QStringLiteral("mark")
                           : QString();
}

void DynamicsLaneView::updateHover() {
    if (!hovering_ || dragging_) {
        return;
    }
    ensureGeometry();
    std::optional<std::size_t> newWedge;
    std::optional<std::size_t> newMark;
    std::optional<std::size_t> newStalk;
    if (hoverPos_.y() <= kDynamicsMarkBand) {
        newWedge =
            hitHairpinWedge(geometry_.hairpins, hoverPos_.x(), hoverPos_.y(), kDynamicsMarkBand);
        newMark = newWedge ? std::nullopt : markAt(hoverPos_.x());
    } else {
        newStalk = hitVelocityStalk(geometry_.stalks, hoverPos_.x(), hoverPos_.y(), stalkTop(),
                                    stalkBottom());
    }
    // A mark pointed at looks the same: only its hint changes.
    const bool drawn = newWedge != hoveredWedge_ || newStalk != hoveredStalk_;
    if (drawn || newMark != hoveredMark_) {
        hoveredWedge_ = newWedge;
        hoveredStalk_ = newStalk;
        hoveredMark_ = newMark;
        if (drawn) {
            update();
        }
        emit pointingChanged();
    }
    if (hoveredStalk_) {
        const VelocityStalk& stalk = geometry_.stalks[*hoveredStalk_];
        setCursor(stalk.grace == 0 ? Qt::SizeVerCursor : Qt::PointingHandCursor);
    } else if (hoveredWedge_ || hoveredMark_) {
        setCursor(Qt::PointingHandCursor);
    } else {
        unsetCursor();
    }
}

void DynamicsLaneView::setDragging(bool dragging) {
    if (dragging != dragging_) {
        dragging_ = dragging;
        emit draggingChanged();
    }
}

void DynamicsLaneView::cancelDrag() {
    const bool hadState = dragging_ || pressedStalk_.has_value() || dragVelocity_.has_value() ||
                          lineDraft_.has_value();
    pressedSign_ = false;
    pressedStalk_.reset();
    lineDraft_.reset();
    dragVelocity_.reset();
    dragMoved_ = false;
    dragSelectionUpdatedOnPress_ = false;
    shiftPressedOnPress_ = false;
    setDragging(false);
    setKeepMouseGrab(false);
    unsetCursor();
    if (hadState) {
        update();
    }
}

void DynamicsLaneView::openContextAt(double x, double y) {
    ensureGeometry();
    if (!hasSongAndSequence()) {
        return;
    }
    const core::Song& song = *document_->song();
    const auto track = static_cast<std::size_t>(currentTrack());

    if (y <= kDynamicsMarkBand) {
        if (const std::optional<std::size_t> hitWedge =
                hitHairpinWedge(geometry_.hairpins, x, y, kDynamicsMarkBand)) {
            const HairpinWedge& wedge = geometry_.hairpins[*hitWedge];
            contextTarget_ = ContextTarget{
                .track = static_cast<std::uint32_t>(track),
                .staff = wedge.staff,
                .voice = wedge.voice,
                .measure = wedge.firstMeasure,
                .beat = wedge.firstBeat,
                .wedge = wedge,
                .onWedge = true,
            };
            const core::Caret atCaret{.track = track,
                                      .staff = wedge.staff,
                                      .measure = wedge.firstMeasure,
                                      .voice = wedge.voice,
                                      .beat = wedge.firstBeat,
                                      .string = 1};
            const int curDyn = static_cast<int>(core::dynamicAt(song, atCaret));
            emit contextMenuRequested(x, y, true, curDyn, static_cast<int>(wedge.kind), true,
                                      false);
            return;
        }
        if (const std::optional<std::size_t> hitMark = markAt(x)) {
            const DynamicMark& mark = geometry_.marks[*hitMark];
            contextTarget_ = ContextTarget{
                .track = static_cast<std::uint32_t>(track),
                .staff = mark.staff,
                .voice = mark.voice,
                .measure = mark.measure,
                .beat = mark.beat,
                .wedge = std::nullopt,
                .onWedge = false,
            };
            const int curHairpin =
                hairpinAtBeat(song, track, mark.staff, mark.measure, mark.voice, mark.beat);
            emit contextMenuRequested(x, y, true, static_cast<int>(mark.dynamic), curHairpin, false,
                                      false);
            return;
        }
    }

    if (const std::optional<std::size_t> hitStalk =
            hitVelocityStalk(geometry_.stalks, x, y, stalkTop(), stalkBottom())) {
        const VelocityStalk& stalk = geometry_.stalks[*hitStalk];
        const bool customVel = stalk.hasCustomVelocity();
        contextTarget_ = ContextTarget{
            .track = stalk.track,
            .staff = stalk.staff,
            .voice = stalk.voice,
            .measure = stalk.measure,
            .beat = stalk.beat,
            .noteIndex = stalk.noteIndex,
            .grace = stalk.grace,
            .hasCustomVelocity = customVel,
            .wedge = std::nullopt,
            .onWedge = false,
        };
        const int curHairpin =
            hairpinAtBeat(song, stalk.track, stalk.staff, stalk.measure, stalk.voice, stalk.beat);
        emit contextMenuRequested(x, y, true, static_cast<int>(stalk.dynamic), curHairpin, false,
                                  customVel);
        return;
    }

    contextTarget_.reset();
    emit contextMenuRequested(x, y, false, static_cast<int>(core::Dynamic::MF),
                              static_cast<int>(core::Hairpin::None), false, false);
}

void DynamicsLaneView::applyContextDynamic(int dynamic) {
    if (!contextTarget_ || document_ == nullptr) {
        return;
    }
    const ContextTarget target = *contextTarget_;
    document_->setDynamicAt(static_cast<int>(target.track), static_cast<int>(target.staff),
                            static_cast<int>(target.measure), static_cast<int>(target.voice),
                            static_cast<int>(target.beat), dynamic);
}

void DynamicsLaneView::applyContextHairpin(int hairpin) {
    if (!contextTarget_ || document_ == nullptr || !document_->song()) {
        return;
    }
    const ContextTarget target = *contextTarget_;
    if (target.onWedge && target.wedge) {
        const HairpinWedge& wedge = *target.wedge;
        document_->setHairpinRange(
            static_cast<int>(target.track), static_cast<int>(wedge.staff),
            static_cast<int>(wedge.voice), static_cast<int>(wedge.firstMeasure),
            static_cast<int>(wedge.firstBeat), static_cast<int>(wedge.lastMeasure),
            static_cast<int>(wedge.lastBeat), hairpin);
        return;
    }

    const core::Song& song = *document_->song();
    if (document_->hasSelection() && document_->selectionFirst() >= 0 &&
        document_->selectionLast() >= document_->selectionFirst()) {
        const auto selFirst = static_cast<std::size_t>(document_->selectionFirst());
        const auto selLast = static_cast<std::size_t>(document_->selectionLast());
        if (target.measure >= selFirst && target.measure <= selLast &&
            target.track < song.trackCount()) {
            const core::Track& trackObj = song.track(target.track);
            if (target.staff < trackObj.staffCount() && target.voice < core::Measure::kMaxVoices) {
                const core::Staff& staffObj = trackObj.staff(target.staff);
                if (staffObj.measureCount() > 0) {
                    const std::size_t limit = std::min(selLast, staffObj.measureCount() - 1);
                    std::optional<std::size_t> firstM;
                    std::optional<std::size_t> lastM;
                    std::size_t lastB = 0;
                    for (std::size_t m = selFirst; m <= limit; ++m) {
                        const std::vector<core::Beat>& beats =
                            staffObj.measure(m).voices[target.voice].beats;
                        if (!beats.empty()) {
                            if (!firstM) {
                                firstM = m;
                            }
                            lastM = m;
                            lastB = beats.size() - 1;
                        }
                    }
                    if (firstM && lastM) {
                        document_->setHairpinRange(
                            static_cast<int>(target.track), static_cast<int>(target.staff),
                            static_cast<int>(target.voice), static_cast<int>(*firstM), 0,
                            static_cast<int>(*lastM), static_cast<int>(lastB), hairpin);
                        return;
                    }
                }
            }
        }
    }

    document_->setHairpinRange(static_cast<int>(target.track), static_cast<int>(target.staff),
                               static_cast<int>(target.voice), static_cast<int>(target.measure),
                               static_cast<int>(target.beat), static_cast<int>(target.measure),
                               static_cast<int>(target.beat), hairpin);
}

void DynamicsLaneView::applyContextResetVelocity() {
    if (document_ == nullptr) {
        return;
    }
    if (hatOpenings_) {
        if (contextTarget_ && contextTarget_->noteIndex && contextTarget_->grace == 0) {
            document_->moveHatOpening(contextTarget_->ref(), -1);
        }
        return;
    }
    if (contextTarget_ && contextTarget_->noteIndex && contextTarget_->grace == 0) {
        const ContextTarget target = *contextTarget_;
        const core::RollNoteRef ref{.track = target.track,
                                    .staff = target.staff,
                                    .measure = target.measure,
                                    .voice = target.voice,
                                    .beat = target.beat,
                                    .note = *target.noteIndex};
        const auto& sel = document_->rollSelection();
        const bool inMultiRoll = sel.size() > 1 && std::ranges::find(sel, ref) != sel.end();
        if (target.hasCustomVelocity || inMultiRoll) {
            document_->resetNoteVelocityAt(
                static_cast<int>(target.track), static_cast<int>(target.staff),
                static_cast<int>(target.measure), static_cast<int>(target.voice),
                static_cast<int>(target.beat), static_cast<int>(*target.noteIndex));
            return;
        }
    }
    document_->resetSelectedVelocities();
}

int DynamicsLaneView::contextHatEnd() const {
    const core::Note* const note =
        document_ != nullptr && document_->song() && contextTarget_ && contextTarget_->noteIndex
            ? core::noteAt(*document_->song(), contextTarget_->ref())
            : nullptr;
    return note != nullptr && note->effects.hatPedal.moves() ? note->effects.hatPedal.to : -1;
}

void DynamicsLaneView::applyContextHatEnd(int pedal) {
    if (document_ != nullptr && contextTarget_ && contextTarget_->noteIndex &&
        contextTarget_->grace == 0) {
        document_->moveHatWhileItRings(contextTarget_->ref(), pedal);
    }
}

void DynamicsLaneView::geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) {
    LaneItem::geometryChange(newGeometry, oldGeometry);
    if (newGeometry.size() != oldGeometry.size()) {
        invalidateGeometry();
    }
}

void DynamicsLaneView::itemChange(ItemChange change, const ItemChangeData& value) {
    LaneItem::itemChange(change, value);
    if (change == ItemVisibleHasChanged && !value.boolValue) {
        hovering_ = false;
        if (hoveredStalk_ || hoveredWedge_) {
            update();
        }
        hoveredStalk_.reset();
        hoveredWedge_.reset();
        hoveredMark_.reset();
        cancelDrag();
    }
}

void DynamicsLaneView::focusInEvent(QFocusEvent* event) {
    LaneItem::focusInEvent(event);
    update();
}

void DynamicsLaneView::focusOutEvent(QFocusEvent* event) {
    LaneItem::focusOutEvent(event);
    update();
}

void DynamicsLaneView::hoverEnterEvent(QHoverEvent* event) {
    hovering_ = true;
    hoverPos_ = event->position();
    updateHover();
}

void DynamicsLaneView::hoverMoveEvent(QHoverEvent* event) {
    hovering_ = true;
    hoverPos_ = event->position();
    updateHover();
}

void DynamicsLaneView::hoverLeaveEvent(QHoverEvent* /*event*/) {
    hovering_ = false;
    hoverPos_ = {};
    const bool drawn = hoveredStalk_ || hoveredWedge_;
    const bool changed = drawn || hoveredMark_;
    hoveredStalk_.reset();
    hoveredWedge_.reset();
    hoveredMark_.reset();
    unsetCursor();
    if (changed) {
        emit pointingChanged();
        if (drawn) {
            update();
        }
    }
}

void DynamicsLaneView::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::RightButton) {
        takeByHand();
        if (dragging_ || pressedStalk_ || lineDraft_) {
            cancelDrag();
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
    if (!hasSongAndSequence()) {
        event->accept();
        return;
    }
    const double px = event->position().x();
    const double py = event->position().y();
    const double top = stalkTop();
    const double bottom = stalkBottom();
    const bool shift = (event->modifiers() & Qt::ShiftModifier) != 0;
    const std::optional<std::size_t> hit = hitVelocityStalk(geometry_.stalks, px, py, top, bottom);

    const auto beginLineDraft = [&](bool shiftPressed,
                                    const std::optional<VelocityStalk>& stalkOpt) {
        dragStartPos_ = event->position();
        dragMoved_ = false;
        dragSelectionUpdatedOnPress_ = false;
        shiftPressedOnPress_ = shiftPressed;
        hoverPos_ = event->position();
        const int v0 = dynamicsVelocityAtY(py, top, bottom);
        lineDraft_ = VelocityLineDraft{.x0 = px, .v0 = v0, .x1 = px, .v1 = v0};
        pressedStalk_ = stalkOpt;
        setKeepMouseGrab(true);
    };

    if (shift && py >= top && py <= height()) {
        std::optional<VelocityStalk> stalkOpt;
        if (hit && geometry_.stalks[*hit].grace == 0) {
            stalkOpt = geometry_.stalks[*hit];
        }
        beginLineDraft(true, stalkOpt);
        event->accept();
        return;
    }

    if (!hit) {
        if (py >= kDynamicsMarkBand && py <= height()) {
            beginLineDraft(false, std::nullopt);
        } else {
            pressedSign_ =
                hitHairpinWedge(geometry_.hairpins, px, py, kDynamicsMarkBand) || markAt(px);
        }
        event->accept();
        return;
    }

    const VelocityStalk hitStalk = geometry_.stalks[*hit];
    pressedStalk_ = hitStalk;
    lineDraft_.reset();
    dragStartPos_ = event->position();
    dragMoved_ = false;
    dragSelectionUpdatedOnPress_ = false;
    shiftPressedOnPress_ = false;
    hoverPos_ = event->position();
    if (hitStalk.grace == 0) {
        const bool ctrl = (event->modifiers() & Qt::ControlModifier) != 0;
        const core::RollNoteRef ref = hitStalk.ref();
        const auto& existing = document_->rollSelection();
        const bool alreadySelected = std::ranges::find(existing, ref) != existing.end();
        if (ctrl) {
            document_->selectRollNote(
                static_cast<int>(hitStalk.track), static_cast<int>(hitStalk.staff),
                static_cast<int>(hitStalk.measure), static_cast<int>(hitStalk.voice),
                static_cast<int>(hitStalk.beat), static_cast<int>(hitStalk.noteIndex), false, ctrl);
            dragSelectionUpdatedOnPress_ = true;
        } else if (!alreadySelected || existing.size() <= 1) {
            document_->selectRollNote(
                static_cast<int>(hitStalk.track), static_cast<int>(hitStalk.staff),
                static_cast<int>(hitStalk.measure), static_cast<int>(hitStalk.voice),
                static_cast<int>(hitStalk.beat), static_cast<int>(hitStalk.noteIndex), false,
                false);
            dragSelectionUpdatedOnPress_ = true;
        }
        dragVelocity_ = hitStalk.velocity;
        setKeepMouseGrab(true);
    }
    event->accept();
}

void DynamicsLaneView::mouseMoveEvent(QMouseEvent* event) {
    if (lineDraft_) {
        const double dx = event->position().x() - dragStartPos_.x();
        const double dy = event->position().y() - dragStartPos_.y();
        if (!dragMoved_ && std::hypot(dx, dy) >= kDragThresholdPx) {
            dragMoved_ = true;
            setDragging(true);
            setCursor(Qt::CrossCursor);
        }
        if (dragMoved_) {
            const double top = stalkTop();
            const double bottom = stalkBottom();
            hoverPos_ = event->position();
            lineDraft_->x1 = event->position().x();
            lineDraft_->v1 = dynamicsVelocityAtY(event->position().y(), top, bottom);
            update();
        }
        event->accept();
        return;
    }
    if (!pressedStalk_ || pressedStalk_->grace != 0) {
        LaneItem::mouseMoveEvent(event);
        return;
    }
    const double dx = event->position().x() - dragStartPos_.x();
    const double dy = event->position().y() - dragStartPos_.y();
    if (!dragMoved_ && std::hypot(dx, dy) >= kDragThresholdPx) {
        dragMoved_ = true;
        setDragging(true);
        setCursor(Qt::SizeVerCursor);
    }
    if (dragMoved_) {
        const double top = stalkTop();
        const double bottom = stalkBottom();
        const double clampedY = std::clamp(event->position().y(), top, bottom);
        hoverPos_ = event->position();
        dragVelocity_ = dynamicsVelocityAtY(clampedY, top, bottom);
        update();
    }
    event->accept();
}

void DynamicsLaneView::mouseReleaseEvent(QMouseEvent* event) {
    if (std::exchange(pressedSign_, false) && event->button() == Qt::LeftButton) {
        openContextAt(event->position().x(), event->position().y());
        event->accept();
        return;
    }
    if (event->button() != Qt::LeftButton || (!pressedStalk_ && !lineDraft_)) {
        LaneItem::mouseReleaseEvent(event);
        return;
    }
    setKeepMouseGrab(false);
    const std::optional<VelocityStalk> target = pressedStalk_;
    const std::optional<VelocityLineDraft> draft = lineDraft_;
    const bool didDrag = dragMoved_;
    const bool selectionUpdated = dragSelectionUpdatedOnPress_;
    const bool shiftPressed = shiftPressedOnPress_;
    const std::optional<int> wantedVel = dragVelocity_;
    pressedStalk_.reset();
    lineDraft_.reset();
    dragVelocity_.reset();
    dragMoved_ = false;
    dragSelectionUpdatedOnPress_ = false;
    shiftPressedOnPress_ = false;
    setDragging(false);
    unsetCursor();

    if (document_ != nullptr) {
        if (draft && didDrag) {
            ensureGeometry();
            const bool selectedOnly = hasSelectionFilter();
            std::vector<std::pair<core::RollNoteRef, int>> updates;
            updates.reserve(geometry_.stalks.size());
            for (const VelocityStalk& stalk : geometry_.stalks) {
                if (!lineAffectsStalk(stalk, *draft, selectedOnly)) {
                    continue;
                }
                const int vel = lineVelocityAt(static_cast<double>(stalk.x), draft->x0, draft->v0,
                                               draft->x1, draft->v1);
                updates.emplace_back(stalk.ref(), vel);
            }
            if (hatOpenings_) {
                document_->setRollHatOpenings(updates);
            } else if (selectedOnly) { // the line is for those notes alone
                document_->applyRollVelocities(updates, QStringLiteral("Draw velocity line"));
            } else {
                document_->drawVelocityLine(updates, draft->x1 < draft->x0 ? draft->v0 - draft->v1
                                                                           : draft->v1 - draft->v0);
            }
        } else if (target) {
            if (didDrag && target->grace == 0 && wantedVel) {
                if (*wantedVel == target->velocity) {
                    // Left as it was.
                } else if (hatOpenings_) {
                    document_->moveHatOpening(target->ref(), *wantedVel);
                } else {
                    document_->setRollNoteVelocity(
                        static_cast<int>(target->track), static_cast<int>(target->staff),
                        static_cast<int>(target->measure), static_cast<int>(target->voice),
                        static_cast<int>(target->beat), static_cast<int>(target->noteIndex),
                        *wantedVel);
                }
            } else if (!didDrag) {
                if (target->grace == 0) {
                    if (!selectionUpdated) {
                        document_->selectRollNote(
                            static_cast<int>(target->track), static_cast<int>(target->staff),
                            static_cast<int>(target->measure), static_cast<int>(target->voice),
                            static_cast<int>(target->beat), static_cast<int>(target->noteIndex),
                            shiftPressed, false);
                    }
                } else {
                    document_->caretToNote(
                        static_cast<int>(target->track), static_cast<int>(target->staff),
                        static_cast<int>(target->measure), static_cast<int>(target->voice),
                        static_cast<int>(target->beat), static_cast<int>(target->string));
                }
                takeByHand();
            }
        }
    }
    hoverPos_ = event->position();
    updateHover();
    update();
    event->accept();
}

void DynamicsLaneView::mouseUngrabEvent() {
    if (dragging_ || pressedStalk_ || lineDraft_ || pressedSign_) {
        cancelDrag();
    }
    LaneItem::mouseUngrabEvent();
}

void DynamicsLaneView::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Escape) {
        if (dragging_ || pressedStalk_ || lineDraft_) {
            cancelDrag();
            event->accept();
            return;
        }
    }
    if (dragging_) {
        LaneItem::keyPressEvent(event);
        return;
    }
    if (!hasSongAndSequence()) {
        LaneItem::keyPressEvent(event);
        return;
    }
    const core::Song& song = *document_->song();
    const core::Caret caret = document_->caret();

    if (hatOpenings_ && (event->key() == Qt::Key_Up || event->key() == Qt::Key_Down)) {
        document_->nudgeHatOpenings(event->key() == Qt::Key_Up ? kHatNudge : -kHatNudge);
        event->accept();
        return;
    }
    if (event->key() == Qt::Key_Up || event->key() == Qt::Key_Down) {
        if (caret.track < song.trackCount() && caret.voice < core::Measure::kMaxVoices) {
            const core::Track& trackObj = song.track(caret.track);
            if (caret.staff < trackObj.staffCount()) {
                const core::Staff& staffObj = trackObj.staff(caret.staff);
                if (caret.measure < staffObj.measureCount()) {
                    const std::size_t src = core::repeatSource(song, staffObj, caret.measure);
                    const std::vector<core::Beat>& beats =
                        staffObj.measure(src).voices[caret.voice].beats;
                    if (caret.beat < beats.size()) {
                        const core::Caret resolvedCaret{.track = caret.track,
                                                        .staff = caret.staff,
                                                        .measure = src,
                                                        .voice = caret.voice,
                                                        .beat = caret.beat,
                                                        .string = caret.string};
                        const int current = static_cast<int>(core::dynamicAt(song, resolvedCaret));
                        const int delta = event->key() == Qt::Key_Up ? 1 : -1;
                        const int next =
                            std::clamp(current + delta, static_cast<int>(core::Dynamic::PPP),
                                       static_cast<int>(core::Dynamic::FFF));
                        if (next != current) {
                            document_->setDynamicAt(
                                static_cast<int>(caret.track), static_cast<int>(caret.staff),
                                static_cast<int>(src), static_cast<int>(caret.voice),
                                static_cast<int>(caret.beat), next);
                        }
                        event->accept();
                        return;
                    }
                }
            }
        }
    } else if (event->key() == Qt::Key_Menu ||
               (event->key() == Qt::Key_F10 && (event->modifiers() & Qt::ShiftModifier))) {
        ensureGeometry();
        for (const VelocityStalk& stalk : geometry_.stalks) {
            if (stalk.atCaret) {
                const double sy = dynamicsVelocityY(stalk.velocity, stalkTop(), stalkBottom());
                openContextAt(static_cast<double>(stalk.x), sy);
                event->accept();
                return;
            }
        }
        openContextAt(width() * 0.5, height() * 0.5);
        event->accept();
        return;
    }

    LaneItem::keyPressEvent(event);
}

void DynamicsLaneView::paint(QPainter* painter) {
    dynamicsLanePaints.fetch_add(1);
    painter->setRenderHint(QPainter::Antialiasing, true);

    if (!hasSongAndSequence()) {
        emit painted();
        return;
    }
    ensureGeometry();

    const double top = stalkTop();
    const double bottom = stalkBottom();

    drawSelectionBand(painter);
    if (!hatOpenings_) {
        drawTopStrip(painter);
    }
    drawLevelGuides(painter, top, bottom);
    drawStalks(painter, top, bottom);
    drawDragPreview(painter, top, bottom);

    emit painted();
}

void DynamicsLaneView::drawSelectionBand(QPainter* painter) const {
    if (document_ == nullptr || !document_->hasSelection()) {
        return;
    }
    const int firstSel = document_->selectionFirst();
    const int lastSel = document_->selectionLast();
    const std::optional<PlayedTime> time = played();
    if (firstSel < 0 || lastSel < firstSel || !time) {
        return;
    }
    QColor band = accent_;
    band.setAlphaF(0.10f);
    for (const audio::PlayedMeasure& measure : time->measuresInView()) {
        if (static_cast<int>(measure.measure) >= firstSel &&
            static_cast<int>(measure.measure) <= lastSel) {
            const qreal x0 = std::max(0.0, time->x(measure.start));
            const qreal x1 = std::min(width(), time->x(measure.end));
            if (x1 > x0) {
                painter->fillRect(QRectF(x0, 0.0, x1 - x0, height()), band);
            }
        }
    }
}

void DynamicsLaneView::drawTopStrip(QPainter* painter) const {
    if (height() <= 2.0) {
        return;
    }
    const qreal bandH = std::min(height(), kDynamicsMarkBand);
    QColor stripTint = ink_;
    stripTint.setAlphaF(0.025f);
    painter->fillRect(QRectF(0.0, 0.0, width(), bandH), stripTint);

    if (height() > kDynamicsMarkBand + 1.0) {
        const qreal divY = std::floor(kDynamicsMarkBand) + 0.5;
        QColor divCol = lineColour_;
        divCol.setAlphaF(0.60f);
        painter->setPen(QPen(divCol, 1.0));
        painter->drawLine(QPointF(0.0, divY), QPointF(width(), divY));
    }

    QFont markFont = font_;
    markFont.setItalic(true);
    markFont.setBold(true);
    const int px = markFont.pixelSize() > 0 ? std::min(markFont.pixelSize(), 11) : 11;
    markFont.setPixelSize(px);
    const QFontMetricsF metrics(markFont);
    painter->setFont(markFont);

    struct MarkBox {
        qreal left = 0.0;
        qreal right = 0.0;
    };
    std::vector<MarkBox> boxes;
    boxes.reserve(geometry_.marks.size());

    qreal prevRight = -1e9;
    std::optional<core::Dynamic> prevDyn;
    qreal prevRawX = -1e9;

    painter->setPen(ink_);
    for (const DynamicMark& mark : geometry_.marks) {
        const qreal rawX = static_cast<qreal>(mark.x);
        if (prevDyn && *prevDyn == mark.dynamic && std::abs(rawX - prevRawX) < 2.0) {
            continue;
        }
        const QString text = dynamicLabel(mark.dynamic);
        const qreal textW = metrics.horizontalAdvance(text);
        qreal left = std::max(rawX - textW * 0.5, prevRight + 4.0);
        left = std::max(left, 2.0);
        if (left + textW > width() - 2.0) {
            left = std::max(prevRight + 4.0, width() - textW - 2.0);
        }
        if (left >= width() || left + textW <= 0.0) {
            continue;
        }
        painter->drawText(QRectF(left, 0.0, textW + 2.0, bandH), Qt::AlignLeft | Qt::AlignVCenter,
                          text);
        boxes.push_back({.left = left, .right = left + textW});
        prevRight = left + textW;
        prevDyn = mark.dynamic;
        prevRawX = rawX;
    }

    const qreal openHalf = std::min(4.5, std::max(2.0, (bandH - 6.0) * 0.5));
    const qreal midY = bandH * 0.5;
    painter->setBrush(Qt::NoBrush);
    for (std::size_t i = 0; i < geometry_.hairpins.size(); ++i) {
        const HairpinWedge& wedge = geometry_.hairpins[i];
        qreal wLeft = static_cast<qreal>(wedge.x0);
        qreal wRight = static_cast<qreal>(wedge.x1);
        if (!(wRight > wLeft)) {
            continue;
        }
        for (const MarkBox& mb : boxes) {
            if (mb.right + 4.0 <= wLeft || mb.left - 4.0 >= wRight) {
                continue;
            }
            const qreal markMid = 0.5 * (mb.left + mb.right);
            const qreal wedgeMid = 0.5 * (wLeft + wRight);
            if (markMid <= wedgeMid) {
                wLeft = std::max(wLeft, mb.right + 4.0);
            } else {
                wRight = std::min(wRight, mb.left - 4.0);
            }
        }
        const qreal span = wRight - wLeft;
        if (!(span > 2.0)) {
            continue;
        }
        const qreal drawLeft = std::clamp(wLeft, 0.0, width());
        const qreal drawRight = std::clamp(wRight, 0.0, width());
        if (!(drawRight > drawLeft + 1.0)) {
            continue;
        }
        const qreal t0 = std::clamp((drawLeft - wLeft) / span, 0.0, 1.0);
        const qreal t1 = std::clamp((drawRight - wLeft) / span, 0.0, 1.0);
        const bool cresc = wedge.kind == core::Hairpin::Crescendo;
        const qreal h0 = openHalf * (cresc ? t0 : (1.0 - t0));
        const qreal h1 = openHalf * (cresc ? t1 : (1.0 - t1));

        const bool hovered = !dragging_ && hoveredWedge_ && *hoveredWedge_ == i;
        QColor wedgeCol = hovered ? accent_ : inkSoft_;
        painter->setPen(QPen(wedgeCol, hovered ? 1.6 : 1.3, Qt::SolidLine, Qt::RoundCap));
        painter->drawLine(QPointF(drawLeft, midY - h0), QPointF(drawRight, midY - h1));
        painter->drawLine(QPointF(drawLeft, midY + h0), QPointF(drawRight, midY + h1));
    }
}

void DynamicsLaneView::drawLevelGuides(QPainter* painter, double top, double bottom) const {
    if (!(bottom > top)) {
        return;
    }
    const auto guide = [&](int value, float alpha) {
        QColor colour = lineColour_;
        colour.setAlphaF(alpha);
        drawDashes(painter, std::floor(dynamicsVelocityY(value, top, bottom)) + 0.5, colour);
    };
    if (hatOpenings_) { // above each line the score writes the next sign
        guide(hatOpeningFrom(core::kHatClosed), 0.55f);
        guide(hatOpeningFrom(core::kHatHalfOpen), 0.55f);
    } else {
        guide(core::dynamicVelocity(core::Dynamic::P), 0.35f);
        guide(core::dynamicVelocity(core::Dynamic::MF), 0.55f);
        guide(core::dynamicVelocity(core::Dynamic::F), 0.35f);
    }

    const qreal baseY = std::floor(bottom) + 0.5;
    QColor baseCol = lineColour_;
    baseCol.setAlphaF(0.45f);
    painter->setPen(QPen(baseCol, 1.0));
    painter->drawLine(QPointF(0.0, baseY), QPointF(width(), baseY));
}

void DynamicsLaneView::drawStalks(QPainter* painter, double top, double bottom) const {
    if (geometry_.stalks.empty() || !(bottom > top)) {
        return;
    }
    bool multiDrag = false;
    int dragDelta = 0;
    std::span<const core::RollNoteRef> rollSel;
    const bool linePreview = dragging_ && lineDraft_.has_value();
    const bool lineSelectedOnly = linePreview && hasSelectionFilter();
    if (dragging_ && dragVelocity_ && pressedStalk_ && pressedStalk_->grace == 0) {
        dragDelta = *dragVelocity_ - pressedStalk_->velocity;
        if (document_ != nullptr) {
            rollSel = document_->rollSelection();
            if (rollSel.size() > 1 && std::ranges::binary_search(rollSel, pressedStalk_->ref())) {
                multiDrag = true;
            }
        }
    }
    std::size_t apart = 0; // from one moment to the next, the notes of a chord being one
    for (std::size_t i = 1; i < geometry_.stalks.size(); ++i) {
        apart += geometry_.stalks[i].x > geometry_.stalks[i - 1].x ? 1U : 0U;
    }
    const bool crowded =
        static_cast<double>(geometry_.stalks.back().x - geometry_.stalks.front().x) <
        kCrowdedRoom * static_cast<double>(apart);
    for (std::size_t i = 0; i < geometry_.stalks.size(); ++i) {
        const VelocityStalk& stalk = geometry_.stalks[i];
        const bool isLineAffected =
            linePreview && lineAffectsStalk(stalk, *lineDraft_, lineSelectedOnly);
        const bool isAnchorDragged = dragging_ && dragVelocity_ && dragTargetMatches(stalk);
        const bool isMultiDragged =
            multiDrag && stalk.grace == 0 && std::ranges::binary_search(rollSel, stalk.ref());
        const bool isDragged = isAnchorDragged || isMultiDragged;
        int displayVel = stalk.velocity;
        if (isLineAffected) {
            displayVel = lineVelocityAt(static_cast<double>(stalk.x), lineDraft_->x0,
                                        lineDraft_->v0, lineDraft_->x1, lineDraft_->v1);
        } else if (isAnchorDragged && dragVelocity_) {
            displayVel = *dragVelocity_;
        } else if (isMultiDragged) {
            displayVel = core::clampVelocity(stalk.velocity + dragDelta);
        }
        const qreal sx = static_cast<qreal>(stalk.x);
        const qreal sy = dynamicsVelocityY(displayVel, top, bottom);
        const bool hovered = !dragging_ && hoveredStalk_ && *hoveredStalk_ == i;
        const bool active =
            stalk.atCaret || stalk.selected || hovered || isDragged || isLineAffected;

        QColor col = (stalk.atCaret || isDragged || isLineAffected) ? accent_ : hue_;
        if (!active) {
            col.setAlphaF(0.84f);
        }
        if (crowded && !stalk.atCaret && !hovered) {
            painter->setRenderHint(QPainter::Antialiasing, false);
            painter->fillRect(QRectF(sx - 1.0, sy, 2.0, bottom - sy),
                              stalk.selected ? accent_ : col);
            painter->setRenderHint(QPainter::Antialiasing, true);
            continue;
        }

        painter->setPen(QPen(col, active ? 2.2 : 1.6, Qt::SolidLine, Qt::RoundCap));
        painter->drawLine(QPointF(sx, bottom), QPointF(sx, sy));

        if (hatOpenings_ && stalk.hatTo >= 0) { // where the pedal goes as it rings
            painter->setPen(QPen(col, 1.3, Qt::DashLine, Qt::RoundCap));
            painter->drawLine(QPointF(sx, sy),
                              QPointF(static_cast<qreal>(stalk.end),
                                      dynamicsVelocityY(hatOpeningFrom(stalk.hatTo), top, bottom)));
        }

        const bool customHead = stalk.hasCustomVelocity() ||
                                (isDragged && displayVel != stalk.velocity) || isLineAffected;
        const qreal radius = active ? 4.0 : 3.0;
        const qreal diamondRadius = radius + 1.0;
        if (stalk.atCaret || isDragged || isLineAffected) {
            QColor halo = accent_;
            halo.setAlphaF(0.28f);
            painter->setPen(Qt::NoPen);
            painter->setBrush(halo);
            if (customHead) {
                const qreal hr = diamondRadius + 3.0;
                const QPolygonF poly({QPointF(sx, sy - hr), QPointF(sx + hr, sy),
                                      QPointF(sx, sy + hr), QPointF(sx - hr, sy)});
                painter->drawPolygon(poly);
            } else {
                painter->drawEllipse(QPointF(sx, sy), radius + 3.0, radius + 3.0);
            }
        } else if (stalk.selected) {
            QColor ring = accent_;
            ring.setAlphaF(0.60f);
            painter->setPen(QPen(ring, 1.2));
            painter->setBrush(Qt::NoBrush);
            if (customHead) {
                const qreal rr = diamondRadius + 2.2;
                const QPolygonF poly({QPointF(sx, sy - rr), QPointF(sx + rr, sy),
                                      QPointF(sx, sy + rr), QPointF(sx - rr, sy)});
                painter->drawPolygon(poly);
            } else {
                painter->drawEllipse(QPointF(sx, sy), radius + 2.0, radius + 2.0);
            }
        }

        if (const auto string = static_cast<qsizetype>(stalk.string);
            string > 0 && !stringHues_.isEmpty() && !stalk.atCaret && !isDragged &&
            !isLineAffected) {
            col = stringHues_.at(std::min(string, stringHues_.size()) - 1).value<QColor>();
        }
        if (stalk.ghostNote) {
            painter->setPen(QPen(col, 1.5));
            painter->setBrush(surface_);
        } else if (customHead) {
            painter->setPen(QPen(ink_, 1.15));
            painter->setBrush(col);
        } else {
            painter->setPen(QPen(surface_, 1.0));
            painter->setBrush(col);
        }
        if (customHead) {
            const QPolygonF poly({QPointF(sx, sy - diamondRadius), QPointF(sx + diamondRadius, sy),
                                  QPointF(sx, sy + diamondRadius),
                                  QPointF(sx - diamondRadius, sy)});
            painter->drawPolygon(poly);
        } else {
            painter->drawEllipse(QPointF(sx, sy), radius, radius);
        }

        if (stalk.accent != core::Accent::None) {
            const qreal cy = std::max(kDynamicsMarkBand + 3.5, sy - (active ? 8.5 : 7.5));
            painter->setPen(QPen(col, 1.3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            painter->setBrush(Qt::NoBrush);
            if (stalk.accent == core::Accent::Accent) {
                const QPolygonF chevron({QPointF(sx - 3.0, cy - 2.0), QPointF(sx + 3.0, cy),
                                         QPointF(sx - 3.0, cy + 2.0)});
                painter->drawPolyline(chevron);
            } else if (stalk.accent == core::Accent::Marcato) {
                const QPolygonF chevron({QPointF(sx - 3.0, cy + 2.0), QPointF(sx, cy - 2.2),
                                         QPointF(sx + 3.0, cy + 2.0)});
                painter->drawPolyline(chevron);
            }
        }
    }
}

void DynamicsLaneView::drawDragPreview(QPainter* painter, double top, double bottom) const {
    if (!dragging_ || !(bottom > top)) {
        return;
    }
    if (lineDraft_) {
        const qreal y0 = dynamicsVelocityY(lineDraft_->v0, top, bottom);
        const qreal y1 = dynamicsVelocityY(lineDraft_->v1, top, bottom);
        QColor lineCol = accent_;
        lineCol.setAlphaF(0.90f);
        painter->setPen(QPen(lineCol, 1.5, Qt::DashLine, Qt::RoundCap));
        painter->drawLine(QPointF(lineDraft_->x0, y0), QPointF(lineDraft_->x1, y1));

        painter->setPen(QPen(surface_, 1.0));
        painter->setBrush(accent_);
        painter->drawEllipse(QPointF(lineDraft_->x0, y0), 3.0, 3.0);
        painter->drawEllipse(QPointF(lineDraft_->x1, y1), 3.0, 3.0);

        const bool dragRight = lineDraft_->x1 >= lineDraft_->x0;
        drawVelocityPill(painter, font_, accent_, surface_, ink_, width(), height(), lineDraft_->x0,
                         y0, valueText(lineDraft_->v0), dragRight);
        drawVelocityPill(painter, font_, accent_, surface_, ink_, width(), height(), lineDraft_->x1,
                         y1, valueText(lineDraft_->v1), !dragRight);
        return;
    }
    if (!dragVelocity_) {
        return;
    }
    const int previewVel = *dragVelocity_;
    const qreal previewY = dynamicsVelocityY(previewVel, top, bottom);

    QColor lineCol = accent_;
    lineCol.setAlphaF(0.85f);
    painter->setPen(QPen(lineCol, 1.25, Qt::DashLine));
    painter->drawLine(QPointF(0.0, previewY), QPointF(width(), previewY));

    const qreal anchorX = pressedStalk_ ? static_cast<qreal>(pressedStalk_->x) : hoverPos_.x();
    drawVelocityPill(painter, font_, accent_, surface_, ink_, width(), height(), anchorX, previewY,
                     valueText(previewVel), false);
}

} // namespace ghostnote::app
