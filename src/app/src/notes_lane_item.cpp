// SPDX-License-Identifier: AGPL-3.0-or-later
#include "notes_lane_item.hpp"

#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/piano_roll.hpp>
#include <ghostnote/core/song.hpp>

#include "score_document.hpp"
#include <QCursor>
#include <QFocusEvent>
#include <QFontMetricsF>
#include <QHoverEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QPolygonF>
#include <QRectF>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <ranges>
#include <span>
#include <utility>

namespace ghostnote::app {

namespace {

std::atomic<int> notesLanePaints{0};
std::atomic<int> pitchHeaderPaints{0};

constexpr double kMinRowHeight = 6.0;
constexpr double kDefaultFontHeightPad = 2.0;
constexpr double kDragThresholdPx = 3.0;
constexpr double kWrittenSnapRadiusPx = 4.0;
constexpr int kPlayedTickNudge = core::NoteTiming::kTicksPerWhole / 64;

double ticksPerPixelForBar(const audio::Sequence& seq, const core::Song& song,
                           const TimeWindow& win, const NoteBar& bar) noexcept {
    const std::span<const audio::PlayedMeasure> played = seq.measures();
    const double speed = seq.speed();
    if (played.empty() || !(speed > 0.0) || !(win.pixelsPerSecond > 0.0)) {
        return 0.0;
    }
    const audio::PlayedMeasure* pm = nullptr;
    const double probeSec = win.seconds(static_cast<double>(bar.writtenX)) / speed;
    const std::size_t idx = seq.playedMeasureAt(probeSec);
    if (idx < played.size() && played[idx].measure < song.measureCount()) {
        pm = &played[idx];
    }
    if (pm == nullptr) {
        for (const audio::PlayedMeasure& cand : played) {
            if (cand.measure == bar.measure && cand.measure < song.measureCount()) {
                pm = &cand;
                break;
            }
        }
    }
    if (pm == nullptr) {
        for (const audio::PlayedMeasure& cand : played) {
            if (cand.measure < song.measureCount()) {
                pm = &cand;
                break;
            }
        }
    }
    if (pm == nullptr) {
        return 0.0;
    }
    const double measureSeconds = (pm->end - pm->start) * speed;
    const double measurePixels = measureSeconds * win.pixelsPerSecond;
    if (!(measureSeconds > 0.0) || !(measurePixels > 0.0)) {
        return 0.0;
    }
    const core::Fraction measureLength =
        song.measureHeader(pm->measure).timeSignature.measureLength();
    return (measureLength.toDouble() * static_cast<double>(core::NoteTiming::kTicksPerWhole)) /
           measurePixels;
}

core::NoteTiming rollNoteTimingAt(const core::Song& song, const core::RollNoteRef& ref) noexcept {
    if (ref.track >= song.trackCount() || ref.voice >= core::Measure::kMaxVoices) {
        return {};
    }
    const core::Track& tr = song.track(ref.track);
    if (ref.staff >= tr.staffCount()) {
        return {};
    }
    const core::Staff& st = tr.staff(ref.staff);
    if (ref.measure >= st.measureCount()) {
        return {};
    }
    const std::size_t srcM = core::repeatSource(song, st, ref.measure);
    if (srcM >= st.measureCount()) {
        return {};
    }
    const core::Voice& vo = st.measure(srcM).voices[ref.voice];
    if (ref.beat >= vo.beats.size() || ref.note >= vo.beats[ref.beat].notes.size()) {
        return {};
    }
    std::size_t curM = srcM;
    std::size_t curB = ref.beat;
    std::size_t curN = ref.note;
    const core::Note& startNote = vo.beats[curB].notes[curN];
    const int midi = startNote.pitch.midiNumber();
    const bool hasStr = startNote.position.has_value();
    const int str = hasStr ? startNote.position->string : 0;
    for (int guard = 0; guard < 1024; ++guard) {
        const core::Note& cur = st.measure(curM).voices[ref.voice].beats[curB].notes[curN];
        if (!cur.effects.tiedFromPrevious) {
            return cur.effects.timing;
        }
        std::size_t pm = curM;
        std::size_t pb = 0;
        if (curB > 0) {
            pb = curB - 1;
        } else if (pm > 0) {
            const core::Voice& prevVoice = st.measure(pm - 1).voices[ref.voice];
            if (prevVoice.isEmpty() ||
                prevVoice.length() != song.measureHeader(pm - 1).timeSignature.measureLength()) {
                return {};
            }
            --pm;
            pb = prevVoice.beats.size() - 1;
        } else {
            return {};
        }
        const core::Beat& prevBeat = st.measure(pm).voices[ref.voice].beats[pb];
        std::optional<std::size_t> matched;
        for (std::size_t ni = 0; ni < prevBeat.notes.size(); ++ni) {
            const core::Note& cand = prevBeat.notes[ni];
            if (cand.pitch.midiNumber() == midi &&
                (!hasStr || !cand.position || cand.position->string == str)) {
                matched = ni;
                break;
            }
        }
        if (!matched) {
            return {};
        }
        curM = pm;
        curB = pb;
        curN = *matched;
    }
    return {};
}

core::Fraction writtenOffsetOfBar(const core::Song& song, const NoteBar& bar) noexcept {
    if (bar.track >= song.trackCount() || bar.voice >= core::Measure::kMaxVoices) {
        return {};
    }
    const core::Track& tr = song.track(bar.track);
    if (bar.staff >= tr.staffCount()) {
        return {};
    }
    const core::Staff& st = tr.staff(bar.staff);
    if (bar.sourceMeasure >= st.measureCount()) {
        return {};
    }
    const core::Voice& vo = st.measure(bar.sourceMeasure).voices[bar.voice];
    return bar.beat < vo.beats.size() ? vo.startOf(bar.beat) : core::Fraction{};
}

core::Fraction songWrittenPos(const core::Song& song, std::size_t measure,
                              const core::Fraction& offset) noexcept {
    core::Fraction total;
    const std::size_t limit = std::min(measure, song.measureCount());
    for (std::size_t m = 0; m < limit; ++m) {
        total += song.measureHeader(m).timeSignature.measureLength();
    }
    return total + offset;
}

double xForSourceMeasureOffset(const audio::Sequence& sequence, const core::Song& song,
                               const TimeWindow& window, std::size_t sourceMeasure,
                               const core::Fraction& offset,
                               std::size_t preferredPlayedMeasure) noexcept {
    const std::span<const audio::PlayedMeasure> played = sequence.measures();
    const double speed = sequence.speed();
    if (played.empty() || !(speed > 0.0) || sourceMeasure >= song.measureCount()) {
        return 0.0;
    }
    const core::Fraction measLen = song.measureHeader(sourceMeasure).timeSignature.measureLength();
    const double share =
        measLen > core::Fraction{} ? std::clamp((offset / measLen).toDouble(), 0.0, 1.0) : 0.0;
    for (const audio::PlayedMeasure& pm : played) {
        if (pm.measure == preferredPlayedMeasure) {
            const double sec = pm.start + share * (pm.end - pm.start);
            return window.x(sec * speed);
        }
    }
    for (const audio::PlayedMeasure& pm : played) {
        if (pm.measure == sourceMeasure) {
            const double sec = pm.start + share * (pm.end - pm.start);
            return window.x(sec * speed);
        }
    }
    return 0.0;
}

int resolvedCaretString(const core::Song& song, const NoteBar& bar) noexcept {
    int stringArg = static_cast<int>(bar.string);
    if (stringArg <= 0) {
        stringArg = 1;
        if (bar.track < song.trackCount() &&
            song.track(bar.track).instrument().kind == core::InstrumentKind::Percussion) {
            const auto pieces = core::drumPieces();
            const auto found = std::ranges::find(pieces, bar.key, &core::DrumPiece::key);
            if (found != pieces.end()) {
                stringArg = static_cast<int>(found - pieces.begin()) + 1;
            }
        }
    }
    return stringArg;
}

QFont fittedFont(QFont base, double rowHeight) {
    const int maxPx = std::max(8, static_cast<int>(std::floor(rowHeight - kDefaultFontHeightPad)));
    if (base.pixelSize() > 0) {
        base.setPixelSize(std::min(base.pixelSize(), maxPx));
    } else if (base.pointSizeF() > 0.0) {
        base.setPixelSize(std::min(static_cast<int>(std::lround(base.pointSizeF())), maxPx));
    } else {
        base.setPixelSize(std::min(11, maxPx));
    }
    return base;
}

QColor textOnHue(const QColor& hue) noexcept {
    return hue.lightnessF() > 0.52f ? QColor(0x14, 0x12, 0x10) : QColor(Qt::white);
}

QColor barAdjustedHue(const QColor& hue, const NoteBar& bar) {
    const float satScale = bar.deadNote ? 0.40f : (bar.palmMute ? 0.65f : 1.0f);
    if (satScale < 1.0f && hue.hslHueF() >= 0.0f) {
        return QColor::fromHslF(hue.hslHueF(), hue.hslSaturationF() * satScale, hue.lightnessF(),
                                hue.alphaF());
    }
    return hue;
}

QPainterPath rightRoundedPath(const QRectF& rect, qreal radius, bool close) {
    const qreal r = std::min({radius, rect.width() * 0.5, rect.height() * 0.5});
    QPainterPath path;
    path.moveTo(rect.left(), rect.top());
    path.lineTo(rect.right() - r, rect.top());
    if (r > 0.0) {
        path.quadTo(QPointF(rect.right(), rect.top()), QPointF(rect.right(), rect.top() + r));
        path.lineTo(rect.right(), rect.bottom() - r);
        path.quadTo(QPointF(rect.right(), rect.bottom()), QPointF(rect.right() - r, rect.bottom()));
    } else {
        path.lineTo(rect.right(), rect.bottom());
    }
    path.lineTo(rect.left(), rect.bottom());
    if (close) {
        path.closeSubpath();
    }
    return path;
}

QPainterPath barShapePath(const QRectF& rect, qreal radius, bool squareLeft) {
    if (squareLeft) {
        return rightRoundedPath(rect, radius, true);
    }
    QPainterPath path;
    path.addRoundedRect(rect, radius, radius);
    return path;
}

void drawLegatoBarBorder(QPainter* painter, const QRectF& rect, qreal radius, const QPen& pen) {
    painter->setBrush(Qt::NoBrush);
    painter->setPen(pen);
    painter->drawPath(rightRoundedPath(rect, radius, false));

    QPen leftPen = pen;
    QColor leftCol = pen.color();
    leftCol.setAlphaF(leftCol.alphaF() * 0.45f);
    leftPen.setColor(leftCol);
    leftPen.setStyle(Qt::DashLine);
    painter->setPen(leftPen);
    painter->drawLine(QPointF(rect.left(), rect.top() + 0.5),
                      QPointF(rect.left(), rect.bottom() - 0.5));
}

} // namespace

// ---- NotesLaneView ----------------------------------------------------------

NotesLaneView::NotesLaneView(QQuickItem* parent) : QQuickPaintedItem(parent) {
    setAntialiasing(true);
    setClip(true);
    setAcceptedMouseButtons(Qt::LeftButton | Qt::RightButton);
    setAcceptHoverEvents(true);
}

void NotesLaneView::setAxis(TimeAxis* axis) {
    if (axis == axis_) {
        return;
    }
    if (axis_ != nullptr) {
        disconnect(axis_, nullptr, this, nullptr);
    }
    axis_ = axis;
    cachedSequence_.reset();
    maxNoteDur_ = 0.0;
    if (axis_ != nullptr) {
        connect(axis_, &TimeAxis::viewChanged, this, &NotesLaneView::invalidateGeometry);
        connect(axis_, &TimeAxis::timeChanged, this, [this] {
            cachedSequence_.reset();
            invalidateRows();
        });
    }
    invalidateRows();
    emit axisChanged();
}

void NotesLaneView::setDocument(ScoreDocument* document) {
    if (document == document_) {
        return;
    }
    if (document_ != nullptr) {
        disconnect(document_, nullptr, this, nullptr);
    }
    document_ = document;
    lastCaretTrack_ = currentTrack();
    lastKey_ = currentKey();
    if (document_ != nullptr) {
        connect(document_, &ScoreDocument::songChanged, this, [this] {
            lastCaretTrack_ = currentTrack();
            lastKey_ = currentKey();
            invalidateRows();
        });
        connect(document_, &ScoreDocument::trackChanged, this, [this] {
            const int trackNow = currentTrack();
            const core::KeySignature keyNow = currentKey();
            if (trackNow != lastCaretTrack_ || keyNow != lastKey_) {
                lastCaretTrack_ = trackNow;
                lastKey_ = keyNow;
                invalidateRows();
            }
        });
        connect(document_, &ScoreDocument::caretChanged, this, [this] {
            const int trackNow = currentTrack();
            const core::KeySignature keyNow = currentKey();
            if (trackNow != lastCaretTrack_ || keyNow != lastKey_) {
                lastCaretTrack_ = trackNow;
                lastKey_ = keyNow;
                invalidateRows();
            } else {
                invalidateGeometry();
            }
        });
        connect(document_, &ScoreDocument::selectionChanged, this,
                &NotesLaneView::invalidateGeometry);
    }
    invalidateRows();
    emit documentChanged();
}

void NotesLaneView::setFolded(bool folded) {
    if (folded == folded_) {
        return;
    }
    folded_ = folded;
    pendingCentre_ = true;
    invalidateRows();
    emit foldedChanged();
}

void NotesLaneView::setPlayedMode(bool played) {
    if (played == playedMode_) {
        return;
    }
    playedMode_ = played;
    cancelDrag();
    if (isVisible()) {
        update();
    }
    updateHover();
    emit playedModeChanged();
}

void NotesLaneView::setRowHeight(double rowHeight) {
    if (!std::isfinite(rowHeight)) {
        return;
    }
    const double clamped = std::max(kMinRowHeight, rowHeight);
    if (clamped == rowHeight_) {
        return;
    }
    rowHeight_ = clamped;
    clampScrollY();
    invalidateGeometry();
    emit rowHeightChanged();
    emit scrollRangeChanged();
}

void NotesLaneView::setScrollY(double scrollY) {
    if (!std::isfinite(scrollY)) {
        return;
    }
    pendingCentre_ = false;
    const double clamped = std::clamp(scrollY, 0.0, maxScrollY());
    if (clamped == scrollY_) {
        return;
    }
    scrollY_ = clamped;
    if (hovering_) {
        updateHover();
    }
    if (isVisible()) {
        update();
    }
    emit scrollYChanged();
}

double NotesLaneView::maxScrollY() const noexcept {
    return std::max(0.0, contentHeight() - height());
}

double NotesLaneView::contentHeight() const noexcept {
    return static_cast<double>(rows_.size()) * rowHeight_;
}

bool NotesLaneView::percussion() const noexcept {
    return !rows_.empty() && rows_.front().drum;
}

void NotesLaneView::setTrackHues(const QVariantList& trackHues) {
    if (trackHues != trackHues_) {
        trackHues_ = trackHues;
        if (isVisible()) {
            update();
        }
        emit coloursChanged();
    }
}

void NotesLaneView::setSurface(const QColor& colour) {
    if (colour != surface_) {
        surface_ = colour;
        if (isVisible()) {
            update();
        }
        emit coloursChanged();
    }
}

void NotesLaneView::setLineColour(const QColor& colour) {
    if (colour != lineColour_) {
        lineColour_ = colour;
        if (isVisible()) {
            update();
        }
        emit coloursChanged();
    }
}

void NotesLaneView::setInk(const QColor& colour) {
    if (colour != ink_) {
        ink_ = colour;
        if (isVisible()) {
            update();
        }
        emit coloursChanged();
    }
}

void NotesLaneView::setAccent(const QColor& colour) {
    if (colour != accent_) {
        accent_ = colour;
        if (isVisible()) {
            update();
        }
        emit coloursChanged();
    }
}

void NotesLaneView::setKeyShade(const QColor& colour) {
    if (colour != keyShade_) {
        keyShade_ = colour;
        if (isVisible()) {
            update();
        }
        emit coloursChanged();
    }
}

void NotesLaneView::setFont(const QFont& font) {
    if (font != font_) {
        font_ = font;
        if (isVisible()) {
            update();
        }
        emit coloursChanged();
    }
}

void NotesLaneView::setDimInactiveVoices(bool dim) {
    if (dim == dimInactiveVoices_) {
        return;
    }
    dimInactiveVoices_ = dim;
    if (isVisible()) {
        update();
    }
    emit dimInactiveVoicesChanged();
}

int NotesLaneView::paints() {
    return notesLanePaints.load();
}

bool NotesLaneView::hasSongAndSequence() const noexcept {
    return axis_ != nullptr && document_ != nullptr && axis_->sequence() && document_->song() &&
           currentTrack() >= 0 &&
           static_cast<std::size_t>(currentTrack()) < document_->song()->trackCount();
}

TimeWindow NotesLaneView::timeWindow() const noexcept {
    if (axis_ == nullptr) {
        return {};
    }
    return {.start = axis_->start(), .pixelsPerSecond = axis_->pixelsPerSecond(), .width = width()};
}

int NotesLaneView::currentTrack() const noexcept {
    return document_ != nullptr ? document_->caretTrack() : -1;
}

core::KeySignature NotesLaneView::currentKey() const {
    if (document_ == nullptr || !document_->song()) {
        return {};
    }
    const core::Song& song = *document_->song();
    const core::Caret caret = document_->caret();
    if (caret.measure >= song.measureCount()) {
        return {};
    }
    return song.measureHeader(caret.measure).keySignature;
}

QColor NotesLaneView::hueForTrack(std::uint32_t track) const {
    if (!trackHues_.isEmpty()) {
        const auto idx =
            static_cast<qsizetype>(track % static_cast<std::uint32_t>(trackHues_.size()));
        const QColor colour = trackHues_.at(idx).value<QColor>();
        if (colour.isValid()) {
            return colour;
        }
    }
    return accent_.isValid() ? accent_ : QColor(0x17, 0x8f, 0x86);
}

std::optional<int> NotesLaneView::caretFocusKey() const {
    if (document_ == nullptr || !document_->song()) {
        return std::nullopt;
    }
    const core::Song& song = *document_->song();
    const core::Caret caret = document_->caret();
    if (caret.track >= song.trackCount()) {
        return std::nullopt;
    }
    const core::Track& trackObj = song.track(caret.track);
    if (caret.staff >= trackObj.staffCount() || caret.measure >= song.measureCount() ||
        caret.voice >= core::Measure::kMaxVoices) {
        return std::nullopt;
    }
    const core::Staff& staffObj = trackObj.staff(caret.staff);
    if (caret.measure >= staffObj.measureCount()) {
        return std::nullopt;
    }
    if (staffObj.clef() == core::Clef::Percussion) {
        const auto pieces = core::drumPieces();
        if (caret.string >= 1 && caret.string <= static_cast<int>(pieces.size())) {
            const int key = pieces[static_cast<std::size_t>(caret.string - 1)].key;
            if (std::ranges::any_of(rows_, [key](const PitchRow& row) { return row.key == key; })) {
                return key;
            }
        }
    }
    const core::Voice& voiceObj =
        staffObj.measure(core::repeatSource(song, staffObj, caret.measure)).voices[caret.voice];
    if (caret.beat >= voiceObj.beats.size()) {
        return std::nullopt;
    }
    const core::Beat& beatObj = voiceObj.beats[caret.beat];
    if (beatObj.notes.empty()) {
        return std::nullopt;
    }
    if (staffObj.isFretted()) {
        for (const core::Note& note : beatObj.notes) {
            if (note.position && note.position->string == caret.string) {
                return note.pitch.midiNumber();
            }
        }
    }
    return beatObj.notes.front().pitch.midiNumber();
}

void NotesLaneView::invalidateRows() {
    rowsDirty_ = true;
    geometryDirty_ = true;
    if (!isVisible()) {
        return;
    }
    ensureRows();
    update();
}

void NotesLaneView::invalidateGeometry() {
    geometryDirty_ = true;
    if (isVisible()) {
        update();
    }
}

void NotesLaneView::ensureRows() {
    if (!rowsDirty_) {
        return;
    }
    rowsDirty_ = false;
    std::vector<PitchRow> nextRows;
    if (hasSongAndSequence()) {
        const auto track = static_cast<std::size_t>(currentTrack());
        nextRows =
            notesLaneRows(*axis_->sequence(), *document_->song(), track, currentKey(), folded_);
    }
    const bool changed = nextRows != rows_;
    if (changed) {
        rows_ = std::move(nextRows);
        emit rowsChanged();
        emit scrollRangeChanged();
    }
    if (pendingCentre_ && !rows_.empty() && height() > 0.0 && hasSongAndSequence()) {
        pendingCentre_ = false;
        const auto track = static_cast<std::size_t>(currentTrack());
        const double target = notesLaneInitialScrollY(rows_, rowHeight_, height(), caretFocusKey(),
                                                      *axis_->sequence(), track);
        if (target != scrollY_) {
            scrollY_ = target;
            emit scrollYChanged();
        }
    } else {
        clampScrollY();
    }
    geometryDirty_ = true;
}

void NotesLaneView::ensureGeometry() {
    ensureRows();
    if (!geometryDirty_) {
        return;
    }
    geometryDirty_ = false;
    geometry_ = NotesLaneGeometry{};
    if (!hasSongAndSequence() || rows_.empty() || !(width() > 0.0) || !(height() > 0.0)) {
        return;
    }
    const std::shared_ptr<const audio::Sequence>& seq = axis_->sequence();
    if (seq != cachedSequence_) {
        cachedSequence_ = seq;
        maxNoteDur_ = maxNoteDuration(*seq);
    }
    std::optional<std::pair<std::size_t, std::size_t>> selection;
    if (document_->hasSelection() && document_->selectionFirst() >= 0 &&
        document_->selectionLast() >= document_->selectionFirst()) {
        selection = std::pair{static_cast<std::size_t>(document_->selectionFirst()),
                              static_cast<std::size_t>(document_->selectionLast())};
    }
    // Keep all rows in un-scrolled content coordinates so vertical scrolling
    // only translates by `-scrollY_` at paint time without recomputing `pitchLine()`.
    const NotesLaneDrag* activeDrag = (drag_.pressed && drag_.moved) ? &drag_.preview : nullptr;
    geometry_ =
        notesLaneGeometry(*seq, *document_->song(), static_cast<std::size_t>(currentTrack()),
                          document_->caret(), selection, rows_, timeWindow(), rowHeight_, 0.0,
                          contentHeight(), maxNoteDur_, document_->rollSelection(), activeDrag);
}

void NotesLaneView::clampScrollY() {
    const double clamped = std::clamp(scrollY_, 0.0, maxScrollY());
    if (clamped != scrollY_) {
        scrollY_ = clamped;
        if (hovering_) {
            updateHover();
        }
        if (isVisible()) {
            update();
        }
        emit scrollYChanged();
    }
}

void NotesLaneView::centreOnCaret() {
    if (!isVisible()) {
        pendingCentre_ = true;
        return;
    }
    ensureRows();
    if (!hasSongAndSequence() || rows_.empty() || !(height() > 0.0)) {
        pendingCentre_ = true;
        return;
    }
    pendingCentre_ = false;
    const auto track = static_cast<std::size_t>(currentTrack());
    setScrollY(notesLaneInitialScrollY(rows_, rowHeight_, height(), caretFocusKey(),
                                       *axis_->sequence(), track));
}

void NotesLaneView::scrollVerticalBy(double deltaY) {
    if (!std::isfinite(deltaY)) {
        return;
    }
    setScrollY(scrollY_ + deltaY);
}

void NotesLaneView::updateHover() {
    if (drag_.pressed && drag_.moved) {
        setCursor(drag_.zone == NoteBarHitZone::RightEdge ? Qt::SizeHorCursor
                                                          : Qt::ClosedHandCursor);
        return;
    }
    if (!hovering_) {
        return;
    }
    ensureGeometry();
    const std::optional<std::pair<std::size_t, NoteBarHitZone>> hit =
        hitNoteBarZone(geometry_.bars, hoverPos_.x(), hoverPos_.y(), rowHeight_, scrollY_);
    const std::optional<std::size_t> idx = hit ? std::optional{hit->first} : std::nullopt;
    if (idx != hoveredIndex_) {
        hoveredIndex_ = idx;
        update();
    }
    if (!hit) {
        unsetCursor();
    } else if (geometry_.bars[hit->first].ghost) {
        setCursor(Qt::PointingHandCursor);
    } else if (hit->second == NoteBarHitZone::RightEdge) {
        setCursor(Qt::SizeHorCursor);
    } else {
        setCursor(Qt::OpenHandCursor);
    }
}

void NotesLaneView::cancelDrag() {
    const bool hadDrag = drag_.pressed || drag_.moved;
    if (drag_.pressed) {
        setKeepMouseGrab(false);
    }
    drag_ = DragState{};
    if (hadDrag) {
        invalidateGeometry();
        if (isVisible()) {
            update();
        }
        updateHover();
    }
}

core::Fraction NotesLaneView::currentGridStep() const noexcept {
    if (!hasSongAndSequence()) {
        return core::Fraction(1, 4);
    }
    const core::Song& song = *document_->song();
    std::size_t m = document_->caret().measure;
    if (!document_->rollSelection().empty()) {
        m = document_->rollSelection().front().measure;
    }
    if (m >= song.measureCount()) {
        m = 0;
    }
    if (document_->caretTrack() >= 0 &&
        static_cast<std::size_t>(document_->caretTrack()) < song.trackCount()) {
        const auto ct = static_cast<std::size_t>(document_->caretTrack());
        const std::size_t st = document_->caret().staff;
        if (st < song.track(ct).staffCount() && m < song.track(ct).staff(st).measureCount()) {
            m = core::repeatSource(song, song.track(ct).staff(st), m);
        }
    }
    const core::Fraction step = notesLaneSnapStep(*axis_->sequence(), song, m, timeWindow());
    return step > core::Fraction{} ? step : core::Fraction(1, 4);
}

void NotesLaneView::ensureFocusedRowVisible() {
    if (!hasSongAndSequence() || rows_.empty() || !(rowHeight_ > 0.0) || !(height() > 0.0)) {
        return;
    }
    const std::optional<int> key = caretFocusKey();
    if (!key) {
        return;
    }
    for (std::size_t r = 0; r < rows_.size(); ++r) {
        if (rows_[r].key == *key) {
            const double top = static_cast<double>(r) * rowHeight_;
            const double bottom = top + rowHeight_;
            if (top < scrollY_) {
                setScrollY(top);
            } else if (bottom > scrollY_ + height()) {
                setScrollY(bottom - height());
            }
            break;
        }
    }
}

void NotesLaneView::updateDragPreview(const QPointF& pos) {
    if (!hasSongAndSequence() || rows_.empty()) {
        return;
    }
    const audio::Sequence& seq = *axis_->sequence();
    const core::Song& song = *document_->song();
    const TimeWindow win = timeWindow();
    const auto track = static_cast<std::size_t>(currentTrack());
    const std::size_t staff = document_->caret().staff;

    drag_.preview.anchor = drag_.anchorRef;
    std::vector<core::RollNoteRef> targets = document_->rollSelection();
    if (targets.empty() || std::ranges::find(targets, drag_.anchorRef) == targets.end()) {
        targets = {drag_.anchorRef};
    }
    drag_.preview.targets = std::move(targets);

    if (drag_.playedMode) {
        const double tpp = ticksPerPixelForBar(seq, song, win, drag_.anchorBar);
        if (!(tpp > 0.0)) {
            return;
        }
        if (drag_.zone == NoteBarHitZone::Body) {
            drag_.preview.kind = NotesLaneDragKind::PlayedStart;
            const double desiredLeftX = pos.x() - drag_.grabOffsetX;
            const double writtenX = static_cast<double>(drag_.anchorBar.writtenX);
            const int origOffset = static_cast<int>(drag_.anchorBar.timingOverride.startOffset);
            int targetStartOffset = 0;
            double previewX = writtenX;
            if (std::abs(desiredLeftX - writtenX) <= kWrittenSnapRadiusPx) {
                targetStartOffset = 0;
                previewX = writtenX;
            } else {
                const double rawDeltaPx = desiredLeftX - drag_.anchorOrigX;
                const int deltaTicks = static_cast<int>(std::lround(rawDeltaPx * tpp));
                targetStartOffset =
                    std::clamp(origOffset + deltaTicks, -core::NoteTiming::kMaxStartOffset,
                               core::NoteTiming::kMaxStartOffset);
                const int clampedDeltaTicks = targetStartOffset - origOffset;
                previewX = drag_.anchorOrigX + static_cast<double>(clampedDeltaTicks) / tpp;
            }
            drag_.targetStartDeltaTicks = targetStartOffset - origOffset;
            drag_.preview.x = previewX;
            drag_.preview.deltaX = previewX - drag_.anchorOrigX;
            drag_.preview.row = drag_.anchorOrigRow;
            drag_.preview.deltaRow = 0;
        } else {
            drag_.preview.kind = NotesLaneDragKind::PlayedLength;
            const double desiredWidth =
                std::max(1.0, drag_.anchorOrigWidth + (pos.x() - drag_.pressPos.x()));
            const int targetLenTicks = std::clamp(static_cast<int>(std::lround(desiredWidth * tpp)),
                                                  1, core::NoteTiming::kMaxLength);
            drag_.targetAnchorPlayedLength = targetLenTicks;
            drag_.targetLengthDeltaTicks = targetLenTicks - drag_.anchorOrigLengthTicks;
            const double previewW = std::max(static_cast<double>(kMinNoteBarWidth),
                                             static_cast<double>(targetLenTicks) / tpp);
            drag_.preview.width = previewW;
            drag_.preview.deltaWidth = previewW - drag_.anchorOrigWidth;
        }
        invalidateGeometry();
        return;
    }

    drag_.preview.kind = drag_.zone == NoteBarHitZone::RightEdge ? NotesLaneDragKind::Resize
                                                                 : NotesLaneDragKind::Move;

    if (drag_.zone == NoteBarHitZone::Body) {
        const double desiredLeftX = pos.x() - drag_.grabOffsetX;
        const double probeX = std::clamp(desiredLeftX, 0.0, std::max(0.0, win.width - 1.0));
        const double worldY =
            std::clamp(pos.y() + scrollY_, 0.0, std::max(0.0, contentHeight() - 1.0));
        const double viewProbeY = std::clamp(worldY - scrollY_, 0.0, std::max(0.0, height() - 1.0));
        std::optional<NotesLanePlace> place = notesLaneCellAt(
            seq, song, rows_, win, rowHeight_, scrollY_, probeX, viewProbeY, track, staff);
        if (place) {
            const core::Fraction measLen =
                song.measureHeader(place->measure).timeSignature.measureLength();
            const std::span<const audio::PlayedMeasure> played = seq.measures();
            double measPixels = 0.0;
            for (const audio::PlayedMeasure& pm : played) {
                if (pm.measure == place->measure) {
                    measPixels = (pm.end - pm.start) * seq.speed() * win.pixelsPerSecond;
                    break;
                }
            }
            const double stepPx =
                measLen > core::Fraction{} ? measPixels * (place->step / measLen).toDouble() : 0.0;
            const double snappedX =
                std::clamp(desiredLeftX + stepPx * 0.5, 0.0, std::max(0.0, win.width - 1.0));
            if (const auto refined = notesLaneCellAt(seq, song, rows_, win, rowHeight_, scrollY_,
                                                     snappedX, viewProbeY, track, staff)) {
                place = refined;
            }
        }
        const int targetRow = std::clamp(static_cast<int>(std::floor(worldY / rowHeight_)), 0,
                                         static_cast<int>(rows_.size()) - 1);
        drag_.targetPlace = place;
        if (place) {
            drag_.targetPlace->key = rows_[static_cast<std::size_t>(targetRow)].key;
            const double snappedBarX = xForSourceMeasureOffset(
                seq, song, win, place->measure, place->offset, drag_.anchorBar.measure);
            drag_.preview.x = snappedBarX;
            drag_.preview.deltaX = snappedBarX - drag_.anchorOrigX;
        } else {
            drag_.preview.x = desiredLeftX;
            drag_.preview.deltaX = desiredLeftX - drag_.anchorOrigX;
        }
        drag_.preview.row = targetRow;
        drag_.preview.deltaRow = targetRow - drag_.anchorOrigRow;
    } else {
        const double desiredRightX =
            std::max(drag_.anchorOrigX + static_cast<double>(kMinNoteBarWidth), pos.x());
        const double probeY =
            std::clamp((static_cast<double>(drag_.anchorOrigRow) + 0.5) * rowHeight_ - scrollY_,
                       0.0, std::max(0.0, height() - 1.0));
        const double probeX = std::clamp(desiredRightX, 0.0, std::max(0.0, win.width - 1.0));
        const core::Fraction anchorOffset = writtenOffsetOfBar(song, drag_.anchorBar);
        const core::Fraction anchorAbs =
            songWrittenPos(song, drag_.anchorRef.measure, anchorOffset);

        std::optional<NotesLanePlace> endPlace = notesLaneCellAt(
            seq, song, rows_, win, rowHeight_, scrollY_, probeX, probeY, track, staff);
        core::Fraction snapStep = currentGridStep();
        if (endPlace) {
            snapStep = endPlace->step;
            const core::Fraction measLen =
                song.measureHeader(endPlace->measure).timeSignature.measureLength();
            const std::span<const audio::PlayedMeasure> played = seq.measures();
            double measPixels = 0.0;
            for (const audio::PlayedMeasure& pm : played) {
                if (pm.measure == endPlace->measure) {
                    measPixels = (pm.end - pm.start) * seq.speed() * win.pixelsPerSecond;
                    break;
                }
            }
            const double stepPx =
                measLen > core::Fraction{} ? measPixels * (snapStep / measLen).toDouble() : 0.0;
            const double snappedEndX =
                std::clamp(desiredRightX + stepPx * 0.5, 0.0, std::max(0.0, win.width - 1.0));
            if (const auto refined = notesLaneCellAt(seq, song, rows_, win, rowHeight_, scrollY_,
                                                     snappedEndX, probeY, track, staff)) {
                endPlace = refined;
            }
        }
        core::Fraction endAbs = anchorAbs + snapStep;
        if (endPlace) {
            const core::Fraction cellStart =
                songWrittenPos(song, endPlace->measure, endPlace->offset);
            endAbs = std::max(anchorAbs + snapStep, cellStart);
        } else if (!seq.measures().empty() &&
                   win.seconds(desiredRightX) / seq.speed() >= seq.measures().back().end) {
            endAbs = std::max(anchorAbs + snapStep,
                              songWrittenPos(song, song.measureCount(), core::Fraction{}));
        }
        drag_.targetLength = std::max(core::Fraction(1, 64), endAbs - anchorAbs);
        const std::size_t endMeasuresCount = song.measureCount();
        double endPixel = desiredRightX;
        if (endAbs < songWrittenPos(song, endMeasuresCount, core::Fraction{})) {
            core::Fraction cursor{};
            for (std::size_t m = 0; m < endMeasuresCount; ++m) {
                const core::Fraction len = song.measureHeader(m).timeSignature.measureLength();
                if (endAbs < cursor + len) {
                    endPixel = xForSourceMeasureOffset(seq, song, win, m, endAbs - cursor, m);
                    break;
                }
                cursor += len;
            }
        } else if (!seq.measures().empty()) {
            endPixel = win.x(seq.measures().back().end * seq.speed());
        }
        drag_.preview.width =
            std::max(static_cast<double>(kMinNoteBarWidth), endPixel - drag_.anchorOrigX);
        drag_.preview.deltaWidth = drag_.preview.width - drag_.anchorOrigWidth;
    }

    invalidateGeometry();
}

void NotesLaneView::openContextAt(const QPointF& pos) {
    if (!hasSongAndSequence()) {
        return;
    }
    ensureGeometry();
    const std::optional<std::pair<std::size_t, NoteBarHitZone>> hit =
        hitNoteBarZone(geometry_.bars, pos.x(), pos.y(), rowHeight_, scrollY_);
    if (hit && !geometry_.bars[hit->first].ghost && !geometry_.bars[hit->first].grace) {
        const NoteBar& bar = geometry_.bars[hit->first];
        const core::RollNoteRef ref = bar.ref();
        const auto& sel = document_->rollSelection();
        if (std::ranges::find(sel, ref) == sel.end()) {
            document_->selectRollNote(static_cast<int>(bar.track), static_cast<int>(bar.staff),
                                      static_cast<int>(bar.sourceMeasure),
                                      static_cast<int>(bar.voice), static_cast<int>(bar.beat),
                                      static_cast<int>(bar.noteIndex), false, false);
        } else {
            const core::Song& song = *document_->song();
            auto guard = document_->preserveRollSelection();
            document_->caretToNote(static_cast<int>(bar.track), static_cast<int>(bar.staff),
                                   static_cast<int>(bar.sourceMeasure), static_cast<int>(bar.voice),
                                   static_cast<int>(bar.beat), resolvedCaretString(song, bar));
        }
        contextPlace_.reset();
        const core::Song& song = *document_->song();
        const bool fretted = bar.track < song.trackCount() &&
                             bar.staff < song.track(bar.track).staffCount() &&
                             song.track(bar.track).staff(bar.staff).isFretted();
        emit contextMenuRequested(pos.x(), pos.y(), true, fretted, false);
        return;
    }
    contextPlace_ = notesLaneCellAt(
        *axis_->sequence(), *document_->song(), rows_, timeWindow(), rowHeight_, scrollY_, pos.x(),
        pos.y(), static_cast<std::size_t>(currentTrack()), document_->caret().staff);
    emit contextMenuRequested(pos.x(), pos.y(), false, false, contextPlace_.has_value());
}

void NotesLaneView::addContextNote() {
    if (!hasSongAndSequence() || !contextPlace_) {
        return;
    }
    const NotesLanePlace place = *contextPlace_;
    contextPlace_.reset();
    document_->addRollNoteAt(
        currentTrack(), static_cast<int>(document_->caret().staff), static_cast<int>(place.measure),
        static_cast<int>(document_->caret().voice), static_cast<int>(place.offset.numerator()),
        static_cast<int>(place.offset.denominator()), place.key);
}

void NotesLaneView::pasteAtContext() {
    if (!hasSongAndSequence()) {
        return;
    }
    if (contextPlace_) {
        const NotesLanePlace place = *contextPlace_;
        contextPlace_.reset();
        document_->caretToNote(currentTrack(), static_cast<int>(document_->caret().staff),
                               static_cast<int>(place.measure),
                               static_cast<int>(document_->caret().voice), 0, 1);
    }
    document_->paste(false);
}

void NotesLaneView::moveSelectionByGrid(int steps) {
    if (!hasSongAndSequence() || steps == 0) {
        return;
    }
    if (playedMode_) {
        std::vector<core::RollNoteRef> targets = document_->rollSelection();
        if (targets.empty()) {
            if (const std::optional<core::RollNoteRef> focused = document_->resolveRollFocusRef()) {
                targets.push_back(*focused);
            }
        }
        if (targets.empty()) {
            return;
        }
        const core::Song& song = *document_->song();
        const int deltaTicks = steps * kPlayedTickNudge;
        std::vector<std::pair<core::RollNoteRef, core::NoteTiming>> updates;
        updates.reserve(targets.size());
        for (const core::RollNoteRef& ref : targets) {
            core::NoteTiming timing = rollNoteTimingAt(song, ref);
            const int nextOffset =
                std::clamp(static_cast<int>(timing.startOffset) + deltaTicks,
                           -core::NoteTiming::kMaxStartOffset, core::NoteTiming::kMaxStartOffset);
            timing.startOffset = static_cast<std::int16_t>(nextOffset);
            updates.emplace_back(ref, timing);
        }
        document_->applyRollTimings(updates, QStringLiteral("Change note timing"));
        return;
    }
    const core::Fraction step = currentGridStep();
    document_->moveRollSelectionTime(steps, static_cast<int>(step.numerator()),
                                     static_cast<int>(step.denominator()));
}

void NotesLaneView::resizeSelectionByGrid(int steps) {
    if (!hasSongAndSequence() || steps == 0) {
        return;
    }
    if (playedMode_) {
        std::vector<core::RollNoteRef> targets = document_->rollSelection();
        if (targets.empty()) {
            if (const std::optional<core::RollNoteRef> focused = document_->resolveRollFocusRef()) {
                targets.push_back(*focused);
            }
        }
        if (targets.empty()) {
            return;
        }
        const core::Song& song = *document_->song();
        const std::vector<int> origLengths = document_->effectivePlayedLengthTicks(targets);
        const int deltaTicks = steps * kPlayedTickNudge;
        std::vector<std::pair<core::RollNoteRef, core::NoteTiming>> updates;
        updates.reserve(targets.size());
        for (std::size_t i = 0; i < targets.size(); ++i) {
            core::NoteTiming timing = rollNoteTimingAt(song, targets[i]);
            const int nextLen =
                std::clamp(origLengths[i] + deltaTicks, 1, core::NoteTiming::kMaxLength);
            timing.playedLength = static_cast<std::uint16_t>(nextLen);
            updates.emplace_back(targets[i], timing);
        }
        document_->applyRollTimings(updates, QStringLiteral("Change note timing"));
        return;
    }
    const core::Fraction step = currentGridStep();
    document_->resizeRollSelectionBy(steps, static_cast<int>(step.numerator()),
                                     static_cast<int>(step.denominator()));
}

void NotesLaneView::focusOutEvent(QFocusEvent* event) {
    cancelDrag();
    QQuickPaintedItem::focusOutEvent(event);
}

void NotesLaneView::geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) {
    QQuickPaintedItem::geometryChange(newGeometry, oldGeometry);
    if (newGeometry.size() != oldGeometry.size()) {
        if (pendingCentre_ && isVisible() && newGeometry.height() > 0.0) {
            centreOnCaret();
        } else {
            clampScrollY();
        }
        invalidateGeometry();
        emit scrollRangeChanged();
    }
}

