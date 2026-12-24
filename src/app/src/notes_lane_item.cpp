// SPDX-License-Identifier: AGPL-3.0-or-later
#include "notes_lane_item.hpp"

#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/edit_names.hpp>
#include <ghostnote/core/edit_places.hpp>
#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/percussion.hpp>
#include <ghostnote/core/piano_roll.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tie_chain.hpp>

#include "instrument_view.hpp"
#include "roll_guide_item.hpp"
#include "score_document.hpp"
#include <QCursor>
#include <QFocusEvent>
#include <QFontMetricsF>
#include <QHoverEvent>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLineF>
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

/// A written length as its note is called: "Eighth", "Dotted quarter".
QString lengthText(const core::Fraction& length) {
    static constexpr std::array<const char*, 7> kNames{
        QT_TRANSLATE_NOOP("ghostnote::app::NotesLaneView", "Whole"),
        QT_TRANSLATE_NOOP("ghostnote::app::NotesLaneView", "Half"),
        QT_TRANSLATE_NOOP("ghostnote::app::NotesLaneView", "Quarter"),
        QT_TRANSLATE_NOOP("ghostnote::app::NotesLaneView", "Eighth"),
        QT_TRANSLATE_NOOP("ghostnote::app::NotesLaneView", "Sixteenth"),
        QT_TRANSLATE_NOOP("ghostnote::app::NotesLaneView", "Thirty-second"),
        QT_TRANSLATE_NOOP("ghostnote::app::NotesLaneView", "Sixty-fourth")};
    core::Fraction plain(1, 1);
    for (const char* name : kNames) {
        const QString text = NotesLaneView::tr(name);
        if (length == plain) {
            return text;
        }
        if (length == plain * core::Fraction(3, 2)) {
            return NotesLaneView::tr("%1, dotted").arg(text);
        }
        if (length == plain * core::Fraction(2, 3)) {
            return NotesLaneView::tr("%1, triplet").arg(text);
        }
        plain /= 2;
    }
    return QString::fromStdString(length.toString());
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
    connect(this, &NotesLaneView::aidsChanged, this, [this] {
        fitted_ = true; // each view starts with the rows that suit it
        scrolled_ = false;
        followPending_ = true;
        pendingCentre_ = true;
        soloString_ = pointedString_ = 0;
        cancelDrag();
        invalidateRows();
        emit rowsChanged();
        emit rowHeightChanged();
    });
    connect(this, &NotesLaneView::looksChanged, this, [this] { update(); });
    connect(this, &NotesLaneView::stringsLooked, this, [this] { update(); });
    connect(this, &NotesLaneView::runningChanged, this, &NotesLaneView::updateLit);
    connect(this, &NotesLaneView::roomChanged, this, &NotesLaneView::polish);
}

void NotesLaneView::countPaint() {
    notesLanePaints.fetch_add(1);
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
        connect(axis_, &TimeAxis::viewChanged, this, [this] {
            followPending_ = true;
            invalidateGeometry();
        });
        connect(axis_, &TimeAxis::cursorChanged, this, &NotesLaneView::updateLit);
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
    cancelDrag(); // let go over the other song, it would edit that one
    if (document_ != nullptr) {
        disconnect(document_, nullptr, this, nullptr);
    }
    document_ = document;
    lastCaretTrack_ = currentTrack();
    lastKey_ = currentKey();
    pendingCentre_ = true;
    scrolled_ = false;
    if (document_ != nullptr) {
        connect(document_, &ScoreDocument::songChanged, this, [this] {
            cancelDrag(); // what it holds may be another note now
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
                    scrolled_ = false;
                    soloString_ = pointedString_ = 0;
                }
                lastCaretTrack_ = trackNow;
                lastKey_ = keyNow;
                invalidateRows();
            }
        });
        connect(document_, &ScoreDocument::caretChanged, this, [this] {
            const int trackNow = currentTrack();
            const core::KeySignature keyNow = currentKey();
            const core::Tuning* const tuningNow = currentTuning();
            if (trackNow != lastCaretTrack_ || keyNow != lastKey_ ||
                (tuningNow != nullptr) != tuning_.has_value() ||
                (tuningNow != nullptr && *tuningNow != *tuning_)) {
                if (trackNow != lastCaretTrack_) {
                    pendingCentre_ = true;
                    scrolled_ = false;
                    soloString_ = pointedString_ = 0;
                }
                lastCaretTrack_ = trackNow;
                lastKey_ = keyNow;
                invalidateRows();
            } else {
                invalidateGeometry();
            }
        });
        connect(document_, &ScoreDocument::selectionChanged, this, [this] {
            if (!drag_.pressed) {
                selectedPass_.reset(); // chosen somewhere else: no time through it is
            }
            invalidateGeometry();
        });
        // The caret moves with every selection and every edit.
        connect(document_, &ScoreDocument::caretChanged, this, &NotesLaneView::chosenNotesChanged);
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
    constexpr std::array choices{0, 4, 8, 12, 16, 24, 32, 64}; // 12 and 24, triplets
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
    fitted_ = false;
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
    polish(); // what is out of view is counted again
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
    ghost_.reset();
    rowsDirty_ = true;
    geometryDirty_ = true;
    if (!isVisible()) {
        return;
    }
    ensureRows();
    polish();
    update();
}

void NotesLaneView::invalidateGeometry() {
    ghost_.reset();
    geometryDirty_ = true;
    if (isVisible()) {
        polish();
        update();
    }
}

void NotesLaneView::updatePolish() {
    LaneItem::updatePolish();
    if (isVisible()) {
        ensureGeometry();
        countHidden();
        updateLit();
    }
}

const core::Tuning* NotesLaneView::currentTuning() const {
    if (!hasSongAndSequence()) {
        return nullptr;
    }
    const auto track = static_cast<std::size_t>(currentTrack());
    const core::Song& song = *axis_->song();
    const core::Caret& caret = document_->caret();
    return track < song.trackCount() && caret.staff < song.track(track).staffCount() &&
                   caret.measure < song.measureCount()
               ? song.track(track).staff(caret.staff).tuningAt(caret.measure)
               : nullptr;
}

