// SPDX-License-Identifier: AGPL-3.0-or-later
#include "notes_lane_item.hpp"

#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/edit_places.hpp>
#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/percussion.hpp>
#include <ghostnote/core/piano_roll.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tie_chain.hpp>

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
#include <array>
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

double ticksPerPixelForBar(const PlayedTime& time, const NoteBar& bar) noexcept {
    const audio::Sequence& seq = time.sequence();
    const core::Song& song = time.song();
    const std::span<const audio::PlayedMeasure> played = seq.measures();
    if (played.empty() || !time.shows()) {
        return 0.0;
    }
    const audio::PlayedMeasure* pm = nullptr;
    const double probeSec = time.seconds(static_cast<double>(bar.writtenX));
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
    const double measurePixels = (pm->end - pm->start) * time.pixelsPerSecond();
    if (!(measurePixels > 0.0)) {
        return 0.0;
    }
    const core::Fraction measureLength =
        song.measureHeader(pm->measure).timeSignature.measureLength();
    return (measureLength.toDouble() * static_cast<double>(core::NoteTiming::kTicksPerWhole)) /
           measurePixels;
}

core::NoteTiming rollNoteTimingAt(const core::Song& song, const core::RollNoteRef& ref) {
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
    // The timing of the head of its tie chain as written (ADR-0394).
    const core::TieChains chains(song, st, ref.voice);
    const core::Note* head =
        chains.noteAt(chains.head({.measure = srcM, .beat = ref.beat, .note = ref.note}));
    return head != nullptr ? head->effects.timing : core::NoteTiming{};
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

/// The string, or the drum lane, the caret goes to on `bar`: that of its note.
int resolvedCaretString(const core::Song& song, const NoteBar& bar) {
    if (bar.string > 0) {
        return bar.string;
    }
    core::RollNoteRef ref = bar.ref();
    if (ref.track < song.trackCount() && ref.staff < song.track(ref.track).staffCount() &&
        ref.measure < song.measureCount()) {
        ref.measure = core::repeatSource(song, song.track(ref.track).staff(ref.staff), ref.measure);
    }
    if (bar.grace) {
        ref.note = 0; // of the beat it leads into
    }
    if (core::noteAt(song, ref) == nullptr) {
        return 1;
    }
    if (!bar.grace) {
        return core::caretOn(song, ref).string;
    }
    const core::Measure& measure = song.track(ref.track).staff(ref.staff).measure(ref.measure);
    for (const core::Grace& grace : measure.voices[ref.voice].beats[ref.beat].graces) {
        for (const core::Note& note : grace.notes) {
            if (note.pitch.midiNumber() == bar.key) {
                return std::max(core::drumLane(note), 1);
            }
        }
    }
    return 1;
}

// Writes `text` with its capitals and digits in the middle of `box` upwards,
// whole although a line of the font is taller, or nothing where they do not fit.
void drawLabel(QPainter& painter, const QRectF& box, Qt::Alignment across, const QString& text,
               const QFontMetricsF& metrics) {
    const qreal high = metrics.capHeight();
    if (high > box.height()) {
        return;
    }
    const qreal spare = box.width() - metrics.horizontalAdvance(text);
    const qreal x = box.x() + (across == Qt::AlignHCenter ? spare / 2.0 : 0.0);
    painter.drawText(QPointF(x, box.center().y() + high / 2.0), text);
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
    // Choose the higher contrast ink from the relative luminance of the
    // track colour. Linearise each possible channel once, outside the paint loop.
    static const auto linear = [] {
        std::array<double, 256> values{};
        for (std::size_t i = 0; i < values.size(); ++i) {
            const double c = static_cast<double>(i) / 255.0;
            values[i] = c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
        }
        return values;
    }();
    const double luminance = 0.2126 * linear[static_cast<std::size_t>(hue.red())] +
                             0.7152 * linear[static_cast<std::size_t>(hue.green())] +
                             0.0722 * linear[static_cast<std::size_t>(hue.blue())];
    return luminance > 0.179 ? QColor(Qt::black) : QColor(Qt::white);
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

NotesLaneView::NotesLaneView(QQuickItem* parent) : LaneItem(parent) {
    setAntialiasing(true);
    setClip(true);
    setAcceptedMouseButtons(Qt::LeftButton | Qt::RightButton);
    setAcceptHoverEvents(true);
    connect(this, &QQuickItem::visibleChanged, this, [this] {
        if (!isVisible()) {
            pendingCentre_ = true;
        }
    });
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
    pendingCentre_ = true;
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
                if (trackNow != lastCaretTrack_) {
                    pendingCentre_ = true;
                }
                lastCaretTrack_ = trackNow;
                lastKey_ = keyNow;
                invalidateRows();
            }
        });
        connect(document_, &ScoreDocument::caretChanged, this, [this] {
            const int trackNow = currentTrack();
            const core::KeySignature keyNow = currentKey();
            if (trackNow != lastCaretTrack_ || keyNow != lastKey_) {
                if (trackNow != lastCaretTrack_) {
                    pendingCentre_ = true;
                }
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

void NotesLaneView::setGridDenominator(int denominator) {
    constexpr std::array choices{0, 4, 8, 16, 32, 64};
    if (denominator == gridDenominator_ || !std::ranges::contains(choices, denominator)) {
        return;
    }
    gridDenominator_ = denominator;
    cancelDrag();
    contextPlace_.reset();
    updateHover();
    update();
    emit gridChanged();
}

core::Fraction NotesLaneView::fixedStep() const noexcept {
    return !playedMode_ && gridDenominator_ > 0 ? core::Fraction(1, gridDenominator_)
                                                : core::Fraction{};
}

void NotesLaneView::setRowHeight(double rowHeight) {
    if (!std::isfinite(rowHeight)) {
        return;
    }
    customRowHeight_ = true;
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
    return axis_ != nullptr && document_ != nullptr && axis_->sequence() && axis_->song() &&
           document_->song() && currentTrack() >= 0 &&
           static_cast<std::size_t>(currentTrack()) < document_->song()->trackCount();
}

std::optional<PlayedTime> NotesLaneView::played() const {
    return axis_ != nullptr ? axis_->played(width()) : std::nullopt;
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
    if (!core::hasCaret(song)) {
        return std::nullopt;
    }
    core::Caret caret = core::clampCaret(song, document_->caret());
    const core::Staff& staff = song.track(caret.track).staff(caret.staff);
    caret.measure = core::repeatSource(song, staff, caret.measure);
    if (const core::Note* note = core::noteAtCaret(song, caret)) {
        return note->pitch.midiNumber();
    }
    if (staff.clef() == core::Clef::Percussion) {
        const int key = core::drumLaneKeyAt(caret.string);
        if (std::ranges::any_of(rows_, [key](const PitchRow& row) { return row.key == key; })) {
            return key;
        }
    }
    const std::vector<core::Beat>& beats = staff.measure(caret.measure).voices[caret.voice].beats;
    if (caret.beat >= beats.size() || beats[caret.beat].isRest()) {
        return std::nullopt;
    }
    return beats[caret.beat].notes.front().pitch.midiNumber();
}

void NotesLaneView::invalidateRows() {
    insertionPreview_ = {};
    rowsDirty_ = true;
    geometryDirty_ = true;
    if (!isVisible()) {
        return;
    }
    ensureRows();
    update();
}

void NotesLaneView::invalidateGeometry() {
    insertionPreview_ = {};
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
        nextRows = notesLaneRows(*axis_->sequence(), *axis_->song(), track, currentKey(), folded_);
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
        const NotesLaneInitialView view = notesLaneInitialView(
            rows_, height(), caretFocusKey(), *axis_->sequence(), track,
            customRowHeight_ ? std::optional<double>{rowHeight_} : std::nullopt);
        if (view.rowHeight != rowHeight_) {
            rowHeight_ = view.rowHeight;
            emit rowHeightChanged();
            emit scrollRangeChanged();
        }
        if (view.scrollY != scrollY_) {
            scrollY_ = view.scrollY;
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
    geometry_ = notesLaneGeometry(
        *played(), static_cast<std::size_t>(currentTrack()), document_->caret(), selection, rows_,
        rowHeight_, 0.0, contentHeight(), maxNoteDur_, document_->rollSelection(), activeDrag);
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
    const NotesLaneInitialView view =
        notesLaneInitialView(rows_, height(), caretFocusKey(), *axis_->sequence(), track,
                             customRowHeight_ ? std::optional<double>{rowHeight_} : std::nullopt);
    if (view.rowHeight != rowHeight_) {
        rowHeight_ = view.rowHeight;
        invalidateGeometry();
        emit rowHeightChanged();
        emit scrollRangeChanged();
    }
    setScrollY(view.scrollY);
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
    QRectF preview;
    if (!hit && !playedMode_ && hasSongAndSequence()) {
        const auto place = notesLaneCellAt(*played(), rows_, rowHeight_, scrollY_, hoverPos_.x(),
                                           hoverPos_.y(), static_cast<std::size_t>(currentTrack()),
                                           document_->caret().staff, fixedStep());
        if (place) {
            const auto duration =
                gridDenominator_ ? place->step : document_->rollLastDuration().length();
            const double w = place->width * (duration / place->step).toDouble();
            const double row = std::floor((hoverPos_.y() + scrollY_) / rowHeight_);
            preview = QRectF(place->x, row * rowHeight_ - scrollY_ + 1.0, std::max(3.0, w),
                             rowHeight_ - 2.0);
        }
    }
    if (idx != hoveredIndex_ || insertionPreview_ != preview) {
        hoveredIndex_ = idx;
        insertionPreview_ = preview;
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
    if (const auto fixed = fixedStep(); fixed > core::Fraction{}) {
        return fixed;
    }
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
    std::optional<std::size_t> trackOpt;
    std::size_t st = 0;
    if (document_->caretTrack() >= 0 &&
        static_cast<std::size_t>(document_->caretTrack()) < song.trackCount()) {
        const auto ct = static_cast<std::size_t>(document_->caretTrack());
        trackOpt = ct;
        st = document_->caret().staff;
        if (st < song.track(ct).staffCount() && m < song.track(ct).staff(st).measureCount()) {
            m = core::repeatSource(song, song.track(ct).staff(st), m);
        }
    }
    const core::Fraction step = notesLaneSnapStep(*played(), m, trackOpt, st);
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
    const PlayedTime time = *played();
    const audio::Sequence& seq = time.sequence();
    const core::Song& song = time.song();
    const auto track = static_cast<std::size_t>(currentTrack());
    const std::size_t staff = document_->caret().staff;

    if (drag_.preview.targets.empty()) {
        drag_.preview.anchor = drag_.anchorRef;
        const auto& selection = document_->rollSelection();
        if (std::ranges::contains(selection, drag_.anchorRef)) {
            drag_.preview.targets = selection;
        } else {
            drag_.preview.targets = {drag_.anchorRef};
        }
    }

    if (drag_.playedMode) {
        const double tpp = ticksPerPixelForBar(time, drag_.anchorBar);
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

    const double lastX = std::max(0.0, time.width() - 1.0);
    const auto cellAt = [&](double x, double y) {
        return notesLaneCellAt(time, rows_, rowHeight_, scrollY_, std::clamp(x, 0.0, lastX), y,
                               track, staff, fixedStep());
    };
    if (drag_.zone == NoteBarHitZone::Body) {
        const double worldY =
            std::clamp(pos.y() + scrollY_, 0.0, std::max(0.0, contentHeight() - 1.0));
        const int row = std::clamp(static_cast<int>(std::floor(worldY / rowHeight_)), 0,
                                   static_cast<int>(rows_.size()) - 1);
        const double desiredX = pos.x() - drag_.grabOffsetX;
        if (std::abs(pos.x() - drag_.pressPos.x()) < kDragThresholdPx) {
            // A pitch-only drag keeps even an off-grid or humanized attack in place.
            drag_.targetPlace = NotesLanePlace{.measure = drag_.anchorRef.measure,
                                               .offset = writtenOffsetOfBar(song, drag_.anchorBar),
                                               .x = drag_.anchorOrigX};
        } else {
            const double y = std::clamp(pos.y(), 0.0, std::max(0.0, height() - 1.0));
            drag_.targetPlace = cellAt(desiredX, y);
            if (const auto& cell = drag_.targetPlace;
                cell && desiredX >= cell->x + cell->width * 0.5) {
                if (auto next = cellAt(cell->x + cell->width, y)) {
                    drag_.targetPlace = next;
                }
            }
        }
        if (drag_.targetPlace) {
            drag_.targetPlace->key = rows_[static_cast<std::size_t>(row)].key;
        }
        drag_.preview.x = drag_.targetPlace ? drag_.targetPlace->x : desiredX;
        drag_.preview.deltaX = drag_.preview.x - drag_.anchorOrigX;
        drag_.preview.row = row;
        drag_.preview.deltaRow = row - drag_.anchorOrigRow;
    } else {
        const double desiredX = std::max(drag_.anchorOrigX, pos.x());
        const double y = std::clamp(drag_.pressPos.y(), 0.0, std::max(0.0, height() - 1.0));
        const auto cell = cellAt(desiredX, y);
        const core::Fraction start = writtenOffsetOfBar(song, drag_.anchorBar);
        const std::size_t first = drag_.anchorRef.measure;
        std::size_t last = first;
        core::Fraction end = start;
        core::Fraction step = cell ? cell->step : currentGridStep();
        double endX = desiredX;
        if (cell) {
            last = cell->measure;
            end = cell->offset;
            endX = cell->x;
            if (desiredX >= cell->x + cell->width * 0.5) {
                const auto length = song.measureHeader(last).timeSignature.measureLength();
                end = std::min(length, end + step);
                endX += cell->width * ((end - cell->offset) / step).toDouble();
            }
        } else if (!seq.measures().empty() && time.seconds(desiredX) >= seq.measures().back().end) {
            last = song.measureCount();
            end = {};
            endX = time.x(seq.measures().back().end);
        }
        // Only visit the measures spanned by the drag.
        core::Fraction length = end - start;
        for (std::size_t m = first; m < last; ++m) {
            length += song.measureHeader(m).timeSignature.measureLength();
        }
        if (last < first) {
            length = {};
        }
        const core::Fraction minimum(1, 64);
        if (cell && last == first && gridDenominator_ == 0 &&
            desiredX < drag_.anchorOrigX + drag_.anchorOrigWidth && length <= step) {
            // Let the edge move inside a coarse automatic cell. Keep a fixed grid exact.
            double pixels = cell->width;
            while (step / 2 >= minimum && desiredX - drag_.anchorOrigX < pixels * 0.75) {
                step /= 2;
                pixels *= 0.5;
            }
            length = step;
            endX = drag_.anchorOrigX + pixels;
        }
        drag_.targetLength = std::max({minimum, step, length});
        if (cell && length < drag_.targetLength) {
            endX = drag_.anchorOrigX + cell->width * (drag_.targetLength / cell->step).toDouble();
        }
        drag_.preview.width =
            std::max(static_cast<double>(kMinNoteBarWidth), endX - drag_.anchorOrigX);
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
            document_->setRollSelection(sel, ref, document_->session().anchorNote());
        }
        contextPlace_.reset();
        const core::Song& song = *document_->song();
        const bool fretted = bar.track < song.trackCount() &&
                             bar.staff < song.track(bar.track).staffCount() &&
                             song.track(bar.track).staff(bar.staff).isFretted();
        emit contextMenuRequested(pos.x(), pos.y(), true, fretted, false);
        return;
    }
    contextPlace_ = notesLaneCellAt(*played(), rows_, rowHeight_, scrollY_, pos.x(), pos.y(),
                                    static_cast<std::size_t>(currentTrack()),
                                    document_->caret().staff, fixedStep());
    emit contextMenuRequested(pos.x(), pos.y(), false, false, contextPlace_.has_value());
}

void NotesLaneView::addContextNote() {
    if (!hasSongAndSequence() || !contextPlace_) {
        return;
    }
    const NotesLanePlace place = *contextPlace_;
    contextPlace_.reset();
    insertNote(place);
}

void NotesLaneView::insertNote(const NotesLanePlace& place) {
    document_->addRollNoteAt(
        currentTrack(), static_cast<int>(document_->caret().staff), static_cast<int>(place.measure),
        static_cast<int>(document_->caret().voice), static_cast<int>(place.offset.numerator()),
        static_cast<int>(place.offset.denominator()), place.key,
        playedMode_ ? 0 : gridDenominator_);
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
    LaneItem::focusOutEvent(event);
}

void NotesLaneView::geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) {
    LaneItem::geometryChange(newGeometry, oldGeometry);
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
    LaneItem::itemChange(change, value);
    if (change == ItemVisibleHasChanged) {
        if (value.boolValue) {
            ensureRows();
            if (pendingCentre_ && height() > 0.0) {
                centreOnCaret();
            }
            invalidateGeometry();
        } else {
            pendingCentre_ = true;
            hovering_ = false;
            insertionPreview_ = {};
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
    if (hoveredIndex_ || !insertionPreview_.isEmpty()) {
        insertionPreview_ = {};
        hoveredIndex_.reset();
        update();
    }
    unsetCursor();
}

void NotesLaneView::mousePressEvent(QMouseEvent* event) {
    if (!hasSongAndSequence()) {
        LaneItem::mousePressEvent(event);
        return;
    }
    takeByHand();
    if (event->button() == Qt::RightButton) {
        cancelDrag();
        openContextAt(event->position());
        event->accept();
        return;
    }
    if (event->button() != Qt::LeftButton) {
        LaneItem::mousePressEvent(event);
        return;
    }
    ensureGeometry();
    const std::optional<std::pair<std::size_t, NoteBarHitZone>> hit = hitNoteBarZone(
        geometry_.bars, event->position().x(), event->position().y(), rowHeight_, scrollY_);
    if (!hit) {
        if (const std::optional<NotesLanePlace> place =
                notesLaneCellAt(*played(), rows_, rowHeight_, scrollY_, event->position().x(),
                                event->position().y(), static_cast<std::size_t>(currentTrack()),
                                document_->caret().staff, fixedStep())) {
            insertNote(*place);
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
            const double tpp = ticksPerPixelForBar(*played(), bar);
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
        LaneItem::mouseMoveEvent(event);
        return;
    }
    const double dx = event->position().x() - drag_.pressPos.x();
    const double dy = event->position().y() - drag_.pressPos.y();
    const double distance =
        drag_.zone == NoteBarHitZone::RightEdge ? std::abs(dx) : std::hypot(dx, dy);
    if (!drag_.moved && distance >= kDragThresholdPx) {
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
        LaneItem::mouseReleaseEvent(event);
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
    LaneItem::mouseUngrabEvent();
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
        LaneItem::keyPressEvent(event);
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

    LaneItem::keyPressEvent(event);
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
    drawSubdivisions(painter);
    drawSelectionBand(painter);
    if (!insertionPreview_.isEmpty() && !drag_.pressed) {
        QColor fill = accent_;
        fill.setAlphaF(0.15f);
        painter->setPen(QPen(accent_, 1.0));
        painter->setBrush(fill);
        painter->drawRoundedRect(insertionPreview_, 2.0, 2.0);
    }
    drawBars(painter);
    drawLegatoJoins(painter);
    drawPitchLines(painter);
    drawDragLabel(painter);

    emit painted();
}

void NotesLaneView::drawSubdivisions(QPainter* painter) const {
    const auto step = fixedStep();
    if (step == core::Fraction{}) {
        return;
    }
    const auto time = played();
    QColor guide = ink_;
    guide.setAlphaF(0.12f);
    painter->setPen(QPen(guide, 1.0));
    for (const auto& measure : time->measuresInView()) {
        const auto& sig = time->song().measureHeader(measure.measure).timeSignature;
        const double count = (sig.measureLength() / step).toDouble();
        const double start = time->x(measure.start);
        const double spacing = (time->x(measure.end) - start) / count;
        if (spacing < 6.0) {
            continue;
        }
        const auto pulse = sig.pulseLength() / step;
        const auto first = std::max(1, static_cast<int>(std::ceil(-start / spacing)));
        for (int i = first; i < count; ++i) {
            const double x = std::floor(start + i * spacing) + 0.5;
            if (x > width()) {
                break;
            }
            if (i % pulse.numerator() != 0) { // The shared grid already marks pulses.
                painter->drawLine(QPointF(x, 0.0), QPointF(x, height()));
            }
        }
    }
}

void NotesLaneView::drawDragLabel(QPainter* painter) const {
    if (!drag_.moved || drag_.playedMode) {
        return;
    }
    const bool resizing = drag_.zone == NoteBarHitZone::RightEdge;
    const int row = resizing ? drag_.anchorOrigRow : drag_.preview.row;
    if (row < 0 || static_cast<std::size_t>(row) >= rows_.size()) {
        return;
    }
    QString label = rows_[static_cast<std::size_t>(row)].label;
    if (resizing) {
        label += QStringLiteral("  ·  ") + QString::fromStdString(drag_.targetLength.toString());
    }
    const double edge = resizing ? drag_.anchorOrigX + drag_.preview.width : drag_.preview.x;
    const double top = row * rowHeight_ - scrollY_;
    QColor guide = accent_;
    guide.setAlphaF(0.55f);
    painter->setPen(QPen(guide, 1.0));
    painter->drawLine(QPointF(edge, 0.0), QPointF(edge, height()));
    painter->setFont(fittedFont(font_, 16.0));
    const QFontMetricsF metrics(painter->font());
    const double w = metrics.horizontalAdvance(label) + 14.0;
    const double h = metrics.height() + 6.0;
    const double x = std::clamp(edge - w * 0.5, 0.0, std::max(0.0, width() - w));
    const double y = top >= h + 4.0 ? top - h - 4.0 : top + rowHeight_ + 4.0;
    const QRectF box(x, y, w, h);
    painter->setPen(Qt::NoPen);
    painter->setBrush(ink_);
    painter->drawRoundedRect(box, 4.0, 4.0);
    painter->setPen(surface_);
    painter->drawText(box, Qt::AlignCenter, label);
}

void NotesLaneView::drawRowBackgrounds(QPainter* painter) const {
    if (rows_.empty() || !(rowHeight_ > 0.0)) {
        return;
    }
    const int firstRow = std::max(0, static_cast<int>(std::floor(scrollY_ / rowHeight_)));
    const int lastRow = std::min(static_cast<int>(rows_.size()),
                                 static_cast<int>(std::ceil((scrollY_ + height()) / rowHeight_)));
    // Pitch class and scale membership are independent (e.g. F sharp in G).
    QColor accidental = ink_;
    accidental.setAlphaF(surface_.lightnessF() < 0.5f ? 0.085f : 0.065f);
    QColor scale = keyShade_;
    scale.setAlphaF(std::min(0.055f, scale.alphaF()));
    QColor octave = accent_;
    octave.setAlphaF(0.10f);
    const int hoverRow = hoveredIndex_ && *hoveredIndex_ < geometry_.bars.size()
                             ? geometry_.bars[*hoveredIndex_].row
                             : -1;
    QColor guide = accent_;
    guide.setAlphaF(0.13f);

    for (int r = firstRow; r < lastRow; ++r) {
        const PitchRow& row = rows_[static_cast<std::size_t>(r)];
        const qreal y = static_cast<qreal>(r) * rowHeight_ - scrollY_;
        if (!row.drum) {
            const QRectF stripe(0.0, y, width(), rowHeight_);
            if (row.blackKey) {
                painter->fillRect(stripe, accidental);
            }
            if (row.key % 12 == 0) {
                painter->fillRect(stripe, octave);
            } else if (row.inKey) {
                painter->fillRect(stripe, scale);
            }
        } else if (r % 2 == 1) {
            QColor stripe = ink_;
            stripe.setAlphaF(0.025f);
            painter->fillRect(QRectF(0.0, y, width(), rowHeight_), stripe);
        }

        if (r == hoverRow) {
            painter->fillRect(QRectF(0.0, y, width(), rowHeight_), guide);
        }
        const qreal lineY = std::floor(y + rowHeight_) + 0.5;
        const bool octaveEdge = !row.drum && row.key % 12 == 0;
        QColor rowLine = octaveEdge ? accent_ : lineColour_;
        rowLine.setAlphaF(octaveEdge ? 0.34f : 0.32f);
        painter->setPen(QPen(rowLine, 1.0));
        painter->drawLine(QPointF(0.0, lineY), QPointF(width(), lineY));
    }
}

void NotesLaneView::drawSelectionBand(QPainter* painter) const {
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

        // A grip marks the editable end without widening its hit zone.
        const bool grip = (hovered || bar.selected || bar.atCaret) && !bar.grace && !bar.legato &&
                          !bar.tremolo && !bar.trill && w >= 9.0 && h >= 8.0;
        if (grip) {
            const double gripX = x + w - std::min(4.0, w * 0.2);
            painter->setPen(QPen(fg, 1.5, Qt::SolidLine, Qt::RoundCap));
            painter->drawLine(QPointF(gripX, y + 3.0), QPointF(gripX, y + h - 3.0));
        }
        const qreal rightPad = grip ? 8.0 : 2.0;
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
            const qreal avail = w - leftPad - rightPad;
            const qreal fretReserve =
                wantsFretLabel ? metrics.horizontalAdvance(QString::number(bar.fret)) + 5.0 : 0.0;
            if (avail >= pmW + 2.0 + fretReserve) {
                QColor pmCol = fg;
                pmCol.setAlphaF(0.85f);
                painter->setPen(pmCol);
                drawLabel(*painter, QRectF(x + leftPad, y, pmW + 1.0, h), Qt::AlignLeft, pm,
                          metrics);
                leftPad += pmW + 3.0;
            }
        }

        // Reuse the spelling in the key strip. Preserve the string/fret
        // annotation on short bars and skip dense repeated strokes.
        const qreal room = w - leftPad - rightPad;
        if (bar.firstStroke && !bar.tremolo && !bar.trill && !bar.deadNote &&
            !bar.hasCustomTiming() && !bar.grace && room >= (wantsFretLabel ? 70.0 : 20.0) &&
            bar.row >= 0 && static_cast<std::size_t>(bar.row) < rows_.size()) {
            const auto& pitch = rows_[static_cast<std::size_t>(bar.row)].label;
            const qreal advance = metrics.horizontalAdvance(pitch);
            if (advance + (wantsFretLabel ? 42.0 : 4.0) <= room) {
                painter->setPen(fg);
                drawLabel(*painter, QRectF(x + leftPad + 2.0, y, advance + 1.0, h), Qt::AlignLeft,
                          pitch, metrics);
                leftPad += advance + 6.0;
            }
        }
        bool drewFretLabel = false;
        if (wantsFretLabel && w >= 10.0) {
            const qreal availW = w - leftPad - rightPad;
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
                    drawLabel(*painter, QRectF(x + leftPad, y, availW, h), Qt::AlignHCenter, text,
                              metrics);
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
        const QColor ivory = darkSurface ? surface_.lighter(155) : surface_;
        const QColor ebony = darkSurface ? surface_.darker(190) : ink_;
        const qreal keyWidth = std::max(0.0, width() - std::clamp(width() * 0.40, 42.0, 62.0));
        const qreal blackWidth = keyWidth * 0.76;
        QFont octaveFont = baseFont;
        octaveFont.setWeight(QFont::Bold);
        const QFontMetricsF octaveMetrics(octaveFont);
        QColor tint = keyShade_;
        tint.setAlphaF(0.16f);
        QColor edge = lineColour_;
        edge.setAlphaF(0.68f);
        QColor gloss(Qt::white);
        gloss.setAlphaF(0.17f);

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

            const bool octave = row.key % 12 == 0;
            const qreal bottom = std::floor(y + rowH) + 0.5;
            painter->fillRect(QRectF(0.0, y, keyWidth, rowH), ivory);
            painter->setPen(QPen(edge, 1.0));
            if (row.blackKey) {
                // Natural keys meet halfway behind each raised accidental.
                painter->drawLine(QPointF(blackWidth, y + rowH / 2.0),
                                  QPointF(keyWidth, y + rowH / 2.0));
                painter->setBrush(ebony);
                painter->setPen(Qt::NoPen);
                painter->drawRoundedRect(QRectF(-3.0, y + 0.75, blackWidth + 3.0, rowH - 1.5), 2.0,
                                         2.0);
                if (rowH >= 9.0 && blackWidth > 6.0) {
                    painter->fillRect(QRectF(0.0, y + 2.0, blackWidth - 3.0, 1.0), gloss);
                }
            } else if (r + 1 == static_cast<int>(rows.size()) ||
                       !rows[static_cast<std::size_t>(r + 1)].blackKey) {
                painter->drawLine(QPointF(0.0, bottom), QPointF(keyWidth, bottom));
            }
            if (octave) {
                painter->fillRect(QRectF(keyWidth, y, width() - keyWidth, rowH), tint);
            }
            if (row.inKey) {
                painter->fillRect(QRectF(keyWidth, y + 1.0, 2.0, rowH - 2.0), accent_);
            }
            painter->setFont(octave ? octaveFont : baseFont);
            painter->setPen(octave ? accent_ : row.inKey ? ink_ : inkSoft_);
            const qreal textW = std::max(0.0, width() - keyWidth - 6.0);
            const auto& measure = octave ? octaveMetrics : metrics;
            painter->drawText(QRectF(keyWidth + 3.0, y, textW, rowH), Qt::AlignCenter,
                              measure.elidedText(row.label, Qt::ElideRight, textW));
            painter->setPen(QPen(octave ? accent_ : edge, 1.0));
            painter->drawLine(QPointF(keyWidth, bottom), QPointF(width(), bottom));
        }
    }

    painter->setPen(QPen(lineColour_, 1.0));
    painter->drawLine(QPointF(width() - 0.5, 0.0), QPointF(width() - 0.5, height()));

    emit painted();
}

} // namespace ghostnote::app