void NotesLaneView::itemChange(ItemChange change, const ItemChangeData& value) {
    QQuickPaintedItem::itemChange(change, value);
    if (change == ItemVisibleHasChanged) {
        if (value.boolValue) {
            ensureRows();
            if (pendingCentre_ && height() > 0.0) {
                centreOnCaret();
            }
            invalidateGeometry();
        } else {
            hovering_ = false;
            cancelDrag();
            if (hoveredIndex_) {
                hoveredIndex_.reset();
            }
            unsetCursor();
        }
    }
}

void NotesLaneView::hoverEnterEvent(QHoverEvent* event) {
    hovering_ = true;
    hoverPos_ = event->position();
    updateHover();
}

void NotesLaneView::hoverMoveEvent(QHoverEvent* event) {
    hovering_ = true;
    hoverPos_ = event->position();
    updateHover();
}

void NotesLaneView::hoverLeaveEvent(QHoverEvent* /*event*/) {
    hovering_ = false;
    hoverPos_ = {};
    if (hoveredIndex_) {
        hoveredIndex_.reset();
        update();
    }
    unsetCursor();
}

void NotesLaneView::mousePressEvent(QMouseEvent* event) {
    if (!hasSongAndSequence()) {
        QQuickPaintedItem::mousePressEvent(event);
        return;
    }
    forceActiveFocus(Qt::MouseFocusReason);
    if (event->button() == Qt::RightButton) {
        cancelDrag();
        openContextAt(event->position());
        event->accept();
        return;
    }
    if (event->button() != Qt::LeftButton) {
        QQuickPaintedItem::mousePressEvent(event);
        return;
    }
    ensureGeometry();
    const std::optional<std::pair<std::size_t, NoteBarHitZone>> hit = hitNoteBarZone(
        geometry_.bars, event->position().x(), event->position().y(), rowHeight_, scrollY_);
    if (!hit) {
        if (const std::optional<NotesLanePlace> place = notesLaneCellAt(
                *axis_->sequence(), *document_->song(), rows_, timeWindow(), rowHeight_, scrollY_,
                event->position().x(), event->position().y(),
                static_cast<std::size_t>(currentTrack()), document_->caret().staff)) {
            document_->addRollNoteAt(currentTrack(), static_cast<int>(document_->caret().staff),
                                     static_cast<int>(place->measure),
                                     static_cast<int>(document_->caret().voice),
                                     static_cast<int>(place->offset.numerator()),
                                     static_cast<int>(place->offset.denominator()), place->key);
        } else {
            document_->clearRollSelection();
        }
        event->accept();
        return;
    }

    const NoteBar bar = geometry_.bars[hit->first];
    const core::Song& song = *document_->song();
    if (bar.ghost || bar.grace) {
        document_->caretToNote(static_cast<int>(bar.track), static_cast<int>(bar.staff),
                               static_cast<int>(bar.sourceMeasure), static_cast<int>(bar.voice),
                               static_cast<int>(bar.beat), resolvedCaretString(song, bar));
        event->accept();
        return;
    }

    const bool shift = (event->modifiers() & Qt::ShiftModifier) != 0;
    const bool ctrl = (event->modifiers() & Qt::ControlModifier) != 0;
    const core::RollNoteRef ref = bar.ref();
    const auto& existing = document_->rollSelection();
    const bool alreadySelected = std::ranges::find(existing, ref) != existing.end();
    bool selectionUpdated = false;
    if (shift || ctrl) {
        document_->selectRollNote(static_cast<int>(bar.track), static_cast<int>(bar.staff),
                                  static_cast<int>(bar.sourceMeasure), static_cast<int>(bar.voice),
                                  static_cast<int>(bar.beat), static_cast<int>(bar.noteIndex),
                                  shift, ctrl);
        selectionUpdated = true;
    } else if (!alreadySelected || existing.size() <= 1) {
        document_->selectRollNote(static_cast<int>(bar.track), static_cast<int>(bar.staff),
                                  static_cast<int>(bar.sourceMeasure), static_cast<int>(bar.voice),
                                  static_cast<int>(bar.beat), static_cast<int>(bar.noteIndex),
                                  false, false);
        selectionUpdated = true;
    }

    int origLenTicks = 0;
    if (playedMode_ && hit->second == NoteBarHitZone::RightEdge) {
        if (bar.timingOverride.hasPlayedLength()) {
            origLenTicks = static_cast<int>(bar.timingOverride.playedLength);
        } else {
            const double tpp =
                ticksPerPixelForBar(*axis_->sequence(), *document_->song(), timeWindow(), bar);
            origLenTicks =
                tpp > 0.0 ? std::clamp(
                                static_cast<int>(std::lround(static_cast<double>(bar.width) * tpp)),
                                1, core::NoteTiming::kMaxLength)
                          : 480;
        }
    }

    drag_ = DragState{
        .pressed = true,
        .moved = false,
        .selectionUpdatedOnPress = selectionUpdated,
        .playedMode = playedMode_,
        .zone = hit->second,
        .anchorRef = ref,
        .anchorOrigX = static_cast<double>(bar.x),
        .anchorOrigWidth = static_cast<double>(bar.width),
        .anchorOrigRow = bar.row,
        .grabOffsetX = event->position().x() - static_cast<double>(bar.x),
        .pressPos = event->position(),
        .anchorBar = bar,
        .anchorOrigLengthTicks = origLenTicks,
    };
    setKeepMouseGrab(true);
    event->accept();
}