void NotesLaneView::ensureRows() {
    if (!rowsDirty_) {
        return;
    }
    rowsDirty_ = false;
    std::vector<PitchRow> nextRows;
    if (hasSongAndSequence()) {
        const auto track = static_cast<std::size_t>(currentTrack());
        const core::Song& song = *axis_->song();
        const core::Caret& caret = document_->caret();
        lastKey_ = currentKey();
        const core::Tuning* const tuning = currentTuning();
        tuning_ = tuning != nullptr ? std::optional(*tuning) : std::nullopt;
        stringCount_ = tuning != nullptr ? tuning->stringCount() : 0;
        openKeys_.clear();
        for (int string = 1; aids() && string <= stringCount_; ++string) {
            openKeys_.push_back(tuning->openString(string).midiNumber() +
                                song.track(track).staff(caret.staff).capo());
        }
        if (aids() && (byStrings_ || tablature_)) {
            nextRows = notesLaneStringRows(song, track, caret.staff, caret.measure, lastKey_);
        } else {
            nextRows = notesLaneRows(*axis_->sequence(), song, track, lastKey_, folded_);
        }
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
        const NotesLaneInitialView view =
            notesLaneInitialView(rows_, height(), caretFocusKey(), *axis_->sequence(), track,
                                 fitted_ ? std::nullopt : std::optional<double>{rowHeight_});
        followPending_ = true;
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
    signs_.clear(); // they name bars of the one before
    pointedSign_.reset();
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
    selectedBars_ = document_->rollSelection().size();
    if (activeDrag != nullptr) {
        placeDragged();
    }
    if (followPending_) {
        followPending_ = false;
        followNotes();
    }
}

// Until the rows are scrolled by hand, those that show the most notes of the
// passage in view, and always whole rows.
void NotesLaneView::followNotes() {
    if (!fitted_ || scrolled_ || drag_.pressed || showsStrings() || !(maxScrollY() > 0.0)) {
        return;
    }
    std::vector<int> counts(rows_.size(), 0);
    int total = 0;
    std::optional<int> chosen;
    for (const NoteBar& bar : geometry_.bars) {
        if (!bar.ghost && bar.row >= 0 && inTime(bar)) {
            ++counts[static_cast<std::size_t>(bar.row)];
            ++total;
            if (bar.selected && !chosen) {
                chosen = bar.row;
            }
        }
    }
    const auto fit = static_cast<std::size_t>(std::max(1.0, std::floor(height() / rowHeight_)));
    if (total == 0 || fit >= rows_.size()) {
        return;
    }
    int inside = 0;
    int best = -1;
    std::size_t first = 0;
    std::size_t last = 0;
    for (std::size_t row = 0; row < rows_.size(); ++row) {
        inside += counts[row];
        if (row + 1 < fit) {
            continue;
        }
        const std::size_t top = row + 1 - fit;
        if (inside > best) {
            best = inside;
            first = last = top;
        } else if (inside == best && top == last + 1) {
            last = top;
        }
        inside -= counts[top];
    }
    double top = static_cast<double>((first + last) / 2);
    if (chosen) { // the selected note is always seen
        top = std::clamp(top, static_cast<double>(*chosen + 1) - static_cast<double>(fit),
                         static_cast<double>(*chosen));
    }
    const double next = std::clamp(top * rowHeight_, 0.0, maxScrollY());
    if (next != scrollY_) {
        scrollY_ = next;
        update();
        emit scrollYChanged();
    }
}

void NotesLaneView::countHidden() {
    int above = 0;
    int below = 0;
    const double edge = barHeight() / 2.0 - 3.0;
    for (const NoteBar& bar : geometry_.bars) {
        if (bar.ghost || !inTime(bar)) {
            continue;
        }
        const double middle = middleOf(bar);
        above += middle < edge ? 1 : 0;
        below += middle > height() - edge ? 1 : 0;
    }
    if (above != hiddenAbove_ || below != hiddenBelow_) {
        hiddenAbove_ = above;
        hiddenBelow_ = below;
        emit hiddenChanged();
    }
}

void NotesLaneView::showHidden(bool above) {
    ensureGeometry();
    const double edge = barHeight() / 2.0 - 3.0;
    for (const NoteBar& bar : geometry_.bars) {
        const double middle = middleOf(bar);
        if (!bar.ghost && inTime(bar) && (above ? middle < edge : middle > height() - edge)) {
            scrollRows((static_cast<double>(bar.row) + 0.5) * rowHeight_ - height() / 2.0);
            return;
        }
    }
}

void NotesLaneView::scrollRows(double scrollY) {
    scrolled_ = true;
    setScrollY(scrollY);
}

void NotesLaneView::scrollRowsTo(double share) {
    scrollRows(std::clamp(share, 0.0, 1.0) * maxScrollY());
}

std::pair<double, double> NotesLaneView::rowLimits() const noexcept {
    if (showsStrings()) {
        return {14.0, 90.0};
    }
    // At the least, every row in view.
    const double all = rows_.empty() ? 16.0 : height() / static_cast<double>(rows_.size());
    return {std::clamp(all, kMinRowHeight, 16.0), 40.0};
}

void NotesLaneView::zoomRows(double factor, double y) {
    if (!std::isfinite(factor) || !(factor > 0.0) || rows_.empty()) {
        return;
    }
    const double at = std::clamp(y, 0.0, height());
    const double row = (at + scrollY_) / rowHeight_;
    const auto [least, most] = rowLimits();
    scrolled_ = true;
    setRowHeight(std::clamp(rowHeight_ * factor, least, most));
    setScrollY(row * rowHeight_ - at);
}

void NotesLaneView::fitRows() {
    fitted_ = true;
    scrolled_ = false;
    pendingCentre_ = true;
    invalidateRows();
    emit rowHeightChanged();
}

RollGuideView* NotesLaneView::guide() const {
    return guide_;
}

void NotesLaneView::setTwin(NotesLaneView* twin) {
    if (twin == twin_) {
        return;
    }
    if (twin_ != nullptr) {
        disconnect(twin_, &NotesLaneView::ghostChanged, this, nullptr);
    }
    twin_ = twin;
    if (twin != nullptr) {
        connect(twin, &NotesLaneView::ghostChanged, this, [this] { update(); });
    }
    emit twinChanged();
}

void NotesLaneView::setGuide(RollGuideView* guide) {
    if (guide != guide_) {
        guide_ = guide;
        emit guideChanged();
    }
}

int NotesLaneView::pointedKey() const noexcept {
    if (hoveredIndex_ && *hoveredIndex_ < geometry_.bars.size()) {
        return geometry_.bars[*hoveredIndex_].key;
    }
    return ghost_ ? ghost_->key : -1;
}

void NotesLaneView::updateLit() {
    std::vector<std::size_t> lit;
    if (running_ && isVisible() && axis_ != nullptr && axis_->cursorShown() && !geometryDirty_) {
        const auto cursor = static_cast<float>(axis_->cursorX());
        for (std::size_t i = 0; i < geometry_.bars.size(); ++i) {
            const NoteBar& bar = geometry_.bars[i];
            if (!bar.ghost && bar.x <= cursor && cursor < bar.x + bar.width) {
                lit.push_back(i);
            }
        }
    }
    if (lit != lit_) {
        lit_ = std::move(lit);
        emit litChanged();
    }
}

void NotesLaneView::placeDragged() {
    for (NoteBar& bar : geometry_.bars) {
        if (bar.ghost || bar.grace) {
            continue;
        }
        const core::RollNoteRef ref = bar.ref();
        const auto placed = std::ranges::lower_bound( // in the order of the song, as chosen
            drag_.placed, ref, {}, &std::pair<core::RollNoteRef, core::FretPosition>::first);
        if (placed != drag_.placed.end() && placed->first == ref) {
            bar.string = static_cast<std::int8_t>(placed->second.string);
            bar.fret = placed->second.fret;
            if (!showsStrings()) {
                bar.key = rows_[static_cast<std::size_t>(bar.row)].key;
            } else {
                bar.row = placed->second.string - 1;
            }
        }
    }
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
                             fitted_ ? std::nullopt : std::optional<double>{rowHeight_});
    if (view.rowHeight != rowHeight_) {
        rowHeight_ = view.rowHeight;
        invalidateGeometry();
        emit rowHeightChanged();
        emit scrollRangeChanged();
    }
    setScrollY(view.scrollY);
    followPending_ = true;
    polish();
}

void NotesLaneView::scrollVerticalBy(double deltaY) {
    if (!std::isfinite(deltaY)) {
        return;
    }
    scrollRows(scrollY_ + deltaY);
}

std::optional<double> NotesLaneView::handNear(double x) const {
    const double reach = 2.0 * played()->pixelsPerSecond(); // two seconds each way
    double sum = 0.0;
    double weight = 0.0;
    for (const NoteBar& bar : geometry_.bars) {
        const double away = std::abs(static_cast<double>(bar.x) - x);
        if (!bar.ghost && !bar.selected && bar.fret > 0 && away <= reach) {
            const double share = 1.0 / (1.0 + away / reach * 4.0);
            sum += bar.fret * share;
            weight += share;
        }
    }
    return weight > 0.0 ? std::optional(sum / weight) : std::nullopt;
}

