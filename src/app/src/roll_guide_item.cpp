// SPDX-License-Identifier: AGPL-3.0-or-later
#include "roll_guide_item.hpp"

#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/edit_names.hpp>
#include <ghostnote/core/song.hpp>

#include "score_document.hpp"
#include <QCursor>
#include <QFontMetricsF>
#include <QHoverEvent>
#include <QLocale>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <initializer_list>
#include <utility>

namespace ghostnote::app {

namespace {

std::atomic<int> guidePaints{0};

constexpr double kSections = 16.0;
constexpr double kMeasures = 32.0;
constexpr double kRow = 20.0;
constexpr double kSlimRow = 18.0;
constexpr double kDragStart = 5.0;
constexpr double kPad = 5.0;
/// A narrower position of the hand is a plain block: a view of the whole song
/// has thousands of them.
constexpr double kPlainWidth = 6.0;

QFont sized(const QFont& font, int pixels, QFont::Weight weight) {
    QFont own = font;
    own.setPixelSize(pixels);
    own.setWeight(weight);
    return own;
}

/// The longest of `texts` that fits `room`, told from the longest; none when
/// the shortest does not: half a word says nothing.
QString fitting(std::initializer_list<QString> texts, double room, const QFontMetricsF& metrics) {
    for (const QString& text : texts) {
        if (metrics.horizontalAdvance(text) <= room) {
            return text;
        }
    }
    return {};
}

/// The marks of the pick: a frog going down, a point going up.
void drawPick(QPainter& painter, double x, double y, bool down, const QColor& ink) {
    QPainterPath path;
    if (down) {
        path.moveTo(x - 4.0, y + 4.5);
        path.lineTo(x - 4.0, y - 4.0);
        path.lineTo(x + 4.0, y - 4.0);
        path.lineTo(x + 4.0, y + 4.5);
    } else {
        path.moveTo(x - 3.5, y - 4.5);
        path.lineTo(x, y + 4.5);
        path.lineTo(x + 3.5, y - 4.5);
    }
    painter.setPen(QPen(ink, 1.6, Qt::SolidLine, Qt::FlatCap, Qt::MiterJoin));
    painter.setBrush(Qt::NoBrush);
    painter.drawPath(path);
    if (down) {
        painter.fillRect(QRectF(x - 4.0, y - 4.8, 8.0, 3.0), ink);
    }
}

} // namespace

RollGuideView::RollGuideView(QQuickItem* parent) : QQuickPaintedItem(parent) {
    setAntialiasing(true);
    setAcceptedMouseButtons(Qt::LeftButton);
    setAcceptHoverEvents(true);
    connect(this, &RollGuideView::looksChanged, this, [this] {
        measureNumbers(); // in another font
        redraw();
    });
}

void RollGuideView::redraw() {
    if (isVisible()) {
        update();
    }
}

void RollGuideView::measureNumbers() {
    if (axis_ == nullptr) {
        return;
    }
    const std::shared_ptr<const core::Song>& song = axis_->song();
    axis_->setNumberRoom(QFontMetricsF(sized(font_, 12, QFont::DemiBold))
                             .horizontalAdvance(QString::number(song ? song->measureCount() : 1)) +
                         11.0);
}

void RollGuideView::setAxis(TimeAxis* axis) {
    if (axis == axis_) {
        return;
    }
    if (axis_ != nullptr) {
        disconnect(axis_, nullptr, this, nullptr);
    }
    axis_ = axis;
    if (axis_ != nullptr) {
        connect(axis_, &TimeAxis::marksChanged, this, &RollGuideView::redraw);
        connect(axis_, &TimeAxis::viewChanged, this, &RollGuideView::redraw);
        connect(axis_, &TimeAxis::timeChanged, this, [this] {
            measureNumbers(); // another song may have more of them
            redraw();
        });
        measureNumbers();
    }
    redraw();
    emit axisChanged();
}

void RollGuideView::setDocument(ScoreDocument* document) {
    if (document == document_) {
        return;
    }
    if (press_) { // let go over the other song, it would edit that one
        press_.reset();
        setKeepMouseGrab(false);
    }
    if (document_ != nullptr) {
        disconnect(document_, nullptr, this, nullptr);
    }
    document_ = document;
    if (document_ != nullptr) {
        connect(document_, &ScoreDocument::caretChanged, this, [this] {
            if (staffOf_ != std::pair(document_->caretTrack(), document_->caret().staff)) {
                redraw();
            }
        });
    }
    redraw();
    emit documentChanged();
}

double RollGuideView::measuresHeight() const noexcept {
    return (showSections_ ? kSections : 0.0) + kMeasures;
}

double RollGuideView::wantedHeight() const noexcept {
    const int rows = (showHand_ ? 1 : 0) + (showTechnique_ ? 1 : 0);
    return measuresHeight() + (rows == 0 ? 0.0 : slim_ ? kSlimRow : rows * kRow);
}

const RollGuide& RollGuideView::guide() const {
    const auto sequence = axis_ != nullptr ? axis_->sequence() : nullptr;
    const auto song = axis_ != nullptr ? axis_->song() : nullptr;
    if (!sequence || !song || document_ == nullptr) {
        guide_ = {};
        spots_.clear();
        guideOf_.reset();
        songOf_.reset();
        return guide_;
    }
    const std::pair staff(document_->caretTrack(), document_->caret().staff);
    if (sequence != guideOf_ || song != songOf_ || staff != staffOf_) {
        spots_.clear();
        guide_ = staff.first < 0 ? RollGuide{}
                                 : rollGuide(*sequence, *song,
                                             static_cast<std::size_t>(staff.first), staff.second);
        guideOf_ = sequence;
        songOf_ = song;
        staffOf_ = staff;
    }
    return guide_;
}

// The half beat nearest to `x`, in seconds at the written tempo.
double RollGuideView::beatNear(double x) const {
    const PlayedTime time = *axis_->played(width());
    const double seconds = std::max(0.0, time.seconds(x));
    const audio::Sequence& sequence = time.sequence();
    if (sequence.measures().empty()) {
        return 0.0;
    }
    const std::size_t played = sequence.playedMeasureAt(seconds);
    const std::size_t measure = sequence.measures()[played].measure;
    const int halves =
        measure < time.song().measureCount()
            ? 2 * std::max(1, static_cast<int>(
                                  time.song().measureHeader(measure).timeSignature.numerator()))
            : 8;
    double best = sequence.secondsIn(played, 0.0);
    for (int half = 1; half <= halves; ++half) {
        const double at = sequence.secondsIn(played, static_cast<double>(half) / halves);
        if (std::abs(at - seconds) < std::abs(best - seconds)) {
            best = at;
        }
    }
    return best * time.speed();
}

QString RollGuideView::partText(const RollPart& part, double room, const QFontMetricsF& metrics,
                                bool whole) const {
    const QString name = part.name.empty() ? tr("Start") : QString::fromStdString(part.name);
    const QString times = part.of > 1 ? tr("%1 of %2").arg(part.pass).arg(part.of) : QString();
    const QString full = times.isEmpty() ? name : name + QStringLiteral(" \u00B7 ") + times;
    return whole ? full : fitting({full, name, name.left(3)}, room, metrics);
}

int RollGuideView::paints() {
    return guidePaints.load();
}

void RollGuideView::paint(QPainter* painter) {
    guidePaints.fetch_add(1);
    spots_.clear();
    painter->fillRect(QRectF(0.0, 0.0, width(), height()), bar_);
    if (axis_ == nullptr || !axis_->song() || !axis_->sequence()) {
        return;
    }
    static_cast<void>(guide()); // the facts are up to date
    if (showSections_) {
        drawSections(*painter);
    }
    drawMeasures(*painter, showSections_ ? kSections : 0.0);
    double top = measuresHeight();
    if (showHand_) {
        drawHand(*painter, top, slim_ ? kSlimRow : kRow);
        top += slim_ ? 0.0 : kRow;
    }
    if (showTechnique_) {
        drawTechnique(*painter, top);
    }
}

void RollGuideView::drawSections(QPainter& painter) {
    const PlayedTime time = *axis_->played(width());
    const QFont font = sized(font_, 11, QFont::DemiBold);
    const QFontMetricsF metrics(font);
    painter.setFont(font);
    for (std::size_t i = 0; i < guide_.parts.size(); ++i) {
        const double from = time.x(guide_.parts[i].start);
        const double to = time.x(guide_.parts[i].end);
        if (to < 0.0 || from > width()) {
            continue;
        }
        const Spot spot{QRectF(from, 0.0, to - from, kSections), Sign::Section, i};
        const bool hot = hot_ && hot_->sign == spot.sign && hot_->index == i;
        painter.setPen(Qt::NoPen);
        painter.setBrush(hot ? wash_ : surface_);
        painter.drawRoundedRect(QRectF(from + 1.0, 1.5, std::max(1.0, to - from - 2.0), 14.0), 4.0,
                                4.0);
        const double left = std::max(from, 1.0) + 6.0;
        const QString text =
            partText(guide_.parts[i], std::min(to, width()) - 5.0 - left, metrics, false);
        if (!text.isEmpty()) {
            painter.setPen(hot ? accent_ : ink_);
            painter.drawText(QPointF(left, 1.5 + (14.0 + metrics.capHeight()) / 2.0), text);
        }
        spots_.push_back(spot);
    }
}

void RollGuideView::drawMeasures(QPainter& painter, double top) {
    const PlayedTime time = *axis_->played(width());
    const double bottom = top + kMeasures;
    if (loopTo_ > loopFrom_) {
        const double from = time.window().x(loopFrom_);
        const double to = time.window().x(loopTo_);
        QColor wash = accent_;
        wash.setAlphaF(looping_ ? 0.32F : 0.12F);
        painter.fillRect(QRectF(from, top, to - from, kMeasures), wash);
        QColor edge = accent_;
        edge.setAlphaF(looping_ ? 1.0F : 0.4F);
        painter.fillRect(QRectF(from, top, 3.0, kMeasures), edge);
        painter.fillRect(QRectF(to - 3.0, top, 3.0, kMeasures), edge);
        spots_.push_back({QRectF(from - 6.0, top, 12.0, kMeasures), Sign::LoopFrom, 0});
        spots_.push_back({QRectF(to - 6.0, top, 12.0, kMeasures), Sign::LoopTo, 0});
    }
    // The measures' numbers come first: a chord that does not fit is left out.
    std::vector<std::pair<double, double>> taken;
    const QFont numbers = sized(font_, 12, QFont::DemiBold);
    const QFontMetricsF numberMetrics(numbers);
    painter.setFont(numbers);
    QColor faint = inkSoft_;
    faint.setAlphaF(0.4F);
    const std::vector<TimeMark>& marks = axis_->marks();
    for (const TimeMark& mark : marks) {
        const double x = std::floor(static_cast<double>(mark.x)) + 0.5;
        // A measure without a number is as short as a beat, under the numbers.
        // A repeat may bring the next number too close.
        const bool numbered =
            mark.beat == 0 && mark.numbered && (taken.empty() || taken.back().second + 3.0 < x);
        painter.setPen(QPen(numbered ? inkSoft_ : faint, 1.0));
        painter.drawLine(QPointF(x, top + (numbered ? 13.0 : 26.0)), QPointF(x, bottom));
        if (numbered) {
            const QString text = QString::number(mark.measure + 1);
            painter.setPen(inkSoft_);
            painter.drawText(QPointF(x + 5.0, top + 21.0 + numberMetrics.capHeight() / 2.0), text);
            taken.emplace_back(x, x + 5.0 + numberMetrics.horizontalAdvance(text));
        }
    }
    if (!showChords_) {
        return;
    }
    const QFont chords = sized(font_, 13, QFont::Bold);
    const QFontMetricsF chordMetrics(chords);
    painter.setFont(chords);
    painter.setPen(ink_);
    const double most = numberMetrics.horizontalAdvance(QStringLiteral("000")) + 10.0;
    auto chord = std::ranges::lower_bound(guide_.chords, time.from(), {}, &RollChord::at);
    for (; chord != guide_.chords.end() && chord->at <= time.to(); ++chord) {
        const QString text = QString::fromStdString(chord->name);
        const double wide = chordMetrics.horizontalAdvance(text);
        double x = time.x(chord->at) + 5.0;
        const auto clash = [&](double at) {
            return std::ranges::find_if(taken, [&](const std::pair<double, double>& each) {
                return each.first < at + wide + 3.0 && each.second > at - 3.0;
            });
        };
        if (const auto number = clash(x); number != taken.end()) {
            // After the number of the measure it starts, if that is all.
            if (number->second - x > most) {
                continue;
            }
            x = number->second + 5.0;
        }
        if (x + wide > width() || clash(x) != taken.end()) {
            continue;
        }
        taken.emplace_back(x, x + wide);
        painter.drawText(QPointF(x, top + 20.5 + chordMetrics.capHeight() / 2.0), text);
    }
}

void RollGuideView::drawHand(QPainter& painter, double top, double height) {
    const PlayedTime time = *axis_->played(width());
    painter.fillRect(QRectF(0.0, top, width(), height), surface_);
    const QFont font = sized(font_, 11, QFont::DemiBold);
    const QFontMetricsF metrics(font);
    const double narrowest = metrics.horizontalAdvance(QLatin1Char('1'));
    painter.setFont(font);
    for (std::size_t i = 0; i < guide_.hand.size(); ++i) {
        const HandSpan& hand = guide_.hand[i];
        const double from = time.x(hand.start);
        const double to = time.x(i + 1 < guide_.hand.size() ? guide_.hand[i + 1].start : hand.end);
        if (to < 0.0 || from > width()) {
            continue;
        }
        const Spot spot{QRectF(from, top, std::max(1.0, to - from - 2.0), height), Sign::Hand, i};
        const bool far = std::abs(hand.jump) >= kHandJump;
        const bool warns = far || hand.wide;
        QColor fill = warns ? warning_ : accent_;
        fill.setAlphaF(hot_ && hot_->sign == spot.sign && hot_->index == i ? 0.45F : 0.2F);
        const QRectF box(from + 1.0, top + 2.0, std::max(1.0, to - from - 2.0), height - 4.0);
        spots_.push_back(spot);
        if (to - from < kPlainWidth) {
            painter.fillRect(box, fill);
            continue;
        }
        painter.setPen(Qt::NoPen);
        painter.setBrush(fill);
        painter.drawRoundedRect(box, 4.0, 4.0);
        const double left = std::max(from, kPad) + 6.0;
        const double room = std::min(to, width()) - left - 6.0;
        if (room < narrowest) {
            continue;
        }
        const QString frets = hand.low == 0 ? tr("open")
                              : hand.low == hand.high
                                  ? QString::number(hand.low)
                                  : QStringLiteral("%1\u2013%2").arg(hand.low).arg(hand.high);
        const QString jump =
            far ? QStringLiteral(" %1%2")
                      .arg(hand.jump > 0 ? QStringLiteral("\u25B2") : QStringLiteral("\u25BC"))
                      .arg(std::abs(hand.jump))
                : QString();
        QString words = frets;
        if (hand.low > 0 && !slim_) {
            words = hand.low == hand.high ? tr("Fret %1").arg(frets) : tr("Frets %1").arg(frets);
            if (far) {
                words += QStringLiteral(" \u00B7 ") + tr("jump of %1").arg(std::abs(hand.jump));
            }
        }
        const QString text = fitting({words, frets + jump, frets}, room, metrics);
        if (!text.isEmpty()) {
            painter.setPen(warns ? warning_ : ink_);
            painter.drawText(QPointF(left, top + (height + metrics.capHeight()) / 2.0), text);
        }
    }
}

void RollGuideView::drawTechnique(QPainter& painter, double top) {
    const PlayedTime time = *axis_->played(width());
    const QFont font = sized(font_, 11, QFont::DemiBold);
    const QFontMetricsF metrics(font);
    painter.setFont(font);
    const double middle = top + 10.0;
    for (std::size_t i = 0; i < guide_.runs.size(); ++i) {
        const TechniqueRun& run = guide_.runs[i];
        const bool muted = run.kind == TechniqueRun::Kind::PalmMute;
        const double from = time.x(run.start);
        const double to = time.x(run.end);
        if (to < 0.0 || from > width()) {
            continue;
        }
        if (slim_) {
            const double y = top + 15.5;
            painter.setPen(QPen(muted ? ink_ : inkSoft_, 2.0, muted ? Qt::SolidLine : Qt::DotLine));
            painter.drawLine(QPointF(from + 3.0, y), QPointF(to - 4.0, y));
            spots_.push_back({QRectF(from, top + 12.0, to - from, 6.0), Sign::Technique, i});
            continue;
        }
        const auto stroke =
            std::ranges::lower_bound(guide_.strokes, run.start - 1e-4, {}, &RollStroke::at);
        const bool struck = stroke != guide_.strokes.end() && stroke->at < run.start + 1e-4;
        const double left = std::max(from + (struck ? 24.0 : 5.0), kPad);
        const double right = to - 5.0;
        // Without room for its name a bracket says nothing.
        const QString name = muted ? fitting({tr("P.M."), tr("PM")}, right - left, metrics)
                                   : fitting({tr("let ring"), tr("l.r.")}, right - left, metrics);
        if (name.isEmpty()) {
            continue;
        }
        painter.setPen(ink_);
        painter.drawText(QPointF(left, middle + metrics.capHeight() / 2.0), name);
        const double line = left + metrics.horizontalAdvance(name) + 5.0;
        if (right - line > 5.0) {
            painter.setPen(QPen(inkSoft_, 1.4, Qt::CustomDashLine));
            QPen dashes(inkSoft_, 1.4);
            dashes.setDashPattern({3.0, 2.2});
            painter.setPen(dashes);
            painter.drawLine(QPointF(line, middle), QPointF(right, middle));
            painter.setPen(QPen(inkSoft_, 1.4));
            painter.drawLine(QPointF(right, middle), QPointF(right, middle + 5.0));
        }
        spots_.push_back({QRectF(left, top + 1.0, right - left, 18.0), Sign::Technique, i});
    }
    if (slim_) {
        return;
    }
    const std::vector<RollStroke>& strokes = guide_.strokes;
    const auto roomy = [&](std::size_t i) {
        return i + 1 >= strokes.size() || time.x(strokes[i + 1].at) - time.x(strokes[i].at) >= 24.0;
    };
    auto first = std::ranges::lower_bound(strokes, time.from() - 1.0, {}, &RollStroke::at);
    for (auto i = static_cast<std::size_t>(first - strokes.begin()); i < strokes.size(); ++i) {
        const double x = time.x(strokes[i].at) + 9.0;
        if (x > width()) {
            break;
        }
        const bool chip = roomy(i) && (i == 0 || roomy(i - 1));
        if (x < 8.0 || (!chip && i + 1 < strokes.size() &&
                        time.x(strokes[i + 1].at) - time.x(strokes[i].at) < 12.0)) {
            continue;
        }
        const double wide = chip ? 20.0 : 12.0;
        const Spot spot{QRectF(x - wide / 2.0, top + 1.0, wide, 18.0), Sign::Stroke, i};
        const bool hot = hot_ && hot_->sign == spot.sign && hot_->index == i;
        painter.fillRect(QRectF(x - wide / 2.0 - 1.0, top + 2.0, wide + 2.0, 16.0),
                         hot ? wash_ : bar_);
        if (chip) {
            painter.setPen(QPen(hot ? accent_ : line_, 1.0));
            painter.setBrush(hot ? wash_ : surface_);
            painter.drawRoundedRect(QRectF(x - wide / 2.0 + 0.5, top + 2.5, wide - 1.0, 15.0), 4.0,
                                    4.0);
        }
        drawPick(painter, x, middle, strokes[i].down, hot ? accent_ : ink_);
        spots_.push_back(spot);
    }
}

std::optional<RollGuideView::Spot> RollGuideView::spotAt(const QPointF& pos) const {
    for (std::size_t i = spots_.size(); i-- > 0;) {
        if (spots_[i].box.contains(pos)) {
            return spots_[i];
        }
    }
    return std::nullopt;
}

void RollGuideView::point(const std::optional<Spot>& spot, double y) {
    QString kind;
    QString name;
    Qt::CursorShape shape = Qt::PointingHandCursor;
    if (!spot) {
        const double top = showSections_ ? kSections : 0.0;
        if (y >= top && y < top + kMeasures) {
            kind = QStringLiteral("measures");
            shape = Qt::IBeamCursor;
        } else {
            shape = Qt::ArrowCursor;
        }
    } else {
        switch (spot->sign) {
        case Sign::Section:
            kind = QStringLiteral("section");
            name = partText(guide_.parts[spot->index], 0.0, QFontMetricsF(font_), true);
            break;
        case Sign::LoopFrom:
        case Sign::LoopTo:
            kind = QStringLiteral("loop");
            shape = Qt::SizeHorCursor;
            break;
        case Sign::Hand: {
            const HandSpan& hand = guide_.hand[spot->index];
            kind = QStringLiteral("hand");
            name =
                hand.low == 0 ? tr("Open strings")
                : hand.low == hand.high
                    ? tr("Fret %1").arg(hand.low)
                    : tr("Frets %1").arg(QStringLiteral("%1\u2013%2").arg(hand.low).arg(hand.high));
            if (std::abs(hand.jump) >= kHandJump) {
                name += QStringLiteral(" \u00B7 ") + tr("jump of %1").arg(std::abs(hand.jump));
            } else if (hand.wide) {
                name += QStringLiteral(" \u00B7 ") + tr("a wide stretch");
            }
            break;
        }
        case Sign::Technique:
            kind = QStringLiteral("technique");
            name = guide_.runs[spot->index].kind == TechniqueRun::Kind::PalmMute ? tr("Palm mute")
                                                                                 : tr("Let ring");
            break;
        case Sign::Stroke: {
            const RollStroke& stroke = guide_.strokes[spot->index];
            kind = stroke.strum ? QStringLiteral("strum") : QStringLiteral("stroke");
            name = stroke.down ? tr("Down stroke") : tr("Up stroke");
            break;
        }
        }
    }
    setCursor(shape);
    if (spot != hot_) {
        hot_ = spot;
        redraw();
    }
    if (kind != pointing_ || name != pointedName_) {
        pointing_ = kind;
        pointedName_ = name;
        emit pointingChanged();
    }
}

void RollGuideView::hoverMoveEvent(QHoverEvent* event) {
    if (!press_ && axis_ != nullptr && axis_->sequence()) {
        point(spotAt(event->position()), event->position().y());
    }
    event->accept();
}

void RollGuideView::hoverLeaveEvent(QHoverEvent* event) {
    if (!press_) {
        point(std::nullopt, -1.0);
        unsetCursor();
    }
    event->accept();
}

void RollGuideView::selectBetween(double from, double to, const TechniqueRun::Kind* only) {
    std::vector<core::RollNoteRef> notes = rollNotesBetween(
        *axis_->sequence(), *axis_->song(), static_cast<std::size_t>(document_->caretTrack()),
        document_->caret().staff, from, to, only);
    if (!notes.empty()) {
        const core::RollNoteRef first = notes.front();
        document_->setRollSelection(std::move(notes), first);
    }
}

void RollGuideView::mousePressEvent(QMouseEvent* event) {
    if (axis_ == nullptr || !axis_->sequence() || !axis_->song() || document_ == nullptr ||
        document_->busy()) {
        QQuickPaintedItem::mousePressEvent(event);
        return;
    }
    event->accept();
    const std::optional<Spot> spot = spotAt(event->position());
    const double y = event->position().y();
    const double top = showSections_ ? kSections : 0.0;
    if (spot && spot->sign == Sign::Section) {
        const double at = guide_.parts[spot->index].start * axis_->played(width())->speed();
        axis_->scrollTo(at);
        emit seekRequested(at);
        return;
    }
    if (spot && spot->sign == Sign::Hand) {
        const bool last = spot->index + 1 >= guide_.hand.size();
        selectBetween(guide_.hand[spot->index].start,
                      last ? guide_.hand[spot->index].end : guide_.hand[spot->index + 1].start,
                      nullptr);
        return;
    }
    if (spot && spot->sign == Sign::Technique) {
        const TechniqueRun run = guide_.runs[spot->index];
        selectBetween(run.start, run.end, &run.kind);
        return;
    }
    if (!spot && (y < top || y >= top + kMeasures)) {
        return;
    }
    press_ = Press{.x = event->position().x(), .spot = spot};
    if (spot && spot->sign == Sign::Stroke) {
        press_->stroke = guide_.strokes[spot->index];
        press_->ticks = press_->stroke->ticks;
    } else {
        press_->from = !spot                          ? beatNear(press_->x)
                       : spot->sign == Sign::LoopFrom ? loopTo_
                                                      : loopFrom_;
    }
    setKeepMouseGrab(true);
}

void RollGuideView::mouseMoveEvent(QMouseEvent* event) {
    if (!press_ || axis_ == nullptr || !axis_->sequence()) {
        return;
    }
    event->accept();
    const double x = event->position().x();
    if (!press_->moved && std::abs(x - press_->x) < kDragStart) {
        return;
    }
    press_->moved = true;
    if (press_->stroke) {
        const RollStroke& stroke = *press_->stroke;
        if (!stroke.strum) {
            return;
        }
        press_->ticks = std::clamp(stroke.ticks + static_cast<int>(std::lround(x - press_->x)) * 2,
                                   0, core::StrumTiming::kMaxTicks);
        pointing_ = QStringLiteral("strumming");
        pointedName_ =
            press_->ticks == 0
                ? tr("All the strings at once, almost")
                : tr("Strum: %1 of a beat").arg(QLocale().toString(press_->ticks / 480.0, 'f', 2));
        emit pointingChanged();
        return;
    }
    const double at = beatNear(x);
    loopFrom_ = std::min(press_->from, at);
    loopTo_ = std::max(press_->from, at);
    emit looksChanged();
}

void RollGuideView::mouseReleaseEvent(QMouseEvent* event) {
    if (!press_) {
        return;
    }
    event->accept();
    const Press done = *std::exchange(press_, std::nullopt);
    setKeepMouseGrab(false);
    if (axis_ == nullptr || !axis_->sequence() || document_ == nullptr) {
        return;
    }
    if (done.stroke) {
        // An undo while it was held may have taken it.
        if ((!done.moved || done.stroke->strum) &&
            std::ranges::contains(guide().strokes, *done.stroke)) {
            changeStroke(*done.stroke, done.moved ? std::optional(done.ticks) : std::nullopt);
        }
    } else if (!done.moved) {
        emit seekRequested(
            std::clamp(axis_->played(width())->window().seconds(done.x), 0.0, axis_->duration()));
    } else if (loopTo_ > loopFrom_) {
        emit loopRequested(loopFrom_, loopTo_);
    }
    point(spotAt(event->position()), event->position().y());
}

void RollGuideView::mouseUngrabEvent() {
    press_.reset();
    setKeepMouseGrab(false);
}

// A click turns the pick round; `ticks`, how long the strum takes.
void RollGuideView::changeStroke(const RollStroke& stroke, std::optional<int> ticks) {
    document_->changeEffectsOf(
        stroke.note, core::edit_names::kChangeEffect,
        [&](core::NoteEffects&, core::BeatEffects& beat) {
            if (ticks) {
                beat.strumTiming.ticks = static_cast<std::uint16_t>(*ticks);
            } else if (stroke.strum) {
                beat.strum = stroke.down ? core::Strum::Up : core::Strum::Down;
            } else {
                beat.pickStroke = stroke.down ? core::PickStroke::Up : core::PickStroke::Down;
            }
        });
}

} // namespace ghostnote::app