void NotesLaneView::mouseMoveEvent(QMouseEvent* event) {
    if (!drag_.pressed || !hasSongAndSequence()) {
        QQuickPaintedItem::mouseMoveEvent(event);
        return;
    }
    const double dx = event->position().x() - drag_.pressPos.x();
    const double dy = event->position().y() - drag_.pressPos.y();
    if (!drag_.moved && std::hypot(dx, dy) >= kDragThresholdPx) {
        drag_.moved = true;
        setCursor(drag_.zone == NoteBarHitZone::RightEdge ? Qt::SizeHorCursor
                                                          : Qt::ClosedHandCursor);
    }
    if (drag_.moved) {
        hoverPos_ = event->position();
        updateDragPreview(event->position());
    }
    event->accept();
}

void NotesLaneView::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton || !drag_.pressed) {
        QQuickPaintedItem::mouseReleaseEvent(event);
        return;
    }
    setKeepMouseGrab(false);
    const bool didDrag = drag_.moved;
    const bool dragPlayedMode = drag_.playedMode;
    const bool selectionUpdated = drag_.selectionUpdatedOnPress;
    const NoteBarHitZone zone = drag_.zone;
    const core::RollNoteRef anchorRef = drag_.anchorRef;
    const NoteBar anchorBar = drag_.anchorBar;
    const std::optional<NotesLanePlace> targetPlace = drag_.targetPlace;
    const core::Fraction targetLength = drag_.targetLength;
    const int startDeltaTicks = drag_.targetStartDeltaTicks;
    const int targetAnchorPlayedLength = drag_.targetAnchorPlayedLength;
    const int lengthDeltaTicks = drag_.targetLengthDeltaTicks;
    drag_ = DragState{};
    invalidateGeometry();

    if (document_ != nullptr) {
        if (!didDrag) {
            if (!selectionUpdated) {
                document_->selectRollNote(
                    static_cast<int>(anchorBar.track), static_cast<int>(anchorBar.staff),
                    static_cast<int>(anchorBar.sourceMeasure), static_cast<int>(anchorBar.voice),
                    static_cast<int>(anchorBar.beat), static_cast<int>(anchorBar.noteIndex), false,
                    false);
            }
        } else if (dragPlayedMode) {
            const core::Song* songPtr = document_->song().get();
            if (songPtr != nullptr) {
                std::vector<core::RollNoteRef> targets = document_->rollSelection();
                if (targets.empty() || std::ranges::find(targets, anchorRef) == targets.end()) {
                    targets = {anchorRef};
                }
                if (zone == NoteBarHitZone::Body && startDeltaTicks != 0) {
                    std::vector<std::pair<core::RollNoteRef, core::NoteTiming>> updates;
                    updates.reserve(targets.size());
                    for (const core::RollNoteRef& ref : targets) {
                        core::NoteTiming timing = rollNoteTimingAt(*songPtr, ref);
                        const int nextOffset = std::clamp(
                            static_cast<int>(timing.startOffset) + startDeltaTicks,
                            -core::NoteTiming::kMaxStartOffset, core::NoteTiming::kMaxStartOffset);
                        timing.startOffset = static_cast<std::int16_t>(nextOffset);
                        updates.emplace_back(ref, timing);
                    }
                    document_->applyRollTimings(updates, QStringLiteral("Change note timing"));
                } else if (zone == NoteBarHitZone::RightEdge && lengthDeltaTicks != 0 &&
                           targetAnchorPlayedLength > 0) {
                    const std::vector<int> origLengths =
                        document_->effectivePlayedLengthTicks(targets);
                    std::vector<std::pair<core::RollNoteRef, core::NoteTiming>> updates;
                    updates.reserve(targets.size());
                    for (std::size_t i = 0; i < targets.size(); ++i) {
                        core::NoteTiming timing = rollNoteTimingAt(*songPtr, targets[i]);
                        const int nextLen = (targets[i] == anchorRef)
                                                ? targetAnchorPlayedLength
                                                : std::clamp(origLengths[i] + lengthDeltaTicks, 1,
                                                             core::NoteTiming::kMaxLength);
                        timing.playedLength = static_cast<std::uint16_t>(nextLen);
                        updates.emplace_back(targets[i], timing);
                    }
                    document_->applyRollTimings(updates, QStringLiteral("Change note timing"));
                }
            }
        } else if (zone == NoteBarHitZone::Body && targetPlace) {
            document_->moveRollNote(
                static_cast<int>(anchorRef.track), static_cast<int>(anchorRef.staff),
                static_cast<int>(anchorRef.measure), static_cast<int>(anchorRef.voice),
                static_cast<int>(anchorRef.beat), static_cast<int>(anchorRef.note),
                static_cast<int>(targetPlace->measure),
                static_cast<int>(targetPlace->offset.numerator()),
                static_cast<int>(targetPlace->offset.denominator()), targetPlace->key);
        } else if (zone == NoteBarHitZone::RightEdge && targetLength > core::Fraction{}) {
            document_->resizeRollNote(
                static_cast<int>(anchorRef.track), static_cast<int>(anchorRef.staff),
                static_cast<int>(anchorRef.measure), static_cast<int>(anchorRef.voice),
                static_cast<int>(anchorRef.beat), static_cast<int>(anchorRef.note),
                static_cast<int>(targetLength.numerator()),
                static_cast<int>(targetLength.denominator()));
        }
    }

    hoverPos_ = event->position();
    updateHover();
    if (isVisible()) {
        update();
    }
    event->accept();
}