QVariantMap NotesLaneView::chosenNotes() const {
    if (!hasSongAndSequence() || !document_->hasRollSelection() || rows_.empty()) {
        return {};
    }
    const core::Song& song = *document_->song();
    const core::RollNoteRef ref = document_->rollSelection().front();
    const core::Note* const note = core::noteAt(song, ref);
    if (note == nullptr) {
        return {};
    }
    const core::Staff& staff = song.track(ref.track).staff(ref.staff);
    const int key = note->pitch.midiNumber();
    const auto row = std::ranges::find(rows_, key, &PitchRow::key);
    QVariantMap told{{QStringLiteral("name"), rows_.front().drum && row != rows_.end()
                                                  ? row->label
                                                  : pitchLabel(key, lastKey_)}};
    const core::Beat& beat = staff.measure(ref.measure).voices.at(ref.voice).beats.at(ref.beat);
    told.insert(QStringLiteral("chord"), beat.notes.size() > 1);
    told.insert(QStringLiteral("strum"), beat.effects.strum == core::Strum::Down ? "down"
                                         : beat.effects.strum == core::Strum::Up ? "up"
                                                                                 : "");
    const core::Tuning* const tuning = staff.tuningAt(ref.measure);
    if (!note->position || tuning == nullptr) {
        return told;
    }
    told.insert(QStringLiteral("string"), static_cast<int>(note->position->string));
    told.insert(QStringLiteral("fret"), static_cast<int>(note->position->fret));
    told.insert(QStringLiteral("dead"), note->effects.deadNote);
    if (document_->rollSelection().size() != 1) {
        return told;
    }
    const auto bar = std::ranges::find_if(
        geometry_.bars, [&](const NoteBar& each) { return !each.ghost && each.ref() == ref; });
    const std::optional<double> hand =
        bar != geometry_.bars.end() ? handNear(static_cast<double>(bar->x)) : std::nullopt;
    // An open string asks nothing of the hand, but a little of the sound.
    const auto far = [&](int fret) {
        return fret == 0 ? 1.5 : std::abs(fret - hand.value_or(0.0));
    };
    std::vector<core::FretPosition> places;
    for (const core::FretPosition& place : tuning->positionsFor(note->pitch, staff.capo())) {
        const bool taken = std::ranges::any_of(beat.notes, [&](const core::Note& other) {
            return &other != note && other.position && other.position->string == place.string;
        });
        const bool onNeck = staff.capo() + place.fret <= kDefaultFretCount;
        if (!taken && onNeck && place.string != note->position->string) {
            places.push_back(place);
        }
    }
    std::ranges::stable_sort(places, {},
                             [&](const core::FretPosition& place) { return far(place.fret); });
    QVariantList list;
    for (const core::FretPosition& place : places) {
        const bool near = hand && list.isEmpty() && far(place.fret) < far(note->position->fret);
        list.append(QVariantMap{{QStringLiteral("string"), static_cast<int>(place.string)},
                                {QStringLiteral("fret"), static_cast<int>(place.fret)},
                                {QStringLiteral("near"), near}});
    }
    told.insert(QStringLiteral("places"), list);
    return told;
}

void NotesLaneView::playOnString(int string) {
    if (!hasSongAndSequence() || document_->rollSelection().size() != 1) {
        return;
    }
    const core::RollNoteRef ref = document_->rollSelection().front();
    const core::Note* const note = core::noteAt(*document_->song(), ref);
    if (note != nullptr && note->position && note->position->string != string) {
        document_->playAcross(ref, string - note->position->string);
    }
}

void NotesLaneView::turnStrum() {
    if (!hasSongAndSequence() || !document_->hasRollSelection()) {
        return;
    }
    document_->changeEffectsOf(document_->rollSelection().front(), core::edit_names::kChangeEffect,
                               [](core::NoteEffects&, core::BeatEffects& beat) {
                                   beat.strum = beat.strum == core::Strum::None ? core::Strum::Down
                                                : beat.strum == core::Strum::Down
                                                    ? core::Strum::Up
                                                    : core::Strum::None;
                               });
}

int NotesLaneView::fretAt(int string, double x) const {
    // As the note before it on the string does, within a measure or so.
    const PlayedTime time = *played();
    const NoteBar* before = nullptr;
    for (const NoteBar& bar : geometry_.bars) {
        if (!bar.ghost && bar.string == string && static_cast<double>(bar.x) <= x + 0.5 &&
            bar.fret >= 0) {
            before = &bar;
        }
    }
    if (before != nullptr) {
        const std::size_t measure = time.sequence().playedMeasureAt(time.seconds(x));
        const std::size_t from =
            time.sequence().playedMeasureAt(time.seconds(static_cast<double>(before->x)));
        if (measure <= from + 1) {
            return before->fret;
        }
    }
    if (guide_ != nullptr) {
        const double at = time.seconds(x);
        const std::vector<HandSpan>& hand = guide_->guide().hand;
        const auto next = std::ranges::upper_bound(hand, at, {}, &HandSpan::start);
        if (next != hand.begin()) {
            return std::prev(next)->low;
        }
    }
    return before != nullptr ? before->fret : 0;
}

// The note a click at `pos` asks for, whether or not it can be written there.
std::optional<GhostNote> NotesLaneView::askedAt(const QPointF& pos) const {
    const auto track = static_cast<std::size_t>(currentTrack());
    const core::Caret& caret = document_->caret();
    const auto place = notesLaneCellAt(*played(), rows_, rowHeight_, scrollY_, pos.x(), pos.y(),
                                       track, caret.staff, fixedStep());
    // The sequence may still be of the song before the last edit.
    if (!place || place->measure >= document_->song()->measureCount()) {
        return std::nullopt;
    }
    GhostNote ghost{.place = *place,
                    .x = place->x,
                    .row = static_cast<int>(std::floor((pos.y() + scrollY_) / rowHeight_)),
                    .key = place->key};
    const auto length =
        gridDenominator_ != 0 ? place->step : document_->rollLastDuration().length();
    ghost.width = place->width * (length / place->step).toDouble();
    if (showsStrings()) {
        // The rows are named by the tuning at the caret; the note takes its own.
        const core::Staff& staff = document_->song()->track(track).staff(caret.staff);
        const core::Tuning* const tuning = staff.tuningAt(place->measure);
        ghost.string = ghost.row + 1;
        if (tuning == nullptr || ghost.string > tuning->stringCount()) {
            return std::nullopt;
        }
        ghost.fret = fretAt(ghost.string, ghost.x);
        ghost.key = tuning->openString(ghost.string).midiNumber() + staff.capo() + ghost.fret;
        ghost.place.key = ghost.key;
    }
    return ghost;
}

std::optional<GhostNote> NotesLaneView::ghostAt(const QPointF& pos) const {
    const std::optional<GhostNote> asked = askedAt(pos);
    if (!asked) {
        return std::nullopt;
    }
    GhostNote ghost = *asked;
    if (ghost_ && ghost_->place == ghost.place && ghost_->row == ghost.row) {
        return ghost_; // the same cell: it was asked already
    }
    // What the click would do, asked of the edit itself.
    const auto track = static_cast<std::size_t>(currentTrack());
    const core::Caret& caret = document_->caret();
    const core::Entry entry =
        core::addRollNote(*document_->song(),
                          {.track = track,
                           .staff = caret.staff,
                           .measure = ghost.place.measure,
                           .voice = caret.voice,
                           .offset = ghost.place.offset},
                          ghost.key, document_->rollDurationFor(gridDenominator_),
                          showsStrings() ? std::optional(ghost.string) : std::nullopt);
    if (entry.refused || entry.command == nullptr) {
        return std::nullopt;
    }
    if (stringCount_ > 0 && !showsStrings()) {
        const core::Staff& staff = document_->song()->track(track).staff(caret.staff);
        ghost.string = entry.caret.string;
        if (const core::Tuning* const tuning = staff.tuningAt(ghost.place.measure);
            tuning != nullptr && ghost.string >= 1 && ghost.string <= tuning->stringCount()) {
            ghost.fret = ghost.key - staff.capo() - tuning->openString(ghost.string).midiNumber();
        }
    }
    return ghost;
}