void NotesLaneView::mouseUngrabEvent() {
    if (drag_.pressed || drag_.moved) {
        cancelDrag();
    }
    QQuickPaintedItem::mouseUngrabEvent();
}

void NotesLaneView::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Escape) {
        if (drag_.pressed || drag_.moved) {
            cancelDrag();
            event->accept();
            return;
        }
        if (document_ != nullptr && document_->hasRollSelection()) {
            document_->clearRollSelection();
            event->accept();
            return;
        }
    }
    if (drag_.moved || !hasSongAndSequence()) {
        QQuickPaintedItem::keyPressEvent(event);
        return;
    }

    const Qt::KeyboardModifiers mods = event->modifiers();
    const bool shift = (mods & Qt::ShiftModifier) != 0;
    const bool ctrl = (mods & Qt::ControlModifier) != 0;
    const bool alt = (mods & Qt::AltModifier) != 0;
    const int key = event->key();

    if (key == Qt::Key_Left || key == Qt::Key_Right) {
        const int dir = (key == Qt::Key_Right) ? 1 : -1;
        if (ctrl && shift && !alt) {
            resizeSelectionByGrid(dir);
            event->accept();
            return;
        }
        if (ctrl && !shift && !alt) {
            moveSelectionByGrid(dir);
            event->accept();
            return;
        }
        if (!ctrl && !alt) {
            document_->navigateRollNote(static_cast<int>(dir < 0
                                                             ? ScoreDocument::RollDirection::Left
                                                             : ScoreDocument::RollDirection::Right),
                                        shift);
            ensureFocusedRowVisible();
            event->accept();
            return;
        }
    } else if (key == Qt::Key_Up || key == Qt::Key_Down) {
        const bool up = key == Qt::Key_Up;
        if (alt && !shift) {
            document_->transposeSelection((ctrl ? 12 : 1) * (up ? 1 : -1));
            ensureFocusedRowVisible();
            event->accept();
            return;
        }
        if (ctrl && !alt && !shift) {
            document_->shiftRollString(up);
            event->accept();
            return;
        }
        if (!ctrl && !alt) {
            document_->navigateRollNote(static_cast<int>(up ? ScoreDocument::RollDirection::Up
                                                            : ScoreDocument::RollDirection::Down),
                                        shift);
            ensureFocusedRowVisible();
            event->accept();
            return;
        }
    } else if (key == Qt::Key_Plus || key == Qt::Key_Equal) {
        document_->resizeRollSelectionBy(1);
        event->accept();
        return;
    } else if (key == Qt::Key_Minus || key == Qt::Key_Underscore) {
        document_->resizeRollSelectionBy(-1);
        event->accept();
        return;
    } else if (key == Qt::Key_Delete || key == Qt::Key_Backspace) {
        document_->removeRollSelection();
        event->accept();
        return;
    } else if (key == Qt::Key_Menu || (key == Qt::Key_F10 && shift)) {
        openContextAt(QPointF(width() * 0.5, height() * 0.5));
        event->accept();
        return;
    }

    QQuickPaintedItem::keyPressEvent(event);
}

void NotesLaneView::paint(QPainter* painter) {
    notesLanePaints.fetch_add(1);
    painter->setRenderHint(QPainter::Antialiasing, true);

    if (!hasSongAndSequence() || !(width() > 0.0) || !(height() > 0.0)) {
        emit painted();
        return;
    }
    ensureGeometry();

    drawRowBackgrounds(painter);
    drawSelectionBand(painter);
    drawBars(painter);
    drawLegatoJoins(painter);
    drawPitchLines(painter);

    emit painted();
}

void NotesLaneView::drawRowBackgrounds(QPainter* painter) const {
    if (rows_.empty() || !(rowHeight_ > 0.0)) {
        return;
    }
    const int firstRow = std::max(0, static_cast<int>(std::floor(scrollY_ / rowHeight_)));
    const int lastRow = std::min(static_cast<int>(rows_.size()),
                                 static_cast<int>(std::ceil((scrollY_ + height()) / rowHeight_)));
    QColor inKeyBg = keyShade_;
    if (inKeyBg.alpha() == 255) {
        inKeyBg.setAlphaF(0.09f);
    }

    for (int r = firstRow; r < lastRow; ++r) {
        const PitchRow& row = rows_[static_cast<std::size_t>(r)];
        const qreal y = static_cast<qreal>(r) * rowHeight_ - scrollY_;
        if (!row.drum) {
            if (row.inKey) {
                painter->fillRect(QRectF(0.0, y, width(), rowHeight_), inKeyBg);
            } else {
                QColor dim = ink_;
                dim.setAlphaF(row.blackKey ? 0.05f : 0.02f);
                painter->fillRect(QRectF(0.0, y, width(), rowHeight_), dim);
            }
        } else if (r % 2 == 1) {
            QColor stripe = ink_;
            stripe.setAlphaF(0.025f);
            painter->fillRect(QRectF(0.0, y, width(), rowHeight_), stripe);
        }

        const qreal lineY = std::floor(y + rowHeight_) + 0.5;
        QColor rowLine = lineColour_;
        rowLine.setAlphaF((!row.drum && row.key % 12 == 0) ? 0.55f : 0.28f);
        painter->setPen(QPen(rowLine, 1.0));
        painter->drawLine(QPointF(0.0, lineY), QPointF(width(), lineY));
    }
}