void NotesLaneView::point(const QString& kind, const QString& name) {
    if (kind != pointing_ || name != pointedName_) {
        pointing_ = kind;
        pointedName_ = name;
        emit pointingChanged();
    }
}

QString NotesLaneView::noteName(const NoteBar& bar) const {
    QString name = rows_.front().drum ? rows_[static_cast<std::size_t>(bar.row)].label
                                      : pitchLabel(bar.key, lastKey_);
    if (bar.string > 0 && bar.fret >= 0) {
        name += QStringLiteral(" \u00B7 ") +
                tr("string %1, fret %2").arg(static_cast<int>(bar.string)).arg(bar.fret);
    }
    if (bar.inVoices) {
        name += QStringLiteral(" \u00B7 ") + tr("voice %1").arg(bar.voice + 1);
    }
    return name;
}

void NotesLaneView::updateHover() {
    if (drag_.pressed && drag_.moved) {
        setCursor(drag_.empty                               ? Qt::CrossCursor
                  : drag_.bendPoint != 0                    ? Qt::SizeVerCursor
                  : drag_.zone == NoteBarHitZone::RightEdge ? Qt::SizeHorCursor
                                                            : Qt::ClosedHandCursor);
        return;
    }
    if (!hovering_ || !hasSongAndSequence()) {
        return;
    }
    ensureGeometry();
    const std::optional<std::size_t> sign = signAt(hoverPos_);
    const std::optional<std::pair<std::size_t, NoteBarHitZone>> hit =
        sign ? std::nullopt
             : hitNoteBarZone(geometry_.bars, hoverPos_.x(), hoverPos_.y(), rowHeight_, scrollY_);
    const std::optional<std::size_t> index = hit ? std::optional{hit->first} : std::nullopt;
    std::optional<GhostNote> ghost;
    if (!hit && !sign && !playedMode_ && !document_->hasRollSelection()) {
        ghost = ghostAt(hoverPos_);
    }
    if (index != hoveredIndex_ || ghost != ghost_ || sign != pointedSign_) {
        hoveredIndex_ = index;
        ghost_ = ghost;
        pointedSign_ = sign;
        update();
        emit ghostChanged();
    }
    if (sign) {
        const NotesSign& at = signs_[*sign];
        const NoteBar& bar = geometry_.bars[at.bar];
        switch (at.kind) {
        case NotesSign::Kind::BendPoint:
            setCursor(Qt::SizeVerCursor);
            point(QStringLiteral("bend"), tr("Bend"));
            return;
        case NotesSign::Kind::Bend:
            point(QStringLiteral("join"), tr("Bend: %1").arg(bendText(bar.bend)));
            break;
        case NotesSign::Kind::HammerOn:
            point(QStringLiteral("join"), tr("Hammer-on: joined going up, without the pick"));
            break;
        case NotesSign::Kind::PullOff:
            point(QStringLiteral("join"), tr("Pull-off: joined going down, without the pick"));
            break;
        case NotesSign::Kind::Slide:
            point(QStringLiteral("join"), tr("Slide: the finger glides to the next note"));
            break;
        }
        setCursor(Qt::PointingHandCursor);
        return;
    }
    if (!hit) {
        unsetCursor();
        if (document_->hasRollSelection()) {
            point(QStringLiteral("clear"), {});
        } else if (ghost) {
            NoteBar bar{.string = static_cast<std::int8_t>(ghost->string), .key = ghost->key};
            bar.row = ghost->row;
            bar.fret = ghost->fret;
            point(QStringLiteral("free"), noteName(bar));
        } else {
            point(QStringLiteral("taken"), {});
        }
        return;
    }
    const NoteBar& bar = geometry_.bars[hit->first];
    if (bar.ghost) {
        setCursor(Qt::PointingHandCursor);
        const core::Song& song = *document_->song();
        point(QStringLiteral("other"), bar.track < song.trackCount()
                                           ? QString::fromStdString(song.track(bar.track).name())
                                           : QString());
    } else if (hit->second == NoteBarHitZone::RightEdge) {
        setCursor(Qt::SizeHorCursor);
        point(QStringLiteral("edge"), noteName(bar));
    } else {
        setCursor(Qt::OpenHandCursor);
        point(QStringLiteral("note"), noteName(bar));
    }
}

void NotesLaneView::cancelDrag() {
    const bool hadDrag = drag_.pressed || drag_.moved;
    if (drag_.pressed) {
        setKeepMouseGrab(false);
    }
    drag_ = DragState{};
    band_ = {};
    dragText_.clear();
    refusedStrings_ = 0;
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
            const double late = (previewX - writtenX) / time.pixelsPerSecond() * 1000.0;
            dragText_ = targetStartOffset == 0
                            ? tr("On time")
                            : tr("%1%2 ms")
                                  .arg(late > 0 ? QStringLiteral("+") : QStringLiteral("\u2212"))
                                  .arg(std::abs(std::lround(late)));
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
            dragText_ = tr("%1 ms").arg(std::lround(previewW / time.pixelsPerSecond() * 1000.0));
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
        drag_.strings = showsStrings() ? row - drag_.anchorOrigRow : 0;
        if (drag_.targetPlace) {
            drag_.targetPlace->key =
                showsStrings() ? drag_.anchorBar.key : rows_[static_cast<std::size_t>(row)].key;
        }
        drag_.preview.x = drag_.targetPlace ? drag_.targetPlace->x : desiredX;
        drag_.preview.deltaX = drag_.preview.x - drag_.anchorOrigX;
        drag_.preview.row = row;
        drag_.preview.deltaRow = row - drag_.anchorOrigRow;
        if (drag_.targetPlace) {
            previewMove(*drag_.targetPlace, drag_.strings);
        }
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
        dragText_ = lengthText(drag_.targetLength);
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
    contextPlace_ = askedAt(pos);
    emit contextMenuRequested(pos.x(), pos.y(), false, false, contextPlace_.has_value());
}

void NotesLaneView::addContextNote() {
    if (!hasSongAndSequence() || !contextPlace_) {
        return;
    }
    const GhostNote note = *contextPlace_;
    contextPlace_.reset();
    insertNote(note.place, note.string);
}

void NotesLaneView::insertNote(const NotesLanePlace& place, int string) {
    document_->addRollNoteAt(
        currentTrack(), static_cast<int>(document_->caret().staff), static_cast<int>(place.measure),
        static_cast<int>(document_->caret().voice), static_cast<int>(place.offset.numerator()),
        static_cast<int>(place.offset.denominator()), place.key, playedMode_ ? 0 : gridDenominator_,
        string);
}

void NotesLaneView::pasteAtContext() {
    if (!hasSongAndSequence()) {
        return;
    }
    if (document_->canPasteNotes()) {
        std::optional<core::RollPlace> at;
        if (contextPlace_) {
            at = core::RollPlace{.track = static_cast<std::size_t>(currentTrack()),
                                 .staff = document_->caret().staff,
                                 .measure = contextPlace_->place.measure,
                                 .voice = document_->caret().voice,
                                 .offset = contextPlace_->place.offset};
            contextPlace_.reset();
        }
        document_->pasteNotes(at);
        return;
    }
    if (contextPlace_) {
        const NotesLanePlace place = contextPlace_->place;
        contextPlace_.reset();
        document_->caretToNote(currentTrack(), static_cast<int>(document_->caret().staff),
                               static_cast<int>(place.measure),
                               static_cast<int>(document_->caret().voice), 0, 1);
    }
    document_->paste(false);
}

void NotesLaneView::copyNotes() {
    if (hasSongAndSequence()) {
        document_->copyNotes();
    }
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
        if (fitted_ && !scrolled_ && newGeometry.height() != oldGeometry.height()) {
            pendingCentre_ = true;
        }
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
            dropOthers();
            ghost_.reset();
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
    if (hoveredIndex_ || ghost_ || pointedSign_) {
        ghost_.reset();
        hoveredIndex_.reset();
        pointedSign_.reset();
        update();
        emit ghostChanged();
    }
    point({}, {});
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
    cancelDrag(); // one whose release never came
    ensureGeometry();
    if (const std::optional<std::size_t> sign = signAt(event->position())) {
        pressSign(signs_[*sign], event->position());
        event->accept();
        return;
    }
    const std::optional<std::pair<std::size_t, NoteBarHitZone>> hit = hitNoteBarZone(
        geometry_.bars, event->position().x(), event->position().y(), rowHeight_, scrollY_);
    if (!hit) {
        // A click writes a note, or lets the selection go; a drag selects.
        drag_ = DragState{.pressed = true, .pressPos = event->position(), .empty = true};
        if ((event->modifiers() & (Qt::ShiftModifier | Qt::ControlModifier)) != 0) {
            drag_.before = document_->rollSelection();
        }
        setKeepMouseGrab(true);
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
    drag_.pressed = true; // the selection is the click's own
    selectedPass_ = bar.pass;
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

// The one drawn last, but of points of a bend that touch, the nearest.
std::optional<std::size_t> NotesLaneView::signAt(const QPointF& pos) const {
    std::optional<std::size_t> found;
    const auto far = [&](std::size_t i) {
        return QLineF(signs_[i].box.center(), pos).length();
    };
    for (std::size_t i = signs_.size(); i-- > 0;) {
        if (signs_[i].box.contains(pos) &&
            (!found ||
             (signs_[i].kind == NotesSign::Kind::BendPoint &&
              signs_[*found].kind == NotesSign::Kind::BendPoint && far(i) < far(*found)))) {
            found = i;
        }
    }
    return found;
}

// A sign stands for its notes: a press selects them. A point of a bend is moved.
void NotesLaneView::pressSign(const NotesSign& sign, const QPointF& pos) {
    const NoteBar bar = geometry_.bars[sign.bar];
    if (sign.kind == NotesSign::Kind::BendPoint) {
        const core::Note* const note = core::noteAt(*document_->song(), bar.ref());
        if (note == nullptr) {
            return;
        }
        drag_ = DragState{.pressed = true,
                          .anchorRef = bar.ref(),
                          .pressPos = pos,
                          .anchorBar = bar,
                          .bendPoint = sign.other,
                          .bend = note->effects.bend.points()};
        setKeepMouseGrab(true);
        return;
    }
    std::vector<core::RollNoteRef> notes{bar.ref()};
    if (sign.other != sign.bar) {
        notes.push_back(geometry_.bars[sign.other].ref());
    }
    selectedPass_ = bar.pass;
    document_->setRollSelection(std::move(notes), bar.ref());
}

void NotesLaneView::moveBand(const QPointF& pos) {
    const QRectF band =
        QRectF(drag_.pressPos, pos).normalized() & QRectF(0.0, 0.0, width(), height());
    std::vector<core::RollNoteRef> notes = drag_.before;
    for (const NoteBar& bar : geometry_.bars) {
        const double middle = middleOf(bar);
        if (!bar.ghost && !bar.grace && bar.firstStroke &&
            static_cast<double>(bar.x + bar.width) > band.left() &&
            static_cast<double>(bar.x) < band.right() && middle > band.top() - 4.0 &&
            middle < band.bottom() + 4.0) {
            notes.push_back(bar.ref());
        }
    }
    band_ = band;
    if (const auto now = played()) {
        selectedPass_ = static_cast<std::uint32_t>(
            now->sequence().playedMeasureAt(now->seconds(band.center().x())));
    }
    if (notes.empty()) {
        document_->clearRollSelection();
    } else {
        const core::RollNoteRef first = notes.front();
        std::ranges::sort(notes);
        const auto twice = std::ranges::unique(notes); // a note played twice is one
        notes.erase(twice.begin(), twice.end());
        if (notes != document_->rollSelection()) {
            document_->setRollSelection(std::move(notes), first);
        }
    }
    update();
}

void NotesLaneView::moveBend(const QPointF& pos) {
    const core::Note* const note = core::noteAt(*document_->song(), drag_.anchorRef);
    if (note == nullptr || drag_.bendPoint >= note->effects.bend.points().size()) {
        return;
    }
    const std::vector<core::BendPoint>& was = note->effects.bend.points();
    const std::size_t at = drag_.bendPoint;
    // As far as the hand goes, in quarters of a tone.
    const double cents =
        showsStrings() ? 200.0 / std::min(12.0, rowHeight_ * 0.28) : 100.0 / rowHeight_;
    const double rise = (drag_.pressPos.y() - pos.y()) * cents;
    drag_.bend = was;
    if (std::abs(rise) >= 12.5) { // moved along only, it stays as high as it is
        drag_.bend[at].cents =
            std::clamp(static_cast<int>(std::lround((was[at].cents + rise) / 25.0)) * 25,
                       std::min(was[at].cents, 0), std::max(was[at].cents, 400));
    }
    if (at + 1 < was.size() && drag_.anchorBar.width > 1.0F) {
        const int by = static_cast<int>(std::lround(
            (pos.x() - drag_.pressPos.x()) / static_cast<double>(drag_.anchorBar.width) * 100.0));
        const int least = was[at - 1].position + 3;
        const int most = was[at + 1].position - 3;
        if (by != 0 && least <= most) { // between close ones it only goes up and down
            drag_.bend[at].position = std::clamp(was[at].position + by, least, most);
        }
    }
    const int top = drag_.bend[at].cents;
    dragText_ = top == 0 ? tr("No bend") : tr("Bend: %1").arg(bendText(top));
    update();
}

void NotesLaneView::writeNoteAt(const QPointF& pos) {
    ensureGeometry();
    ghost_.reset();
    const std::optional<GhostNote> note = askedAt(pos);
    if (!note) {
        return;
    }
    // Refused, the edit itself says why.
    const std::size_t time = played()->sequence().playedMeasureAt(played()->seconds(note->x));
    drag_.pressed = true; // so that the time through it stays
    insertNote(note->place, note->string);
    drag_.pressed = false;
    selectedPass_ = static_cast<std::uint32_t>(time);
}

// What the move would come to, asked of the edit that ends it: the strings and
// frets the notes take, or why they cannot go there.
void NotesLaneView::previewMove(const NotesLanePlace& to, int strings) {
    const core::Song& song = *document_->song();
    const core::Note* const note = core::noteAt(song, drag_.anchorRef);
    if (note == nullptr || to.measure >= song.measureCount() ||
        (drag_.asked && drag_.asked->first == to && drag_.asked->second == strings)) {
        return;
    }
    drag_.asked = std::pair{to, strings};
    drag_.placed.clear();
    refusedStrings_ = 0;
    const core::NoteGroupEdit edit =
        core::moveNotesAcross(song, drag_.preview.targets,
                              core::writtenDistance(song, drag_.anchorRef, to.measure, to.offset),
                              strings != 0 ? 0 : to.key - note->pitch.midiNumber(), strings);
    const core::KeySignature key = lastKey_;
    const bool drum = rows_.front().drum;
    if (edit.refused) {
        dragText_ = ScoreDocument::refusalText(*edit.refused);
        drag_.refused = true;
        if (strings != 0) {
            const int string = drag_.anchorOrigRow + 1 + strings;
            refusedStrings_ = string > 0 && string < 32 ? 1U << static_cast<unsigned>(string) : 0U;
        }
        return;
    }
    drag_.refused = false;
    const core::Staff& staff = song.track(drag_.anchorRef.track).staff(drag_.anchorRef.staff);
    dragText_ = drum ? rows_[static_cast<std::size_t>(drag_.preview.row)].label
                     : pitchLabel(strings != 0 ? note->pitch.midiNumber() : to.key, key);
    if (const core::Tuning* const tuning = staff.tuningAt(to.measure)) {
        const std::size_t count = std::min(edit.notes.size(), drag_.preview.targets.size());
        for (std::size_t i = 0; i < count; ++i) {
            const core::Note* const from = core::noteAt(song, drag_.preview.targets[i]);
            const int string = edit.notes[i].string;
            if (from == nullptr || string < 1 || string > tuning->stringCount()) {
                continue;
            }
            const int sounds =
                from->pitch.midiNumber() + (strings != 0 ? 0 : to.key - note->pitch.midiNumber());
            const core::FretPosition at{
                .string = static_cast<std::int8_t>(string),
                .fret = static_cast<std::int8_t>(sounds - staff.capo() -
                                                 tuning->openString(string).midiNumber())};
            drag_.placed.emplace_back(drag_.preview.targets[i], at);
            if (drag_.preview.targets[i] == drag_.anchorRef) {
                dragText_ += QStringLiteral(" \u00B7 ") +
                             tr("string %1, fret %2").arg(at.string).arg(at.fret);
            }
        }
    }
}

void NotesLaneView::mouseMoveEvent(QMouseEvent* event) {
    if (!drag_.pressed || !hasSongAndSequence()) {
        LaneItem::mouseMoveEvent(event);
        return;
    }
    if (drag_.empty || drag_.bendPoint != 0) {
        if (drag_.moved || (event->position() - drag_.pressPos).manhattanLength() >= 4.0) {
            drag_.moved = true;
            hoverPos_ = event->position();
            drag_.empty ? moveBand(event->position()) : moveBend(event->position());
            updateHover();
        }
        event->accept();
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
    if (drag_.empty || drag_.bendPoint != 0) {
        const DragState done = std::exchange(drag_, {});
        band_ = {};
        dragText_.clear();
        if (document_ != nullptr && hasSongAndSequence()) {
            if (done.bendPoint != 0 && done.moved) {
                document_->setNoteBend(done.anchorRef, core::BendCurve(done.bend));
            } else if (done.empty && !done.moved) {
                if (document_->hasRollSelection()) {
                    document_->clearRollSelection();
                } else if (playedMode_) {
                    if (const auto place = notesLaneCellAt(*played(), rows_, rowHeight_, scrollY_,
                                                           done.pressPos.x(), done.pressPos.y(),
                                                           static_cast<std::size_t>(currentTrack()),
                                                           document_->caret().staff);
                        place && !showsStrings()) {
                        insertNote(*place);
                    }
                } else {
                    writeNoteAt(done.pressPos);
                }
            }
        }
        hoverPos_ = event->position();
        invalidateGeometry();
        updateHover();
        event->accept();
        return;
    }
    const bool didDrag = drag_.moved;
    const bool dragPlayedMode = drag_.playedMode;
    const bool selectionUpdated = drag_.selectionUpdatedOnPress;
    const NoteBarHitZone zone = drag_.zone;
    const core::RollNoteRef anchorRef = drag_.anchorRef;
    const NoteBar anchorBar = drag_.anchorBar;
    const std::optional<NotesLanePlace> targetPlace = drag_.targetPlace;
    const core::Fraction targetLength = drag_.targetLength;
    const int strings = drag_.strings;
    const int startDeltaTicks = drag_.targetStartDeltaTicks;
    const int targetAnchorPlayedLength = drag_.targetAnchorPlayedLength;
    const int lengthDeltaTicks = drag_.targetLengthDeltaTicks;
    drag_ = DragState{};
    dragText_.clear();
    refusedStrings_ = 0;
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
                static_cast<int>(targetPlace->offset.denominator()), targetPlace->key, strings);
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

// The keys that copy and paste are the lane's while they are for notes, and the
// window's, for measures, otherwise.
bool NotesLaneView::event(QEvent* event) {
    if (event->type() == QEvent::ShortcutOverride && hasSongAndSequence()) {
        const auto& key = static_cast<QKeyEvent&>(*event);
        if (document_->hasRollSelection() &&
            (key.matches(QKeySequence::Copy) || key.matches(QKeySequence::Cut))) {
            event->accept();
            return true;
        }
        if (document_->canPasteNotes() && key.matches(QKeySequence::Paste)) {
            event->accept();
            return true;
        }
    }
    return LaneItem::event(event);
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

    if (document_->hasRollSelection() &&
        (event->matches(QKeySequence::Copy) || event->matches(QKeySequence::Cut))) {
        document_->copyNotes(event->matches(QKeySequence::Cut));
        event->accept();
        return;
    }
    if (document_->canPasteNotes() && event->matches(QKeySequence::Paste)) {
        document_->pasteNotes();
        ensureFocusedRowVisible();
        event->accept();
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
    } else if (key >= Qt::Key_0 && key <= Qt::Key_9 && !ctrl && !alt && !shift && fretted() &&
               document_->rollSelectionCount() == 1) {
        document_->typeDigit(key - Qt::Key_0); // as in the score
        // It stays selected, for a second digit or the next key.
        if (const std::optional<core::RollNoteRef> note = document_->resolveRollFocusRef()) {
            document_->setRollSelection({*note});
        }
        ensureFocusedRowVisible();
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

// ---- PitchHeaderView --------------------------------------------------------

PitchHeaderView::PitchHeaderView(QQuickItem* parent) : PaintedItem(parent) {
    setAntialiasing(true);
    setClip(true);
    setAcceptedMouseButtons(Qt::LeftButton);
    setAcceptHoverEvents(true);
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
        const auto redraw = [this] {
            if (isVisible()) {
                update();
            }
        };
        connect(notesLane_, &NotesLaneView::scrollYChanged, this, redraw);
        connect(notesLane_, &NotesLaneView::litChanged, this, redraw);
        connect(notesLane_, &NotesLaneView::stringsLooked, this, redraw);
        connect(notesLane_, &NotesLaneView::ghostChanged, this, redraw);
        connect(notesLane_, &NotesLaneView::looksChanged, this, redraw);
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

void LitNotesView::setLane(NotesLaneView* lane) {
    if (lane == lane_) {
        return;
    }
    if (lane_ != nullptr) {
        disconnect(lane_, nullptr, this, nullptr);
    }
    lane_ = lane;
    if (lane_ != nullptr) {
        const auto redraw = [this] {
            update();
        };
        connect(lane_, &NotesLaneView::litChanged, this, redraw);
        connect(lane_, &NotesLaneView::scrollYChanged, this, redraw);
        connect(lane_, &NotesLaneView::rowHeightChanged, this, redraw);
    }
    emit laneChanged();
}

void LitNotesView::paint(QPainter* painter) {
    if (lane_ != nullptr) {
        lane_->paintLit(painter);
    }
}

void PitchHeaderView::itemChange(ItemChange change, const ItemChangeData& value) {
    PaintedItem::itemChange(change, value);
    if (change == ItemVisibleHasChanged && value.boolValue) {
        update();
    }
}

void PitchHeaderView::paint(QPainter* painter) {
    pitchHeaderPaints.fetch_add(1);
    painter->fillRect(QRectF(0.0, 0.0, width(), height()), surface_);
    if (notesLane_ != nullptr && !notesLane_->rows().empty() && notesLane_->rowHeight() > 0.0 &&
        width() > 0.0 && height() > 0.0) {
        std::vector<int> lit;
        std::uint32_t litStrings = 0;
        const std::vector<NoteBar>& bars = notesLane_->geometry().bars;
        for (const std::size_t index : notesLane_->lit()) {
            if (index < bars.size()) {
                lit.push_back(bars[index].key);
                litStrings |= bars[index].string > 0 ? 1U << bars[index].string : 0U;
            }
        }
        if (notesLane_->showsStrings()) {
            drawStrings(*painter);
        } else if (notesLane_->rows().front().drum) {
            drawDrums(*painter, lit);
        } else {
            drawKeys(*painter, lit, litStrings);
        }
    }
    painter->setPen(QPen(lineColour_, 1.0));
    painter->drawLine(QPointF(width() - 0.5, 0.0), QPointF(width() - 0.5, height()));
    emit painted();
}

std::pair<int, int> PitchHeaderView::rowsInView() const {
    const double rowH = notesLane_->rowHeight();
    const double scrollY = notesLane_->scrollY();
    return {std::max(0, static_cast<int>(std::floor(scrollY / rowH))),
            std::min(static_cast<int>(notesLane_->rows().size()),
                     static_cast<int>(std::ceil((scrollY + height()) / rowH)))};
}

QFont PitchHeaderView::sized(int pixels, QFont::Weight weight) const {
    QFont own = font_;
    own.setPixelSize(pixels);
    own.setWeight(weight);
    return own;
}

// A string's number on its colour; `ringed` when it sounds, or stands out.
void PitchHeaderView::drawBadge(QPainter& painter, int string, double x, double y, double radius,
                                bool ringed) const {
    painter.setPen(Qt::NoPen);
    painter.setBrush(notesLane_->stringHue(string));
    painter.drawEllipse(QPointF(x, y), radius, radius);
    if (ringed) {
        painter.setPen(QPen(ink_, 1.5));
        painter.setBrush(Qt::NoBrush);
        painter.drawEllipse(QPointF(x, y), radius + 2.5, radius + 2.5);
    }
    painter.setFont(sized(radius > 8.0 ? 12 : radius > 6.0 ? 11 : 9, QFont::Bold));
    painter.setPen(surface_.lightnessF() < 0.5F ? QColor(0x14, 0x13, 0x1c) : QColor(Qt::white));
    painter.drawText(QRectF(x - 10.0, y - 10.0, 20.0, 20.0), Qt::AlignCenter,
                     QString::number(string));
}

void PitchHeaderView::drawStrings(QPainter& painter) const {
    const std::vector<PitchRow>& rows = notesLane_->rows();
    const std::vector<NoteBar>& bars = notesLane_->geometry().bars;
    const double rowH = notesLane_->rowHeight();
    const bool thin = width() < kThinHeader;
    const auto [first, last] = rowsInView();
    for (int r = first; r < last; ++r) {
        const PitchRow& row = rows[static_cast<std::size_t>(r)];
        const double y = r * rowH - notesLane_->scrollY();
        const double middle = y + rowH / 2.0 + notesLane_->drop();
        const auto sounds = std::ranges::find_if(notesLane_->lit(), [&](std::size_t index) {
            return index < bars.size() && bars[index].string == row.string;
        });
        const bool sounding = sounds != notesLane_->lit().end();
        if (notesLane_->litString() == row.string) {
            painter.fillRect(QRectF(0.0, y, width(), rowH), keyShade_);
        }
        painter.setPen(QPen(lineColour_, 1.0));
        painter.drawLine(QPointF(0.0, y + rowH - 0.5), QPointF(width(), y + rowH - 0.5));
        drawBadge(painter, row.string, thin ? 15.0 : 22.0, middle, std::min(9.5, rowH / 2.0 - 1.0),
                  sounding || notesLane_->litString() == row.string);
        painter.setFont(sized(13, QFont::DemiBold));
        painter.setPen(ink_);
        const double left = thin ? 31.0 : 42.0;
        painter.drawText(QRectF(left, middle - 10.0, width() - left, 20.0),
                         Qt::AlignLeft | Qt::AlignVCenter, row.label);
        if (sounding && !thin) {
            painter.setFont(sized(12, QFont::Bold));
            painter.setPen(beat_);
            painter.drawText(QRectF(0.0, middle - 10.0, width() - 8.0, 20.0),
                             Qt::AlignRight | Qt::AlignVCenter,
                             tr("fret %1").arg(bars[*sounds].fret));
        }
    }
}

void PitchHeaderView::drawDrums(QPainter& painter, const std::vector<int>& lit) const {
    const std::vector<PitchRow>& rows = notesLane_->rows();
    const double rowH = notesLane_->rowHeight();
    const bool thin = width() < kThinHeader;
    const auto [first, last] = rowsInView();
    for (int r = first; r < last; ++r) {
        const PitchRow& row = rows[static_cast<std::size_t>(r)];
        const double y = r * rowH - notesLane_->scrollY();
        const double middle = y + rowH / 2.0;
        const bool on = std::ranges::contains(lit, row.key);
        const bool pointed = notesLane_->pointedKey() == row.key;
        if (pointed) {
            painter.fillRect(QRectF(0.0, y, width(), rowH), keyShade_);
        }
        // Its sign: a cross for what is of metal, a circle for a skin.
        const double x = thin ? 7.0 : 12.0;
        painter.setPen(QPen(on ? beat_ : inkSoft_, 1.7));
        painter.setBrush(Qt::NoBrush);
        if (row.cymbal) {
            painter.drawLine(QPointF(x - 3.0, middle - 3.0), QPointF(x + 3.0, middle + 3.0));
            painter.drawLine(QPointF(x - 3.0, middle + 3.0), QPointF(x + 3.0, middle - 3.0));
        } else {
            painter.drawEllipse(QPointF(x, middle), 3.6, 3.6);
        }
        if (rowH >= 11.0) {
            const QFont font = sized(11, on ? QFont::Bold : QFont::Normal);
            const double left = thin ? 14.0 : 22.0;
            painter.setFont(font);
            painter.setPen(on ? beat_ : pointed ? accent_ : ink_);
            painter.drawText(
                QRectF(left, y, width() - left - 2.0, rowH), Qt::AlignLeft | Qt::AlignVCenter,
                QFontMetricsF(font).elidedText(row.label, Qt::ElideRight, width() - left - 3.0));
        }
    }
}

void PitchHeaderView::drawKeys(QPainter& painter, const std::vector<int>& lit,
                               std::uint32_t litStrings) const {
    const std::vector<PitchRow>& rows = notesLane_->rows();
    const double rowH = notesLane_->rowHeight();
    const double scrollY = notesLane_->scrollY();
    const bool thin = width() < kThinHeader;
    const double keyWidth = thin ? 18.0 : 48.0;
    const bool dark = surface_.lightnessF() < 0.5F;
    const QColor ivory = dark ? QColor(0xc9, 0xc7, 0xd6) : QColor(Qt::white);
    const QColor ebony = dark ? QColor(0x14, 0x13, 0x1c) : QColor(0x3a, 0x38, 0x48);
    const QColor edge = dark ? QColor(0x77, 0x75, 0x8a) : lineColour_;
    const int pointed = notesLane_->pointedKey();
    const std::vector<int>& open = notesLane_->openKeys();
    const auto [first, last] = rowsInView();
    const auto rowOf = [&](int key) {
        const auto row = std::ranges::find(rows, key, &PitchRow::key);
        return row == rows.end() ? -1 : static_cast<int>(row - rows.begin());
    };
    std::vector<bool> used(128, false);
    for (const NoteBar& bar : notesLane_->geometry().bars) {
        if (!bar.ghost && bar.key >= 0 && bar.key < 128) {
            used[static_cast<std::size_t>(bar.key)] = true;
        }
    }
    // Rows too low for every name keep those that place the others: the key
    // pointed at, the Cs and the open strings.
    const bool tight = rowH < 11.0;
    std::vector<int> named;
    if (tight) {
        const auto name = [&](int row) {
            if (row >= 0 && std::ranges::none_of(named, [&](int other) {
                    return std::abs(other - row) * rowH < 12.0;
                })) {
                named.push_back(row);
            }
        };
        name(rowOf(pointed));
        for (int r = first; r < last; ++r) {
            if (rows[static_cast<std::size_t>(r)].key % 12 == 0) {
                name(r);
            }
        }
        for (const int key : open) {
            name(rowOf(key));
        }
    }
    painter.setRenderHint(QPainter::Antialiasing, true);
    for (int r = first; r < last; ++r) {
        const PitchRow& row = rows[static_cast<std::size_t>(r)];
        const double y = r * rowH - scrollY;
        const bool on = std::ranges::contains(lit, row.key);
        const bool octave = row.key % 12 == 0;
        painter.fillRect(QRectF(0.0, y, keyWidth, rowH), on && !row.blackKey ? beat_ : ivory);
        painter.setPen(QPen(edge, 1.0));
        if (row.blackKey) {
            painter.drawLine(QPointF(0.0, y + rowH / 2.0), QPointF(keyWidth, y + rowH / 2.0));
            painter.setPen(Qt::NoPen);
            painter.setBrush(on ? beat_ : ebony);
            painter.drawRoundedRect(QRectF(-4.0, y + 0.5, keyWidth * 0.66 + 4.0, rowH - 1.0), 2.0,
                                    2.0);
        } else if (r + 1 == static_cast<int>(rows.size()) ||
                   !rows[static_cast<std::size_t>(r + 1)].blackKey) {
            painter.drawLine(QPointF(0.0, y + rowH - 0.5), QPointF(keyWidth, y + rowH - 0.5));
        }
        const bool here = row.key == pointed;
        if (here) {
            painter.fillRect(QRectF(keyWidth, y, width() - keyWidth, rowH), keyShade_);
        }
        const bool whole = y > -3.0 && y + rowH < height() + 3.0;
        const bool says = tight ? std::ranges::contains(named, r)
                                : row.inKey || here || on ||
                                      used[static_cast<std::size_t>(std::clamp(row.key, 0, 127))];
        if (whole && says && !(thin && row.blackKey && std::ranges::contains(open, row.key))) {
            painter.setFont(sized(11, octave ? QFont::Bold : QFont::Normal));
            painter.setPen(octave ? accent_ : row.inKey ? ink_ : inkSoft_);
            painter.drawText(QRectF(keyWidth + (thin ? 4.0 : 7.0), y + rowH / 2.0 - 8.0,
                                    width() - keyWidth, 16.0),
                             Qt::AlignLeft | Qt::AlignVCenter, row.label);
        }
    }
    // Where each open string starts, in the colour of its line.
    double near = 24.0;
    for (std::size_t a = 0; a < open.size(); ++a) {
        for (std::size_t b = a + 1; b < open.size(); ++b) {
            if (const int apart = std::abs(rowOf(open[a]) - rowOf(open[b])); apart > 0) {
                near = std::min(near, static_cast<double>(apart));
            }
        }
    }
    const double radius =
        std::min(thin ? 7.0 : 8.0, std::max(4.0, std::max(rowH, near * rowH - 1.0) / 2.0));
    for (std::size_t i = 0; i < open.size(); ++i) {
        const int row = rowOf(open[i]);
        const double y = (row + 0.5) * rowH - scrollY;
        if (row < 0 || y < -8.0 || y > height() + 8.0) {
            continue;
        }
        const int string = static_cast<int>(i) + 1;
        drawBadge(painter, string, width() - (thin ? 9.0 : 14.0), y, radius,
                  notesLane_->litString() == string || ((litStrings >> string) & 1U) != 0);
    }
}

// The string under `pos`: a row of the view by strings, or an open string's
// badge beside its key; 0 for none.
int PitchHeaderView::stringAt(const QPointF& pos) const {
    if (notesLane_ == nullptr || notesLane_->rows().empty()) {
        return 0;
    }
    const std::vector<PitchRow>& rows = notesLane_->rows();
    const double rowH = notesLane_->rowHeight();
    if (notesLane_->showsStrings()) {
        const int row = static_cast<int>(std::floor((pos.y() + notesLane_->scrollY()) / rowH));
        return row >= 0 && row < static_cast<int>(rows.size())
                   ? rows[static_cast<std::size_t>(row)].string
                   : 0;
    }
    const std::vector<int>& open = notesLane_->openKeys();
    if (pos.x() < width() - (width() < kThinHeader ? 18.0 : 26.0)) {
        return 0;
    }
    int nearest = 0;
    double best = 9.0;
    for (std::size_t i = 0; i < open.size(); ++i) {
        const auto row = std::ranges::find(rows, open[i], &PitchRow::key);
        if (row == rows.end()) {
            continue;
        }
        const double y =
            (static_cast<double>(row - rows.begin()) + 0.5) * rowH - notesLane_->scrollY();
        if (std::abs(y - pos.y()) <= best) {
            best = std::abs(y - pos.y());
            nearest = static_cast<int>(i) + 1;
        }
    }
    return nearest;
}

void PitchHeaderView::mousePressEvent(QMouseEvent* event) {
    if (notesLane_ == nullptr || notesLane_->rows().empty()) {
        QQuickPaintedItem::mousePressEvent(event);
        return;
    }
    event->accept();
    if (const int string = stringAt(event->position()); string > 0) {
        notesLane_->setProperty("soloString",
                                notesLane_->property("soloString").toInt() == string ? 0 : string);
        const std::vector<int>& open = notesLane_->openKeys();
        if (static_cast<std::size_t>(string) <= open.size()) {
            emit auditionRequested(open[static_cast<std::size_t>(string) - 1]);
        }
        return;
    }
    const int row = static_cast<int>(
        std::floor((event->position().y() + notesLane_->scrollY()) / notesLane_->rowHeight()));
    if (row >= 0 && row < static_cast<int>(notesLane_->rows().size())) {
        emit auditionRequested(notesLane_->rows()[static_cast<std::size_t>(row)].key);
    }
}

void PitchHeaderView::hoverMoveEvent(QHoverEvent* event) {
    const int string = stringAt(event->position());
    if (string != pointed_) {
        pointed_ = string;
        if (notesLane_ != nullptr) {
            notesLane_->setProperty("pointedString", string);
        }
        emit pointedStringChanged();
    }
    event->accept();
}

void PitchHeaderView::hoverLeaveEvent(QHoverEvent* event) {
    if (pointed_ != 0) {
        pointed_ = 0;
        if (notesLane_ != nullptr) {
            notesLane_->setProperty("pointedString", 0);
        }
        emit pointedStringChanged();
    }
    event->accept();
}

} // namespace ghostnote::app