void NotesLaneView::drawSelectionBand(QPainter* painter) const {
    if (document_ == nullptr || !document_->hasSelection() || axis_ == nullptr ||
        !axis_->sequence()) {
        return;
    }
    const int firstSel = document_->selectionFirst();
    const int lastSel = document_->selectionLast();
    if (firstSel < 0 || lastSel < firstSel) {
        return;
    }
    const std::span<const audio::PlayedMeasure> played = axis_->sequence()->measures();
    if (played.empty()) {
        return;
    }
    const double speed = axis_->sequence()->speed();
    const TimeWindow win = timeWindow();
    const double from = win.start / speed;
    const double to = win.end() / speed;
    const auto firstIt = std::ranges::partition_point(
        played, [from](const audio::PlayedMeasure& pm) { return pm.end <= from; });
    const auto lastIt = std::ranges::partition_point(
        std::ranges::subrange(firstIt, played.end()),
        [to](const audio::PlayedMeasure& pm) { return pm.start < to; });
    QColor band = accent_;
    band.setAlphaF(0.10f);
    for (auto it = firstIt; it != lastIt; ++it) {
        if (static_cast<int>(it->measure) >= firstSel && static_cast<int>(it->measure) <= lastSel) {
            const qreal x0 = std::max(0.0, win.x(it->start * speed));
            const qreal x1 = std::min(width(), win.x(it->end * speed));
            if (x1 > x0) {
                painter->fillRect(QRectF(x0, 0.0, x1 - x0, height()), band);
            }
        }
    }
}

void NotesLaneView::drawBars(QPainter* painter) const {
    if (geometry_.bars.empty()) {
        return;
    }
    const QFont labelFont = fittedFont(font_, rowHeight_);
    const QFontMetricsF metrics(labelFont);
    painter->setFont(labelFont);

    const std::uint32_t activeVoice =
        document_ ? static_cast<std::uint32_t>(std::max(0, document_->caretVoice() - 1)) : 0U;
    const bool dimOtherVoices =
        dimInactiveVoices_ &&
        std::ranges::any_of(geometry_.bars, [activeVoice](const NoteBar& item) {
            return !item.ghost && item.voice != activeVoice;
        });

    for (std::size_t i = 0; i < geometry_.bars.size(); ++i) {
        const NoteBar& bar = geometry_.bars[i];
        const qreal yRow = static_cast<qreal>(bar.row) * rowHeight_ - scrollY_;
        if (yRow + rowHeight_ <= 0.0 || yRow >= height()) {
            continue;
        }
        const bool hovered = hoveredIndex_ && *hoveredIndex_ == i;
        const QColor hue = hueForTrack(bar.track);
        const qreal x = static_cast<qreal>(bar.x);

        if (bar.ghost) {
            const qreal w = static_cast<qreal>(std::max(bar.width, kMinNoteBarWidth));
            const qreal y = yRow + 1.5;
            const qreal h = std::max(4.0, rowHeight_ - 3.0);
            const qreal radius = std::min(3.0, h * 0.35);
            QColor fill = hue;
            fill.setAlphaF(hovered ? 0.38f : 0.20f);
            QColor stroke = hue;
            stroke.setAlphaF(hovered ? 0.68f : 0.36f);
            painter->setPen(QPen(stroke, 1.0));
            painter->setBrush(fill);
            painter->drawRoundedRect(QRectF(x, y, w, h), radius, radius);
            continue;
        }

        const qreal rawW = static_cast<qreal>(bar.width);
        const qreal strokeInset = (bar.tremolo || bar.trill) && rawW >= 4.0 ? 0.85 : 0.0;
        const qreal w = std::max(static_cast<qreal>(kMinNoteBarWidth), rawW - strokeInset);
        const qreal y = yRow + 1.0;
        const qreal h = std::max(4.0, rowHeight_ - 2.0);
        const qreal radius =
            (bar.tremolo || bar.trill) ? std::min(2.0, h * 0.25) : std::min(3.0, h * 0.35);
        const QRectF barRect(x, y, w, h);
        const QPainterPath shape = barShapePath(barRect, radius, bar.legato);
        const QColor fillHue = barAdjustedHue(hue, bar);
        const bool dimVoice =
            dimOtherVoices && bar.voice != activeVoice && !hovered && !bar.atCaret;
        const float voiceScale = dimVoice ? 0.34f : 1.0f;
        QColor fg = textOnHue(fillHue);
        if (dimVoice) {
            fg.setAlphaF(0.62f);
        }
        const float fillAlpha = (bar.deadNote ? ((hovered || bar.atCaret) ? 0.72f : 0.62f)
                                              : ((hovered || bar.atCaret) ? 0.94f : 0.86f)) *
                                voiceScale;

        QColor fill = fillHue;
        fill.setAlphaF(fillAlpha);
        painter->setPen(Qt::NoPen);
        painter->setBrush(fill);
        painter->drawPath(shape);

        if (bar.harmonic || bar.palmMute) {
            painter->save();
            painter->setClipPath(shape);
            if (bar.harmonic) {
                QColor glow(Qt::white);
                glow.setAlphaF(0.24f);
                painter->fillRect(QRectF(x, y, w, std::max(1.5, h * 0.28)), glow);
            }
            if (bar.palmMute) {
                QColor hatchCol = fg;
                hatchCol.setAlphaF(0.32f);
                painter->setPen(QPen(hatchCol, 1.0));
                const qreal hatchTop = y + h * 0.52;
                const qreal hatchBot = y + h;
                for (qreal hx = x - 2.0; hx < x + w; hx += 4.5) {
                    painter->drawLine(QPointF(hx, hatchBot), QPointF(hx + 3.0, hatchTop));
                }
            }
            painter->restore();
        }

        QPen borderPen;
        if (bar.atCaret) {
            borderPen = QPen(accent_, 2.0);
        } else if (bar.selected) {
            QColor sel = accent_;
            sel.setAlphaF(0.85f);
            borderPen = QPen(sel, 1.5);
        } else {
            QColor border = hovered ? ink_ : fillHue.darker(125);
            if (!hovered) {
                border.setAlphaF(0.75f * voiceScale);
            }
            borderPen = QPen(border, hovered ? 1.5 : 1.0);
        }
        if (bar.legato) {
            drawLegatoBarBorder(painter, barRect, radius, borderPen);
        } else {
            painter->setPen(borderPen);
            painter->setBrush(Qt::NoBrush);
            painter->drawPath(shape);
        }

        const qreal centerY = y + h * 0.5;
        const bool showWrittenLine =
            !bar.grace && bar.firstStroke && bar.writtenWidth > 0.0f &&
            (playedMode_ || bar.hasCustomTiming() ||
             (!(bar.tremolo || bar.trill) && (std::abs(bar.writtenX - bar.x) > 0.75f ||
                                              std::abs(bar.writtenWidth - bar.width) > 1.5f)));
        if (showWrittenLine) {
            const qreal wx0 = static_cast<qreal>(bar.writtenX);
            const qreal wx1 = wx0 + static_cast<qreal>(bar.writtenWidth);
            const qreal tickHalf = std::clamp(h * 0.34, 1.5, 4.0);
            const qreal barRight = x + w;

            const qreal inStart = std::max(wx0, x);
            const qreal inEnd = std::min(wx1, barRight);
            if (inEnd >= inStart) {
                QColor innerCol = fg;
                innerCol.setAlphaF(0.55f);
                painter->setPen(QPen(innerCol, 1.25, Qt::SolidLine, Qt::FlatCap));
                if (inEnd > inStart) {
                    painter->drawLine(QPointF(inStart, centerY), QPointF(inEnd, centerY));
                }
                if (wx0 >= x - 0.5 && wx0 <= barRight + 0.5) {
                    painter->drawLine(QPointF(wx0, centerY - tickHalf),
                                      QPointF(wx0, centerY + tickHalf));
                }
                if (wx1 >= x - 0.5 && wx1 <= barRight + 0.5) {
                    painter->drawLine(QPointF(wx1, centerY - tickHalf),
                                      QPointF(wx1, centerY + tickHalf));
                }
            }

            QColor outerCol = ink_;
            outerCol.setAlphaF(0.78f);
            painter->setPen(QPen(outerCol, 1.5, Qt::SolidLine, Qt::FlatCap));
            if (wx0 < x) {
                const qreal segEnd = std::min(wx1, x);
                painter->drawLine(QPointF(wx0, centerY), QPointF(segEnd, centerY));
                painter->drawLine(QPointF(wx0, centerY - tickHalf),
                                  QPointF(wx0, centerY + tickHalf));
            }
            if (wx1 > barRight) {
                const qreal segStart = std::max(wx0, barRight);
                painter->drawLine(QPointF(segStart, centerY), QPointF(wx1, centerY));
                painter->drawLine(QPointF(wx1, centerY - tickHalf),
                                  QPointF(wx1, centerY + tickHalf));
            }
            if (wx1 <= x || wx0 >= barRight) {
                if (wx0 >= barRight) {
                    painter->drawLine(QPointF(wx0, centerY - tickHalf),
                                      QPointF(wx0, centerY + tickHalf));
                }
                if (wx1 <= x) {
                    painter->drawLine(QPointF(wx1, centerY - tickHalf),
                                      QPointF(wx1, centerY + tickHalf));
                }
            }
        }

        qreal leftPad = 2.5;
        const qreal markSize = std::clamp(h - 4.0, 4.0, 8.0);

        if (bar.harmonic && w >= leftPad + markSize + 1.5) {
            const qreal cx = x + leftPad + markSize * 0.5;
            const qreal r = markSize * 0.42;
            const QPolygonF diamond({
                QPointF(cx, centerY - r),
                QPointF(cx + r, centerY),
                QPointF(cx, centerY + r),
                QPointF(cx - r, centerY),
            });
            QPen diaPen(fg, 1.25);
            diaPen.setJoinStyle(Qt::MiterJoin);
            painter->setPen(diaPen);
            painter->setBrush(Qt::NoBrush);
            painter->drawPolygon(diamond);
            leftPad += markSize + 2.5;
        }

        if (bar.deadNote && w >= leftPad + markSize + 1.5) {
            const qreal cx = x + leftPad + markSize * 0.5;
            const qreal r = markSize * 0.36;
            painter->setPen(QPen(fg, 1.35, Qt::SolidLine, Qt::RoundCap));
            painter->drawLine(QPointF(cx - r, centerY - r), QPointF(cx + r, centerY + r));
            painter->drawLine(QPointF(cx - r, centerY + r), QPointF(cx + r, centerY - r));
            leftPad += markSize + 2.5;
        }

        const bool wantsFretLabel = bar.firstStroke && bar.string > 0 && bar.fret >= 0;
        if (bar.palmMute && w >= 14.0) {
            const QString pm = QStringLiteral("PM");
            const qreal pmW = metrics.horizontalAdvance(pm);
            const qreal avail = (x + w - 2.0) - (x + leftPad);
            const qreal fretReserve =
                wantsFretLabel ? metrics.horizontalAdvance(QString::number(bar.fret)) + 5.0 : 0.0;
            if (avail >= pmW + 2.0 + fretReserve) {
                QColor pmCol = fg;
                pmCol.setAlphaF(0.85f);
                painter->setPen(pmCol);
                painter->drawText(QRectF(x + leftPad, y, pmW + 1.0, h),
                                  Qt::AlignLeft | Qt::AlignVCenter, pm);
                leftPad += pmW + 3.0;
            }
        }

        bool drewFretLabel = false;
        if (wantsFretLabel && w >= 10.0) {
            const qreal availW = (x + w - 2.0) - (x + leftPad);
            if (availW >= 6.0) {
                const QString full =
                    QStringLiteral("%1\u00B7%2").arg(static_cast<int>(bar.string)).arg(bar.fret);
                const QString shortLabel = QString::number(bar.fret);
                QString text;
                if (metrics.horizontalAdvance(full) <= availW - 2.0) {
                    text = full;
                } else if (metrics.horizontalAdvance(shortLabel) <= availW) {
                    text = shortLabel;
                }
                if (!text.isEmpty()) {
                    painter->setPen(fg);
                    painter->drawText(QRectF(x + leftPad, y, availW, h), Qt::AlignCenter, text);
                    drewFretLabel = true;
                }
            }
        }

        if ((bar.tremolo || bar.trill) && !drewFretLabel && w >= 4.5 && h >= 5.0) {
            const qreal freeRight = x + w - 1.5;
            const qreal freeLeft = x + leftPad;
            if (freeRight > freeLeft + 1.5) {
                const qreal cx = 0.5 * (freeLeft + freeRight);
                const qreal dx = std::min(2.0, (freeRight - freeLeft) * 0.28);
                const qreal dy = std::min(3.0, h * 0.28);
                QColor tickCol = fg;
                tickCol.setAlphaF(0.42f);
                painter->setPen(QPen(tickCol, 1.1, Qt::SolidLine, Qt::RoundCap));
                painter->drawLine(QPointF(cx - dx, centerY + dy), QPointF(cx + dx, centerY - dy));
            }
        }

        if (bar.hasCustomTiming() && bar.firstStroke) {
            const qreal maxR =
                bar.timingOverride.hasStartOffset() && bar.timingOverride.hasPlayedLength()
                    ? w * 0.35
                    : w * 0.45;
            const qreal markerR = std::clamp(std::min(h * 0.28, maxR), 1.75, 3.5);
            QPen markerPen(surface_, 1.0);
            markerPen.setJoinStyle(Qt::MiterJoin);
            painter->setPen(markerPen);
            painter->setBrush(accent_);
            const auto drawTimingMarker = [&](qreal cx) {
                const QPolygonF diamond({
                    QPointF(cx, centerY - markerR),
                    QPointF(cx + markerR, centerY),
                    QPointF(cx, centerY + markerR),
                    QPointF(cx - markerR, centerY),
                });
                painter->drawPolygon(diamond);
            };
            if (bar.timingOverride.hasStartOffset()) {
                drawTimingMarker(x);
            }
            if (bar.timingOverride.hasPlayedLength()) {
                drawTimingMarker(x + w);
            }
        }
    }
}

void NotesLaneView::drawLegatoJoins(QPainter* painter) const {
    if (geometry_.joins.empty()) {
        return;
    }
    const std::uint32_t activeVoice =
        document_ ? static_cast<std::uint32_t>(std::max(0, document_->caretVoice() - 1)) : 0U;
    const bool dimOtherVoices =
        dimInactiveVoices_ &&
        std::ranges::any_of(geometry_.bars, [activeVoice](const NoteBar& item) {
            return !item.ghost && item.voice != activeVoice;
        });

    painter->setBrush(Qt::NoBrush);
    for (const LegatoJoin& join : geometry_.joins) {
        const qreal minY = static_cast<qreal>(std::min(join.fromY, join.toY)) - scrollY_ - 12.0;
        const qreal maxY = static_cast<qreal>(std::max(join.fromY, join.toY)) - scrollY_ + 12.0;
        if (maxY < 0.0 || minY > height()) {
            continue;
        }
        const QPointF p0(static_cast<qreal>(join.fromX), static_cast<qreal>(join.fromY) - scrollY_);
        const QPointF p1(static_cast<qreal>(join.toX), static_cast<qreal>(join.toY) - scrollY_);
        const qreal dx = p1.x() - p0.x();
        const qreal dy = p1.y() - p0.y();
        const qreal midX = 0.5 * (p0.x() + p1.x());
        const qreal midY = 0.5 * (p0.y() + p1.y());
        QPointF ctrl(midX, midY);
        if (std::abs(dy) < 1.0) {
            ctrl.setY(midY - std::max(4.0, rowHeight_ * 0.4));
        } else {
            const qreal dist = std::hypot(dx, dy);
            const qreal arch = std::clamp(dist * 0.25, 4.0, 9.0);
            ctrl.setX(midX - arch);
            if (dx > 0.0) {
                ctrl.setY(midY - arch * 0.35);
            }
        }

        QColor joinCol = (join.atCaret || join.selected) ? accent_ : hueForTrack(join.track);
        const bool dimJoin = dimOtherVoices && join.voice != activeVoice && !join.atCaret;
        if (dimJoin) {
            joinCol.setAlphaF(0.30f);
        } else if (!join.atCaret) {
            joinCol.setAlphaF(0.88f);
        }
        painter->setPen(
            QPen(joinCol, join.atCaret ? 2.0 : 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        QPainterPath path;
        path.moveTo(p0);
        path.quadTo(ctrl, p1);
        painter->drawPath(path);
    }
}

void NotesLaneView::drawPitchLines(QPainter* painter) const {
    if (geometry_.bars.empty() || geometry_.pitchPoints.empty()) {
        return;
    }
    QColor haloCol = surface_;
    haloCol.setAlphaF(0.75f);
    const QPen haloPen(haloCol, 3.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    const QPen strokePen(ink_, 1.75, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);

    painter->setBrush(Qt::NoBrush);
    QPolygonF polyline;
    for (const NoteBar& bar : geometry_.bars) {
        if (bar.pitchCount < 2) {
            continue;
        }
        const std::size_t start = static_cast<std::size_t>(bar.pitchStart);
        const std::size_t count = static_cast<std::size_t>(bar.pitchCount);
        if (start + count > geometry_.pitchPoints.size()) {
            continue;
        }
        polyline.clear();
        bool anyVisibleY = false;
        for (std::size_t k = 0; k < count; ++k) {
            const QPointF& pt = geometry_.pitchPoints[start + k];
            const qreal py = pt.y() - scrollY_;
            if (py >= -4.0 && py <= height() + 4.0) {
                anyVisibleY = true;
            }
            polyline.append(QPointF(pt.x(), py));
        }
        if (!anyVisibleY) {
            continue;
        }
        painter->setPen(haloPen);
        painter->drawPolyline(polyline);
        painter->setPen(strokePen);
        painter->drawPolyline(polyline);
    }
}

// ---- PitchHeaderView --------------------------------------------------------

PitchHeaderView::PitchHeaderView(QQuickItem* parent) : QQuickPaintedItem(parent) {
    setAntialiasing(true);
    setClip(true);
}

void PitchHeaderView::setNotesLane(NotesLaneView* notesLane) {
    if (notesLane == notesLane_) {
        return;
    }
    if (notesLane_ != nullptr) {
        disconnect(notesLane_, nullptr, this, nullptr);
    }
    notesLane_ = notesLane;
    if (notesLane_ != nullptr) {
        connect(notesLane_, &NotesLaneView::rowsChanged, this, [this] {
            if (isVisible()) {
                update();
            }
        });
        connect(notesLane_, &NotesLaneView::rowHeightChanged, this, [this] {
            if (isVisible()) {
                update();
            }
        });
        connect(notesLane_, &NotesLaneView::scrollYChanged, this, [this] {
            if (isVisible()) {
                update();
            }
        });
    }
    if (isVisible()) {
        update();
    }
    emit notesLaneChanged();
}

void PitchHeaderView::setSurface(const QColor& colour) {
    if (colour != surface_) {
        surface_ = colour;
        if (isVisible()) {
            update();
        }
        emit coloursChanged();
    }
}

void PitchHeaderView::setLineColour(const QColor& colour) {
    if (colour != lineColour_) {
        lineColour_ = colour;
        if (isVisible()) {
            update();
        }
        emit coloursChanged();
    }
}

void PitchHeaderView::setInk(const QColor& colour) {
    if (colour != ink_) {
        ink_ = colour;
        if (isVisible()) {
            update();
        }
        emit coloursChanged();
    }
}

void PitchHeaderView::setInkSoft(const QColor& colour) {
    if (colour != inkSoft_) {
        inkSoft_ = colour;
        if (isVisible()) {
            update();
        }
        emit coloursChanged();
    }
}

void PitchHeaderView::setKeyShade(const QColor& colour) {
    if (colour != keyShade_) {
        keyShade_ = colour;
        if (isVisible()) {
            update();
        }
        emit coloursChanged();
    }
}

void PitchHeaderView::setAccent(const QColor& colour) {
    if (colour != accent_) {
        accent_ = colour;
        if (isVisible()) {
            update();
        }
        emit coloursChanged();
    }
}

void PitchHeaderView::setFont(const QFont& font) {
    if (font != font_) {
        font_ = font;
        if (isVisible()) {
            update();
        }
        emit coloursChanged();
    }
}

int PitchHeaderView::paints() {
    return pitchHeaderPaints.load();
}

void PitchHeaderView::itemChange(ItemChange change, const ItemChangeData& value) {
    QQuickPaintedItem::itemChange(change, value);
    if (change == ItemVisibleHasChanged && value.boolValue) {
        update();
    }
}

void PitchHeaderView::paint(QPainter* painter) {
    pitchHeaderPaints.fetch_add(1);
    painter->setRenderHint(QPainter::Antialiasing, true);

    painter->fillRect(QRectF(0.0, 0.0, width(), height()), surface_);
    if (notesLane_ == nullptr || !(width() > 0.0) || !(height() > 0.0)) {
        emit painted();
        return;
    }

    const std::vector<PitchRow>& rows = notesLane_->rows();
    const double rowH = notesLane_->rowHeight();
    const double scrollY = notesLane_->scrollY();
    if (!rows.empty() && rowH > 0.0) {
        const int firstRow = std::max(0, static_cast<int>(std::floor(scrollY / rowH)));
        const int lastRow = std::min(static_cast<int>(rows.size()),
                                     static_cast<int>(std::ceil((scrollY + height()) / rowH)));
        const QFont baseFont = fittedFont(font_, rowH);
        const QFontMetricsF metrics(baseFont);

        const bool darkSurface = surface_.lightnessF() < 0.5f;
        const QColor whiteKeyBg = darkSurface ? surface_.lighter(128) : surface_;
        const QColor blackKeyCap =
            darkSurface ? QColor(0x0f, 0x0e, 0x13) : QColor(0x28, 0x25, 0x30);
        QColor inKeyTint = keyShade_;
        if (inKeyTint.alpha() == 255) {
            inKeyTint.setAlphaF(0.14f);
        }
        QColor inKeyMark = accent_;
        inKeyMark.setAlphaF(0.60f);

        const qreal capW = std::min(28.0, width() * 0.3);

        for (int r = firstRow; r < lastRow; ++r) {
            const PitchRow& row = rows[static_cast<std::size_t>(r)];
            const qreal y = static_cast<qreal>(r) * rowH - scrollY;

            if (row.drum) {
                if (r % 2 == 1) {
                    QColor stripe = ink_;
                    stripe.setAlphaF(0.035f);
                    painter->fillRect(QRectF(0.0, y, width(), rowH), stripe);
                }
                painter->setFont(baseFont);
                painter->setPen(ink_);
                const qreal textW = std::max(0.0, width() - 16.0);
                const QString elided = metrics.elidedText(row.label, Qt::ElideRight, textW);
                painter->drawText(QRectF(10.0, y, textW, rowH), Qt::AlignLeft | Qt::AlignVCenter,
                                  elided);

                const qreal sepY = std::floor(y + rowH) + 0.5;
                QColor sep = lineColour_;
                sep.setAlphaF(0.55f);
                painter->setPen(QPen(sep, 1.0));
                painter->drawLine(QPointF(0.0, sepY), QPointF(width(), sepY));
                continue;
            }

            const qreal labelAreaW = row.blackKey ? std::max(0.0, width() - capW) : width();
            painter->fillRect(QRectF(0.0, y, labelAreaW, rowH),
                              row.blackKey ? surface_ : whiteKeyBg);
            if (row.inKey) {
                painter->fillRect(QRectF(0.0, y, labelAreaW, rowH), inKeyTint);
                painter->fillRect(QRectF(0.0, y + 1.0, 3.0, std::max(1.0, rowH - 2.0)), inKeyMark);
            }
            if (row.blackKey) {
                painter->fillRect(QRectF(width() - capW, y + 0.5, capW, std::max(1.0, rowH - 1.0)),
                                  blackKeyCap);
            }

            QFont rowFont = baseFont;
            if (row.key % 12 == 0) {
                rowFont.setWeight(QFont::DemiBold);
            }
            painter->setFont(rowFont);
            painter->setPen(row.inKey ? ink_ : inkSoft_);
            const qreal textW = std::max(0.0, width() - capW - 12.0);
            const QString elided =
                QFontMetricsF(rowFont).elidedText(row.label, Qt::ElideRight, textW);
            painter->drawText(QRectF(8.0, y, textW, rowH), Qt::AlignLeft | Qt::AlignVCenter,
                              elided);

            const qreal sepY = std::floor(y + rowH) + 0.5;
            QColor sep = lineColour_;
            sep.setAlphaF(row.key % 12 == 0 ? 0.85f : 0.45f);
            painter->setPen(QPen(sep, 1.0));
            painter->drawLine(QPointF(0.0, sepY), QPointF(width(), sepY));
        }
    }

    painter->setPen(QPen(lineColour_, 1.0));
    painter->drawLine(QPointF(width() - 0.5, 0.0), QPointF(width() - 0.5, height()));

    emit painted();
}

} // namespace ghostnote::app
