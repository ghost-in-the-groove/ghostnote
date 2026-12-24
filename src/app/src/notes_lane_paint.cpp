// SPDX-License-Identifier: AGPL-3.0-or-later
// How the piano roll is drawn (ADR-0487): its rows, the notes with their
// string, fret and name, the way each string goes from note to note, and the
// signs of the tablature. notes_lane_item.cpp has what the hand does on it.
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/piano_roll.hpp>
#include <ghostnote/core/song.hpp>

#include "notes_lane_item.hpp"
#include "score_document.hpp"
#include <QFontMetricsF>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QPoint>
#include <QPolygonF>
#include <QRect>
#include <QRectF>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <map>
#include <utility>

namespace ghostnote::app {

namespace {

const QColor kDarkText(0x10, 0x14, 0x1a);
/// Two bars of one key that start closer than this share a label.
constexpr double kTwinRoom = 34.0;
/// A thinner bar is a plain block: of a shape, a border or a name nothing would
/// show, and a view of the whole song has thousands of them.
constexpr double kPlainWidth = 4.0;
/// How round the bars of the other tracks are.
constexpr double kGhostRadius = 3.0;
/// Between notes that start closer than this no line is drawn, nor the bend of
/// a note narrower than this.
constexpr double kJoinRoom = 6.0;
/// A string silent longer than this is only followed when it is looked at.
constexpr double kLongRest = 2.0;

QFont sized(QFont font, int pixels, QFont::Weight weight = QFont::Normal) {
    font.setPixelSize(pixels);
    font.setWeight(weight);
    return font;
}

QColor faded(QColor colour, double alpha) {
    colour.setAlphaF(colour.alphaF() * static_cast<float>(alpha));
    return colour;
}

/// The bar of another track in a place `width` wide of a row `rowHeight` high.
QRectF ghostBox(double width, double rowHeight) {
    const double inset = rowHeight < 9.0 ? 0.5 : 1.5;
    return {1.0, inset, width - 2.0, rowHeight - 2.0 * inset};
}

void drawGhostBox(QPainter& painter, const QRectF& box, const QColor& hue, bool hovered) {
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setPen(QPen(faded(hue, hovered ? 0.6 : 0.5), 1.0));
    painter.setBrush(faded(hue, hovered ? 0.23 : 0.20));
    painter.drawRoundedRect(box, kGhostRadius, kGhostRadius);
}

bool isDark(const QColor& surface) {
    return surface.lightnessF() < 0.5F;
}

/// Dark or white, whichever reads better on `hue`.
QColor textOn(const QColor& hue) {
    const auto linear = [](int channel) {
        const double c = channel / 255.0;
        return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
    };
    const double luminance =
        0.2126 * linear(hue.red()) + 0.7152 * linear(hue.green()) + 0.0722 * linear(hue.blue());
    return luminance > 0.179 ? kDarkText : QColor(Qt::white);
}

/// Writes `text` with its capitals and digits in the middle of the line `y`.
void write(QPainter& painter, double x, double y, const QString& text) {
    const QFontMetricsF metrics(painter.font());
    painter.drawText(QPointF(x, y + metrics.capHeight() / 2.0), text);
}

void writeCentred(QPainter& painter, double x, double y, const QString& text) {
    write(painter, x - QFontMetricsF(painter.font()).horizontalAdvance(text) / 2.0, y, text);
}

double widthOf(const QPainter& painter, const QString& text) {
    return QFontMetricsF(painter.font()).horizontalAdvance(text);
}

/// The disc with a string's number that stands for it all over the panel.
void drawDisc(QPainter& painter, const QFont& font, double x, double y, double radius, int string,
              const QColor& fill, const QColor& ink) {
    painter.setPen(Qt::NoPen);
    painter.setBrush(fill);
    painter.drawEllipse(QPointF(x, y), radius, radius);
    painter.setPen(ink);
    painter.setFont(sized(font, radius > 8.0 ? 12 : radius > 6.0 ? 11 : 9, QFont::Bold));
    writeCentred(painter, x, y, QString::number(string));
}

} // namespace

QString bendText(int cents) {
    const int quarters = (cents + 25) / 50;
    if (quarters == 4) {
        return NotesLaneView::tr("full");
    }
    static const std::array<QString, 4> kParts{QString(), QStringLiteral("\u00BC"),
                                               QStringLiteral("\u00BD"), QStringLiteral("\u00BE")};
    const QString part = kParts[static_cast<std::size_t>(quarters % 4)];
    return quarters >= 4 ? QString::number(quarters / 4) + part : part;
}

double NotesLaneView::drop() const noexcept {
    return showsStrings() && rowHeight_ >= 34.0 ? 5.0 : 0.0;
}

double NotesLaneView::barHeight() const noexcept {
    return std::min(rowHeight_ - (rowHeight_ < 9.0 ? 1.0 : 2.0), showsStrings() ? 24.0 : 22.0);
}

double NotesLaneView::middleOf(const NoteBar& bar) const noexcept {
    return (static_cast<double>(bar.row) + 0.5) * rowHeight_ - scrollY_ + drop();
}

QColor NotesLaneView::stringHue(int string) const {
    const auto at = static_cast<qsizetype>(string) - 1;
    if (stringHues_.isEmpty() || at < 0) {
        return accent_;
    }
    // More strings than colours: the low ones keep the last.
    return stringHues_.at(std::min(at, stringHues_.size() - 1)).value<QColor>();
}

int NotesLaneView::litString() const noexcept {
    return !aids() ? 0 : pointedString_ != 0 ? pointedString_ : soloString_;
}

void NotesLaneView::paint(QPainter* painter) {
    countPaint();
    painter->setRenderHint(QPainter::Antialiasing, true);
    occupied_.clear();
    signs_.clear();

    if (!hasSongAndSequence() || !(width() > 0.0) || !(height() > 0.0)) {
        dropOthers();
        emit painted();
        return;
    }
    ensureGeometry();
    if (tablature_) {
        dropOthers();
        drawTablature(painter);
        drawPreview(painter);
        drawDragLabel(painter);
        emit painted();
        return;
    }

    drawRowBackgrounds(painter);
    drawSubdivisions(painter);
    drawSelectionBand(painter);
    drawStringPaths(painter);
    drawCuts(painter);
    drawOthers(painter);
    // Those selected last, over the others.
    for (const bool selected : {false, true}) {
        for (std::size_t i = 0; i < geometry_.bars.size(); ++i) {
            const NoteBar& bar = geometry_.bars[i];
            if (!bar.ghost && isMarked(bar.selected, bar.atCaret) == selected) {
                drawBar(painter, i, false);
            }
        }
    }
    drawTwins(painter);
    drawLegatoJoins(painter);
    drawPitchLines(painter);
    drawJoinSigns(painter);
    drawBendTexts(painter);
    drawPreview(painter);
    if (!band_.isEmpty()) {
        painter->setPen(QPen(accent_, 1.0));
        painter->setBrush(faded(accent_, 0.16));
        painter->drawRect(band_);
    }
    drawDragLabel(painter);

    emit painted();
}

void NotesLaneView::paintLit(QPainter* painter) {
    painter->setRenderHint(QPainter::Antialiasing, true);
    ensureGeometry();
    for (const std::size_t index : lit_) {
        if (index < geometry_.bars.size()) {
            drawBar(painter, index, true);
        }
    }
}

void NotesLaneView::drawRowBackgrounds(QPainter* painter) const {
    if (rows_.empty() || !(rowHeight_ > 0.0)) {
        return;
    }
    const int first = std::max(0, static_cast<int>(std::floor(scrollY_ / rowHeight_)));
    const int last = std::min(static_cast<int>(rows_.size()),
                              static_cast<int>(std::ceil((scrollY_ + height()) / rowHeight_)));
    const int pointed = hoveredIndex_ && *hoveredIndex_ < geometry_.bars.size()
                            ? geometry_.bars[*hoveredIndex_].row
                            : -1;
    // As the black keys beside them.
    const QColor stripe = faded(ink_, isDark(surface_) ? 0.05 : 0.045);
    for (int r = first; r < last; ++r) {
        const PitchRow& row = rows_[static_cast<std::size_t>(r)];
        const double y = static_cast<double>(r) * rowHeight_ - scrollY_;
        const QRectF box(0.0, y, width(), rowHeight_);
        if (row.string > 0) {
            if (r % 2 == 1) {
                painter->fillRect(box, stripe);
            }
            if (refusedStrings_ & (1U << static_cast<unsigned>(row.string))) {
                painter->fillRect(box, faded(warning_, 0.12));
            }
            const bool dim = litString() != 0 && litString() != row.string;
            painter->setPen(QPen(faded(aids() ? stringHue(row.string) : ink_, dim ? 0.15 : 0.5),
                                 0.8 + 0.3 * static_cast<double>(r)));
            const double middle = y + rowHeight_ / 2.0 + drop();
            painter->drawLine(QPointF(0.0, middle), QPointF(width(), middle));
            continue;
        }
        const bool octave = !row.drum && row.key % 12 == 0;
        if (row.drum ? r % 2 == 1 : row.blackKey) {
            painter->fillRect(box, stripe);
        }
        if (r == pointed) {
            painter->fillRect(box, faded(accent_, 0.10));
        }
        if (rowHeight_ < 9.0 && !octave) {
            continue; // pressed together, the octaves are enough
        }
        const double line = std::round(y + rowHeight_) - 0.5;
        painter->setPen(QPen(faded(octave ? accent_ : lineColour_, octave ? 0.45 : 0.4), 1.0));
        painter->drawLine(QPointF(0.0, line), QPointF(width(), line));
    }
}

void NotesLaneView::drawSubdivisions(QPainter* painter) const {
    const auto step = fixedStep();
    if (step == core::Fraction{}) {
        return;
    }
    const auto time = played();
    painter->setPen(QPen(faded(ink_, 0.12), 1.0));
    for (const auto& measure : time->measuresInView()) {
        const auto& sig = time->song().measureHeader(measure.measure).timeSignature;
        const double count = (sig.measureLength() / step).toDouble();
        const double start = time->x(measure.start);
        const double spacing = (time->x(measure.end) - start) / count;
        if (spacing < 6.0) {
            continue;
        }
        const auto pulse = (sig.pulseLength() / step).toDouble();
        const auto first = std::max(1, static_cast<int>(std::ceil(-start / spacing)));
        for (int i = first; i < count; ++i) {
            const double x = std::floor(start + i * spacing) + 0.5;
            if (x > width()) {
                break;
            }
            const double beats = i / pulse;
            if (std::abs(beats - std::round(beats)) > 1e-6) { // The shared grid marks pulses.
                painter->drawLine(QPointF(x, 0.0), QPointF(x, height()));
            }
        }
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
    for (const audio::PlayedMeasure& measure : time->measuresInView()) {
        if (static_cast<int>(measure.measure) >= firstSel &&
            static_cast<int>(measure.measure) <= lastSel) {
            const qreal x0 = std::max(0.0, time->x(measure.start));
            const qreal x1 = std::min(width(), time->x(measure.end));
            if (x1 > x0) {
                painter->fillRect(QRectF(x0, 0.0, x1 - x0, height()), faded(accent_, 0.10));
            }
        }
    }
}

// Where each string goes, very soft: plain only on the string pointed at, or
// where a note joins the next one without the pick.
void NotesLaneView::drawStringPaths(QPainter* painter) const {
    if (!aids() || !showLines_ || showsStrings()) {
        return; // there the row is the string already
    }
    const int solo = litString();
    const int hovered = hoveredIndex_ && *hoveredIndex_ < geometry_.bars.size()
                            ? geometry_.bars[*hoveredIndex_].string
                            : 0;
    const int looked = solo != 0 ? solo : hovered;
    const double middleString = (static_cast<double>(stringCount_) + 1.0) / 2.0;
    painter->setBrush(Qt::NoBrush);
    for (const StringPath& path : geometry_.strings) {
        const NoteBar& from = geometry_.bars[path.from];
        const NoteBar& to = geometry_.bars[path.to];
        const bool joined = path.join != StringJoin::None;
        const bool on = looked == path.string;
        if ((path.rest > kLongRest && !on) || static_cast<double>(to.x - from.x) < kJoinRoom) {
            continue;
        }
        const double x1 = static_cast<double>(from.x + from.width);
        const double x2 = static_cast<double>(to.x);
        const double y1 = middleOf(from);
        const double y2 = middleOf(to);
        const double gap = x2 - x1;
        const double alpha = looked != 0  ? (on       ? 1.0
                                             : solo   ? 0.05
                                             : joined ? 0.4
                                                      : 0.1)
                             : joined     ? 0.95
                             : gap < 14.0 ? 0.16
                                          : 0.3;
        QPen pen(faded(stringHue(path.string), alpha), joined ? 2.6 : on ? 2.2 : 1.0);
        pen.setCapStyle(Qt::RoundCap);
        if (!joined && path.rest > kLongRest) {
            pen.setDashPattern({1.0, 2.4});
        }
        painter->setPen(pen);
        QPainterPath line(QPointF(x1, y1));
        if (gap < 14.0 && from.row != to.row) {
            // In a change of chord all go at once: each string by its own way.
            const double at =
                (x1 + x2) / 2.0 +
                (joined ? 0.0 : (middleString - static_cast<double>(path.string)) * 2.4);
            const double turn = std::copysign(std::min(4.0, std::abs(y2 - y1) / 2.0), y2 - y1);
            line = QPainterPath(QPointF(std::min(x1, at - 3.0), y1));
            line.lineTo(at - 3.0, y1);
            line.quadTo(QPointF(at, y1), QPointF(at, y1 + turn));
            line.lineTo(at, y2 - turn);
            line.quadTo(QPointF(at, y2), QPointF(at + 3.0, y2));
            line.lineTo(std::max(x2, at + 3.0), y2);
        } else {
            line.cubicTo(QPointF(x1 + gap / 2.0, y1), QPointF(x2 - gap / 2.0, y2), QPointF(x2, y2));
        }
        painter->drawPath(line);
    }
}

// What a note loses when its string is struck again, under the bars.
void NotesLaneView::drawCuts(QPainter* painter) const {
    if (showsStrings() || playedMode_) {
        return;
    }
    QPen pen(warning_, 1.4);
    pen.setDashPattern({2.2, 2.2});
    painter->setPen(pen);
    painter->setBrush(Qt::NoBrush);
    for (const NoteBar& bar : geometry_.bars) {
        const double left = static_cast<double>(bar.x + bar.width);
        const double right = static_cast<double>(bar.writtenX + bar.writtenWidth);
        if (bar.cut && right - left > 4.0) {
            const double high = barHeight();
            painter->drawRoundedRect(QRectF(left + 1.0, middleOf(bar) - high / 2.0 + 1.0,
                                            right - left - 2.0, high - 2.0),
                                     2.0, 2.0);
        }
    }
}

void NotesLaneView::dropOthers() {
    others_ = {};
    othersImage_ = {};
}

void NotesLaneView::drawOthers(QPainter* painter) {
    if (!showOthers_ || showsStrings()) {
        dropOthers();
        return;
    }
    const double ratio = painter->device()->devicePixelRatio();
    Others now{.rowHeight = rowHeight_,
               .scrollY = scrollY_,
               .hues = trackHues_,
               .accent = accent_,
               .toPixels = painter->worldTransform() * QTransform::fromScale(ratio, ratio),
               .size = QSize(painter->device()->width(), painter->device()->height())};
    for (const NoteBar& bar : geometry_.bars) {
        if (bar.ghost) {
            now.bars.push_back(
                {.x = bar.x, .width = bar.width, .row = bar.row, .track = bar.track});
        }
    }
    if (now.bars.empty()) {
        dropOthers();
        return;
    }
    if (now != others_ || othersImage_.isNull()) {
        othersImage_ = QImage(now.size, QImage::Format_ARGB32_Premultiplied);
        othersImage_.fill(Qt::transparent);
        QPainter own(&othersImage_);
        drawGhosts(own, now.toPixels);
        own.end();
        othersImage_.setDevicePixelRatio(ratio);
        others_ = std::move(now);
    }
    painter->save();
    painter->resetTransform();
    painter->drawImage(QPointF(0.0, 0.0), othersImage_);
    painter->restore();
    if (!hoveredIndex_ || *hoveredIndex_ >= geometry_.bars.size() ||
        !geometry_.bars[*hoveredIndex_].ghost) {
        return;
    }
    // The one pointed at, over itself and on the same pixels.
    const NoteBar& bar = geometry_.bars[*hoveredIndex_];
    if (static_cast<double>(bar.width) < kPlainWidth) {
        drawPlainGhost(*painter, bar, true);
        return;
    }
    const double scale = others_.toPixels.m11();
    const QRect place = ghostPlace(bar, others_.toPixels);
    painter->save();
    painter->resetTransform();
    painter->scale(1.0 / ratio, 1.0 / ratio);
    painter->translate(place.topLeft());
    painter->scale(scale, scale);
    drawGhostBox(*painter, ghostBox(place.width() / scale, rowHeight_), hueForTrack(bar.track),
                 true);
    painter->restore();
}

// Where the bar of another track goes, in whole pixels: its row, with room
// around it for half of its border.
QRect NotesLaneView::ghostPlace(const NoteBar& bar, const QTransform& toPixels) const {
    const QRectF place = toPixels.mapRect(QRectF(
        static_cast<double>(bar.x) - 1.0, static_cast<double>(bar.row) * rowHeight_ - scrollY_,
        static_cast<double>(bar.width) + 1.0, rowHeight_));
    const int left = qRound(place.left());
    return {left, qRound(place.top()), qRound(place.right()) - left,
            static_cast<int>(std::ceil(rowHeight_ * toPixels.m11()))};
}

// Rounding each bar was most of a paint in a band. One is drawn for each track
// and width, and put where the bars go, on whole pixels; the wide ones are the
// two ends of one with its middle stretched.
void NotesLaneView::drawGhosts(QPainter& painter, const QTransform& toPixels) const {
    const double scale = toPixels.m11();
    const int end = static_cast<int>(std::ceil((kGhostRadius + 2.0) * scale));
    std::map<std::pair<std::uint32_t, int>, QImage> drawn;
    for (const NoteBar& bar : geometry_.bars) {
        if (!bar.ghost) {
            continue;
        }
        if (static_cast<double>(bar.width) < kPlainWidth) {
            painter.setWorldTransform(toPixels);
            drawPlainGhost(painter, bar, false);
            continue;
        }
        const QRect place = ghostPlace(bar, toPixels);
        const int left = place.x();
        const int top = place.y();
        const int wide = place.width();
        const int tall = place.height();
        if (top > painter.device()->height() || top + tall < 0) {
            continue;
        }
        const int kept = std::min(wide, 2 * end + 1);
        QImage& one = drawn[{bar.track, kept}];
        if (one.isNull()) {
            one = QImage(kept, tall, QImage::Format_ARGB32_Premultiplied);
            one.fill(Qt::transparent);
            QPainter own(&one);
            own.scale(scale, scale);
            drawGhostBox(own, ghostBox(kept / scale, rowHeight_), hueForTrack(bar.track), false);
        }
        painter.resetTransform();
        if (wide == kept) {
            painter.drawImage(QPoint(left, top), one);
            continue;
        }
        painter.drawImage(QPoint(left, top), one, QRect(0, 0, end, tall));
        painter.drawImage(QRect(left + end, top, wide - 2 * end, tall), one,
                          QRect(end, 0, 1, tall));
        painter.drawImage(QPoint(left + wide - end, top), one, QRect(end + 1, 0, end, tall));
    }
}

// One too narrow for a border. `hovered` goes over the bar as it is without.
void NotesLaneView::drawPlainGhost(QPainter& painter, const NoteBar& bar, bool hovered) const {
    const double y = static_cast<double>(bar.row) * rowHeight_ - scrollY_;
    if (y > height() || y + rowHeight_ < 0.0) {
        return;
    }
    painter.setRenderHint(QPainter::Antialiasing, false);
    painter.fillRect(
        QRectF(static_cast<double>(bar.x), y + 1.0, 2.0, std::max(1.0, rowHeight_ - 2.0)),
        faded(hueForTrack(bar.track), hovered ? 0.67 : 0.4));
    painter.setRenderHint(QPainter::Antialiasing, true);
}

const NoteBar* NotesLaneView::twinOf(std::size_t index) const {
    if (!aids() || showsStrings()) {
        return nullptr;
    }
    const NoteBar& bar = geometry_.bars[index];
    const auto together = [&bar](const NoteBar& other) {
        return !other.ghost && other.key == bar.key && other.string != bar.string &&
               other.x + other.width > bar.x && bar.x + bar.width > other.x;
    };
    for (std::size_t i = index + 1; i < geometry_.bars.size(); ++i) {
        const NoteBar& other = geometry_.bars[i];
        if (static_cast<double>(std::abs(other.x - bar.x)) >= kTwinRoom) {
            break;
        }
        if (together(other)) {
            return &other;
        }
    }
    for (std::size_t i = index; i-- > 0;) {
        const NoteBar& other = geometry_.bars[i];
        if (other.ghost || static_cast<double>(std::abs(other.x - bar.x)) >= kTwinRoom) {
            break;
        }
        if (together(other)) {
            return &other;
        }
    }
    return nullptr;
}

void NotesLaneView::drawBar(QPainter* painter, std::size_t index, bool lit) {
    const NoteBar& bar = geometry_.bars[index];
    const double high = barHeight();
    const double middle = middleOf(bar);
    const double y = middle - high / 2.0;
    const double x = static_cast<double>(bar.x);
    // A hair apart from the note after it.
    const double w =
        std::max(static_cast<double>(kMinNoteBarWidth), static_cast<double>(bar.width) - 1.0);
    if (y > height() || y + high < 0.0 || x > width() || x + w < 0.0) {
        return;
    }
    const bool dark = isDark(surface_);
    const bool guitar = aids() && bar.string > 0;
    const bool keys = !showsStrings();
    const bool own = guitar && colourByString_;
    const QColor string = guitar ? stringHue(bar.string) : QColor();
    const QColor base = own ? string : hueForTrack(bar.track);
    const int activeVoice = document_ != nullptr ? std::max(0, document_->caretVoice() - 1) : 0;
    // Another voice of the measure is hollow, so that it is told apart from the
    // one being written.
    const bool hollow = dimInactiveVoices_ && bar.inVoices && !rows_.front().drum &&
                        static_cast<int>(bar.voice) != activeVoice;
    const QColor fill = lit ? (dark ? QColor(0xef, 0xff, 0xfc) : beat_) : base;
    const QColor ink = hollow && !lit ? ink_ : textOn(fill);
    const double radius = std::min(4.0, high * 0.3);
    const double dim = litString() != 0 && bar.string > 0 && litString() != bar.string ? 0.2 : 1.0;
    const QRectF box(x, y, w, high);
    if (!lit) {
        occupied_.push_back(box);
    }
    if (!lit && w < kPlainWidth) {
        const bool chosen = isMarked(bar.selected, bar.atCaret);
        painter->setRenderHint(QPainter::Antialiasing, false);
        if (chosen || hoveredIndex_ == index) {
            painter->fillRect(box.adjusted(-1.5, -1.5, 1.5, 1.5), chosen ? accent_ : ink_);
        }
        painter->fillRect(box, bar.cut  ? warning_
                               : guitar ? faded(string, dim)
                                        : faded(base, hollow || bar.deadNote ? dim * 0.6 : dim));
        painter->setRenderHint(QPainter::Antialiasing, true);
        return;
    }

    painter->save();
    painter->setOpacity(dim);
    QPainterPath shape;
    shape.addRoundedRect(box, radius, radius);
    if (lit) { // the light of a note that sounds
        painter->setPen(Qt::NoPen);
        for (const auto& [grow, alpha] : {std::pair{6.0, 0.10}, {4.0, 0.16}, {2.0, 0.28}}) {
            painter->setBrush(faded(beat_, alpha));
            painter->drawRoundedRect(box.adjusted(-grow, -grow, grow, grow), radius + grow,
                                     radius + grow);
        }
    } else if (keys) {
        painter->fillRect(QRectF(x - 1.5, y, 1.5, high), surface_);
    }
    const double solid = lit ? 1.0 : hollow ? 0.24 : bar.deadNote ? 0.5 : bar.palmMute ? 0.72 : 1.0;
    painter->setPen(Qt::NoPen);
    if (solid < 1.0) {
        painter->setBrush(surface_); // what lies under it does not show through
        painter->drawPath(shape);
    }
    painter->setBrush(faded(fill, solid));
    painter->drawPath(shape);
    if (hollow && !lit) {
        painter->setPen(QPen(base, 1.5));
        painter->setBrush(Qt::NoBrush);
        painter->drawRoundedRect(box.adjusted(0.75, 0.75, -0.75, -0.75), radius, radius);
    }
    painter->setClipPath(shape, Qt::IntersectClip);

    // A note that starts out of view keeps its label in it.
    const double left = std::max(x, std::min(1.0, x + w - 44.0));
    const bool legible = high >= 11.0 && y >= -2.0 && y + high <= height() + 2.0 &&
                         bar.firstStroke && twinOf(index) == nullptr;
    double at = left + 5.0;
    if (guitar && keys && high >= 13.0 && w >= 34.0 && legible) {
        // The string, in the same numbered disc as all over the panel.
        const double r = high / 2.0 - 1.0;
        drawDisc(*painter, font_, left + r + 2.0, middle, r, bar.string,
                 own && !hollow ? ink : string, own && !hollow ? string : textOn(string));
        at = left + 2.0 * r + 6.0;
    } else if (guitar && !own) {
        painter->fillRect(QRectF(x, y, std::min(4.0, w), high), string);
        at = std::max(at, x + 7.0);
    }
    // As far as another note of its key on another string goes over it.
    double right = std::min(x + w, width()) - 3.0;
    if (guitar && keys) {
        for (std::size_t i = index + 1; i < geometry_.bars.size(); ++i) {
            const NoteBar& over = geometry_.bars[i];
            if (static_cast<double>(over.x) >= right) {
                break;
            }
            if (over.row == bar.row && over.string != bar.string && over.x > bar.x) {
                right = static_cast<double>(over.x) - 3.0;
                break;
            }
        }
    }
    double label = at - 3.0;
    if (legible) {
        const int size = std::clamp(static_cast<int>(std::lround(high * 0.8)), 11, 14);
        const QString pitch = showNames_ && !rows_.front().drum ? nameOf(bar) : QString();
        const QString place =
            bar.string > 0 && bar.fret >= 0
                ? QStringLiteral("%1\u00B7%2").arg(static_cast<int>(bar.string)).arg(bar.fret)
                : QString();
        QString text = guitar ? QString::number(std::max(0, bar.fret)) : pitch;
        QString more = guitar ? pitch : place;
        if (bar.deadNote) {
            text = QStringLiteral("\u00D7");
            more.clear();
        } else if (bar.harmonic && guitar) {
            text = QStringLiteral("\u2039%1\u203A").arg(text); // as in the tablature
        } else if (text.isEmpty()) {
            std::swap(text, more);
        }
        painter->setPen(ink);
        painter->setFont(sized(font_, bar.deadNote ? size + 3 : size, QFont::Bold));
        const double wide = widthOf(*painter, text);
        if (!text.isEmpty() && right - at >= wide) {
            write(*painter, at, middle, text);
            label = at + wide;
            painter->setFont(sized(font_, std::max(10, size - 2)));
            const double room = widthOf(*painter, more);
            if (!more.isEmpty() && right - label >= 6.0 + room + (bar.vibrato ? 26.0 : 0.0)) {
                painter->setPen(faded(ink, 0.8));
                write(*painter, label + 6.0, middle, more);
                label += 6.0 + room;
            }
        }
    }
    if (bar.palmMute && !lit) { // where no text is
        painter->save();
        painter->setClipRect(QRectF(label + 4.0, y, w, high), Qt::IntersectClip);
        painter->setPen(QPen(faded(ink, 0.35), 1.0));
        for (double i = std::max(0.0, std::floor(-x / 5.0) * 5.0); i < w + high && x + i < width();
             i += 5.0) {
            painter->drawLine(QPointF(x + i, y + high), QPointF(x + i + high * 0.6, y));
        }
        painter->restore();
    }
    if (bar.vibrato && right - label > 14.0) {
        const double swing = std::min(3.0, high * 0.2);
        QPolygonF wave;
        for (double i = 0.0; label + 7.0 + i <= right - 2.0; i += 1.0) {
            wave.append(QPointF(label + 7.0 + i, middle + std::sin(i / 2.1) * swing));
        }
        painter->setPen(QPen(ink, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter->drawPolyline(wave);
    }
    if ((bar.tremolo || bar.trill) && w >= 4.5 && high >= 5.0 && x + w - 2.0 > label + 3.0) {
        const double c = std::max(label + 4.0, x + w / 2.0);
        painter->setPen(QPen(faded(ink, 0.45), 1.1, Qt::SolidLine, Qt::RoundCap));
        painter->drawLine(QPointF(c - 1.8, middle + high * 0.2),
                          QPointF(c + 1.8, middle - high * 0.2));
    }
    if (bar.cut) {
        painter->fillRect(QRectF(x + w - 3.0, y, 3.0, high), warning_);
    }
    painter->restore();
    if (lit) {
        return;
    }

    painter->save();
    painter->setOpacity(dim);
    painter->setBrush(Qt::NoBrush);
    if (!bar.grace && bar.firstStroke && bar.writtenWidth > 0.0F &&
        (playedMode_ || bar.hasCustomTiming())) {
        // What is written, a thin line under what sounds.
        const double from = static_cast<double>(bar.writtenX);
        const double to = from + static_cast<double>(bar.writtenWidth);
        const double under = y + high + 0.5;
        painter->setPen(QPen(faded(ink_, 0.8), 1.2));
        painter->drawPolyline(QPolygonF({QPointF(from, under - 3.0), QPointF(from, under),
                                         QPointF(to, under), QPointF(to, under - 3.0)}));
    }
    const bool hovered = hoveredIndex_ == index;
    const bool chosen = isMarked(bar.selected, bar.atCaret);
    if (chosen) {
        painter->setOpacity(1.0);
        QPen pen(accent_, 2.0);
        if (selectedPass_ && *selectedPass_ != bar.pass) {
            pen.setDashPattern({2.0, 1.6}); // the same note, another time it plays
        }
        painter->setPen(pen);
        painter->drawRoundedRect(box.adjusted(-1.5, -1.5, 1.5, 1.5), radius + 1.5, radius + 1.5);
    } else if (hovered) {
        painter->setPen(QPen(ink_, 1.5));
        painter->drawRoundedRect(box.adjusted(-0.5, -0.5, 0.5, 0.5), radius, radius);
    }
    // The grip says where a note is made longer.
    if (!rows_.front().drum && !bar.grace && !bar.tremolo && !bar.trill &&
        (hovered || (chosen && selectedBars_ == 1)) && w > 22.0 && high >= 11.0 &&
        x + w < width()) {
        painter->setOpacity(1.0);
        painter->setPen(Qt::NoPen);
        painter->setBrush(chosen ? accent_ : ink_);
        painter->drawRoundedRect(QRectF(x + w - 3.0, middle - high * 0.32, 4.0, high * 0.64), 2.0,
                                 2.0);
    }
    painter->restore();
}

// One pitch on two strings at once is one bar over another: both are named on it.
void NotesLaneView::drawTwins(QPainter* painter) {
    const double high = barHeight();
    if (!aids() || showsStrings() || high < 13.0) {
        return;
    }
    for (std::size_t i = 0; i < geometry_.bars.size(); ++i) {
        const NoteBar& bar = geometry_.bars[i];
        if (bar.ghost || !bar.firstStroke || static_cast<double>(bar.width) < kPlainWidth) {
            continue;
        }
        const NoteBar* const twin = twinOf(i);
        const int solo = litString();
        if (twin == nullptr || twin->string < bar.string ||
            (solo != 0 && solo != bar.string && solo != twin->string)) {
            continue;
        }
        const double middle = middleOf(bar);
        if (middle < high / 2.0 || middle > height() - high / 2.0) {
            continue;
        }
        const double r = high / 2.0 - 1.0;
        const double right =
            std::min(static_cast<double>(std::min(bar.x + bar.width, twin->x + twin->width)),
                     width()) -
            3.0;
        double x = std::max(static_cast<double>(std::max(bar.x, twin->x)), 1.0);
        painter->setFont(sized(font_, 11, QFont::Bold));
        const std::array<const NoteBar*, 2> both{&bar, twin};
        std::array<double, 2> wide{};
        for (std::size_t k = 0; k < both.size(); ++k) {
            wide[k] = 2.0 * r + 10.0 + widthOf(*painter, QString::number(both[k]->fret));
        }
        // Without room for the frets, at least the two strings.
        const bool bare = x + wide[0] + wide[1] > right;
        if (bare && x + 4.0 * r + 5.0 > right) {
            continue;
        }
        for (std::size_t k = 0; k < both.size(); ++k) {
            const QColor hue = stringHue(both[k]->string);
            drawDisc(*painter, font_, x + r + 2.0, middle, r, both[k]->string,
                     colourByString_ ? kDarkText : hue, colourByString_ ? hue : textOn(hue));
            if (!bare) {
                painter->setPen(textOn(colourByString_ ? hue : hueForTrack(bar.track)));
                painter->setFont(sized(font_, 11, QFont::Bold));
                write(*painter, x + 2.0 * r + 5.0, middle, QString::number(both[k]->fret));
            }
            x += bare ? 2.0 * r + 2.0 : wide[k];
        }
    }
}

// Without the aids of the guitar, the arc that joins two notes of one attack.
void NotesLaneView::drawLegatoJoins(QPainter* painter) const {
    if (aids()) {
        return;
    }
    painter->setBrush(Qt::NoBrush);
    for (const LegatoJoin& join : geometry_.joins) {
        if (static_cast<double>(join.toX - join.fromX) < kJoinRoom) {
            continue;
        }
        const QPointF p0(static_cast<qreal>(join.fromX), static_cast<qreal>(join.fromY) - scrollY_);
        const QPointF p1(static_cast<qreal>(join.toX), static_cast<qreal>(join.toY) - scrollY_);
        if (std::max(p0.y(), p1.y()) < -12.0 || std::min(p0.y(), p1.y()) > height() + 12.0) {
            continue;
        }
        const qreal arch =
            std::clamp(std::hypot(p1.x() - p0.x(), p1.y() - p0.y()) * 0.25, 4.0, 9.0);
        const QPointF bend((p0.x() + p1.x()) / 2.0 - (p0.y() == p1.y() ? 0.0 : arch),
                           (p0.y() + p1.y()) / 2.0 - (p0.y() == p1.y() ? arch : 0.0));
        painter->setPen(QPen(
            isMarked(join.selected, join.atCaret) ? accent_ : faded(hueForTrack(join.track), 0.88),
            1.5, Qt::SolidLine, Qt::RoundCap));
        QPainterPath path(p0);
        path.quadTo(bend, p1);
        painter->drawPath(path);
    }
}

double NotesLaneView::bendRise(double cents) const noexcept {
    const double high = barHeight();
    // From the edge of the bar, so that it never covers the fret.
    return showsStrings() ? high / 2.0 + 3.0 + cents / 200.0 * std::min(12.0, rowHeight_ * 0.28)
                          : std::max(high / 2.0 + 2.0, cents / 100.0 * rowHeight_);
}

void NotesLaneView::drawPitchLines(QPainter* painter) {
    if (geometry_.pitchPoints.empty()) {
        return;
    }
    QPolygonF line;
    for (std::size_t i = 0; i < geometry_.bars.size(); ++i) {
        const NoteBar& bar = geometry_.bars[i];
        // The marks of the guitar say a vibrato and a slide to the next note.
        if (bar.pitchCount < 2 || (aids() && !bar.glides) ||
            static_cast<double>(bar.width) < kJoinRoom ||
            bar.pitchStart + static_cast<std::size_t>(bar.pitchCount) >
                geometry_.pitchPoints.size()) {
            continue;
        }
        const double middle = middleOf(bar);
        const double flat = (static_cast<double>(bar.row) + 0.5) * rowHeight_;
        const double last = static_cast<double>(bar.x + bar.width) - (bar.bend > 0 ? 6.0 : 0.0);
        line.clear();
        for (std::uint32_t k = 0; k < bar.pitchCount; ++k) {
            const QPointF& point = geometry_.pitchPoints[bar.pitchStart + k];
            const double cents = (flat - point.y()) / rowHeight_ * 100.0;
            const double y = bar.bend > 0     ? middle - bendRise(std::max(0.0, cents))
                             : showsStrings() ? middle - cents / 200.0 * rowHeight_ * 0.4
                                              : middle - cents / 100.0 * rowHeight_;
            line.append(QPointF(std::min(point.x(), last), y));
        }
        const QRectF bounds = line.boundingRect();
        if (bounds.bottom() < -4.0 || bounds.top() > height() + 4.0) {
            continue;
        }
        painter->save();
        if (litString() != 0 && litString() != bar.string) {
            painter->setOpacity(0.2);
        }
        painter->setBrush(Qt::NoBrush);
        painter->setPen(QPen(surface_, 5.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter->drawPolyline(line);
        painter->setPen(QPen(ink_, 2.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter->drawPolyline(line);
        for (qsizetype k = 1; k < line.size(); ++k) {
            occupied_.push_back(
                QRectF(line[k - 1], line[k]).normalized().adjusted(0.0, -3.0, 0.0, 3.0));
        }
        if (bar.bend > 0) {
            const auto top = std::ranges::min_element(line, {}, &QPointF::y);
            if (bar.selected && selectedBars_ == 1 && bar.width > 26.0F && !bar.grace) {
                drawBendPoints(painter, i);
            } else { // the arrow of the tablature
                painter->setPen(Qt::NoPen);
                painter->setBrush(ink_);
                painter->drawPolygon(QPolygonF({*top + QPointF(0.0, -4.0), *top + QPointF(4.5, 4.0),
                                                *top + QPointF(-4.5, 4.0)}));
            }
        }
        painter->restore();
    }
}

std::vector<QPointF> NotesLaneView::bendPoints(std::size_t index) const {
    std::vector<QPointF> places;
    const NoteBar& bar = geometry_.bars[index];
    const core::Note* const note = document_ != nullptr && document_->song()
                                       ? core::noteAt(*document_->song(), bar.ref())
                                       : nullptr;
    if (note == nullptr) {
        return places;
    }
    const std::vector<core::BendPoint>& points =
        drag_.bend.empty() ? note->effects.bend.points() : drag_.bend;
    const double w = static_cast<double>(bar.width) - 1.0;
    for (const core::BendPoint& point : points) {
        places.emplace_back(static_cast<double>(bar.x) +
                                std::clamp(point.position / 100.0 * w, 2.0, std::max(2.0, w - 6.0)),
                            middleOf(bar) - bendRise(point.cents));
    }
    return places;
}

void NotesLaneView::drawBendPoints(QPainter* painter, std::size_t index) {
    const std::vector<QPointF> points = bendPoints(index);
    if (!drag_.bend.empty()) { // as it will be when it is let go
        painter->setPen(QPen(accent_, 2.0, Qt::DashLine));
        painter->drawPolyline(QPolygonF(QList<QPointF>(points.begin(), points.end())));
    }
    for (std::size_t k = 0; k < points.size(); ++k) {
        painter->setPen(QPen(k == 0 ? accent_ : surface_, 1.5));
        painter->setBrush(k == 0 ? surface_ : accent_);
        const double r = k == 0 ? 3.0 : 5.0;
        painter->drawEllipse(points[k], r, r);
        if (k > 0) {
            signs_.push_back({.box = QRectF(points[k].x() - 9.0, points[k].y() - 9.0, 18.0, 18.0),
                              .kind = NotesSign::Kind::BendPoint,
                              .bar = index,
                              .other = k});
        }
    }
}

std::optional<QPointF> NotesLaneView::freeSpot(double w, double h,
                                               std::initializer_list<QPointF> tries) {
    for (const QPointF& centre : tries) {
        const QRectF box(centre.x() - w / 2.0, centre.y() - h / 2.0, w, h);
        if (box.left() < 1.0 || box.right() > width() - 1.0 || box.top() < 1.0 ||
            box.bottom() > height() - 1.0) {
            continue;
        }
        if (std::ranges::none_of(occupied_,
                                 [grown = box.adjusted(-1.0, 0.0, 1.0, 0.0)](const QRectF& taken) {
                                     return taken.intersects(grown);
                                 })) {
            occupied_.push_back(box);
            return centre;
        }
    }
    return std::nullopt;
}

// Between two notes that join: H, P or the line of a slide, as in the tablature.
void NotesLaneView::drawJoinSigns(QPainter* painter) {
    if (!aids() || rowHeight_ < 10.0) {
        return;
    }
    const double high = barHeight();
    for (const StringPath& path : geometry_.strings) {
        const NoteBar& from = geometry_.bars[path.from];
        const NoteBar& to = geometry_.bars[path.to];
        if (path.join == StringJoin::None || path.rest > 0.15 ||
            std::min(from.width, to.width) < 18.0F ||
            (litString() != 0 && litString() != path.string)) {
            continue;
        }
        const double x = static_cast<double>(from.x + from.width + to.x) / 2.0;
        const double a = middleOf(from);
        const double b = middleOf(to);
        const bool up = to.key > from.key;
        const bool slide = path.join == StringJoin::Slide;
        const double top = std::min(a, b) - high / 2.0;
        const double bottom = std::max(a, b) + high / 2.0;
        const QColor hue = stringHue(path.string);
        std::optional<QPointF> at;
        painter->setBrush(Qt::NoBrush);
        painter->setFont(sized(font_, 10, QFont::Bold));
        if (showsStrings()) {
            if (drop() == 0.0 || x < 10.0 || x > width() - 10.0) {
                continue;
            }
            at = freeSpot(20.0, 13.0, {QPointF(x, top - 8.0)});
            if (!at) {
                continue;
            }
            at->setY(top - 10.5);
            painter->setPen(QPen(hue, 2.0, Qt::SolidLine, Qt::RoundCap));
            if (slide) {
                const double k = up ? 2.0 : -2.0;
                painter->drawLine(QPointF(x - 9.0, top - 3.5 + k), QPointF(x + 9.0, top - 3.5 - k));
            } else {
                QPainterPath arc(QPointF(x - 10.0, top - 1.5));
                arc.quadTo(QPointF(x, top - 8.0), QPointF(x + 10.0, top - 1.5));
                painter->drawPath(arc);
            }
        } else {
            const QPointF between(x, (a + b) / 2.0);
            const bool room = bottom - top - 2.0 * high >= 14.0;
            at = freeSpot(13.0, 13.0,
                          {room ? between : QPointF(x, top - 8.0), QPointF(x, top - 8.0),
                           QPointF(x, bottom + 8.0), QPointF(x - 8.0, top - 8.0),
                           QPointF(x + 8.0, bottom + 8.0)});
            if (!at) {
                continue;
            }
            painter->setPen(QPen(hue, 1.5));
            painter->setBrush(surface_);
            painter->drawRoundedRect(QRectF(at->x() - 6.5, at->y() - 6.5, 13.0, 13.0), 4.0, 4.0);
        }
        painter->setPen(ink_);
        if (slide && !showsStrings()) {
            const double k = up ? 3.5 : -3.5;
            painter->setPen(QPen(ink_, 2.0, Qt::SolidLine, Qt::RoundCap));
            painter->drawLine(*at + QPointF(-3.5, k), *at + QPointF(3.5, -k));
        } else {
            writeCentred(*painter, at->x(), at->y(),
                         slide ? QStringLiteral("sl.")
                         : up  ? QStringLiteral("H")
                               : QStringLiteral("P"));
        }
        signs_.push_back({.box = QRectF(at->x() - 8.0, at->y() - 7.0, 16.0, 14.0),
                          .kind = slide ? NotesSign::Kind::Slide
                                  : up  ? NotesSign::Kind::HammerOn
                                        : NotesSign::Kind::PullOff,
                          .bar = path.from,
                          .other = path.to});
    }
}

// How far a bend goes, with the word of the tablature.
void NotesLaneView::drawBendTexts(QPainter* painter) {
    if (!aids()) {
        return;
    }
    painter->setFont(sized(font_, 11, QFont::Bold));
    for (std::size_t i = 0; i < geometry_.bars.size(); ++i) {
        const NoteBar& bar = geometry_.bars[i];
        if (bar.ghost || bar.bend <= 0 || !bar.firstStroke ||
            static_cast<double>(bar.width) < kJoinRoom) {
            continue;
        }
        const std::vector<QPointF> points = bendPoints(i);
        if (points.empty()) {
            continue;
        }
        const QPointF top = *std::ranges::min_element(points, {}, &QPointF::y);
        const QString text = bendText(bar.bend);
        const double w = widthOf(*painter, text) + 6.0;
        const std::optional<QPointF> at =
            freeSpot(w, 14.0,
                     {top + QPointF(0.0, -14.0), top + QPointF(-w / 2.0 - 6.0, -9.0),
                      top + QPointF(w / 2.0 + 6.0, -11.0), top + QPointF(w, -14.0),
                      top + QPointF(-w / 2.0 - 8.0, 4.0), top + QPointF(0.0, -26.0)});
        if (!at) {
            continue;
        }
        painter->setPen(faded(ink_, litString() != 0 && litString() != bar.string ? 0.2 : 1.0));
        writeCentred(*painter, at->x(), at->y(), text);
        signs_.push_back({.box = QRectF(at->x() - w / 2.0, at->y() - 7.0, w, 14.0),
                          .kind = NotesSign::Kind::Bend,
                          .bar = i,
                          .other = i});
    }
}

// The note a click would write.
// The lines of the strings with the fret of each note where it starts, as a
// tablature writes them, and the techniques it has signs for.
void NotesLaneView::drawTablature(QPainter* painter) const {
    if (!showsStrings()) {
        return;
    }
    const auto lineOf = [this](int row) {
        return std::floor((static_cast<double>(row) + 0.5) * rowHeight_ - scrollY_) + 0.5;
    };
    const double top = lineOf(0);
    const double bottom = lineOf(static_cast<int>(rows_.size()) - 1);
    painter->setPen(QPen(faded(ink_, 0.4), 1.0));
    for (int row = 0; row < static_cast<int>(rows_.size()); ++row) {
        painter->drawLine(QPointF(0.0, lineOf(row)), QPointF(width(), lineOf(row)));
    }
    const std::optional<PlayedTime> time = played();
    painter->setPen(QPen(faded(ink_, 0.7), 1.0));
    for (const audio::PlayedMeasure& measure : time->measuresInView()) {
        const double x = std::floor(time->x(measure.start)) + 0.5;
        painter->drawLine(QPointF(x, top), QPointF(x, bottom));
    }
    drawSelectionBand(painter);

    // The slurs of hammer-ons and pull-offs, the lines of slides.
    painter->setBrush(Qt::NoBrush);
    for (const StringPath& path : geometry_.strings) {
        if (path.join == StringJoin::None) {
            continue;
        }
        const NoteBar& from = geometry_.bars[path.from];
        const NoteBar& to = geometry_.bars[path.to];
        const double y = lineOf(from.row);
        const double x1 = static_cast<double>(from.x);
        const double x2 = static_cast<double>(to.x);
        painter->setPen(QPen(ink_, 1.3, Qt::SolidLine, Qt::RoundCap));
        if (path.join == StringJoin::Slide) {
            const double rise = to.fret >= from.fret ? 4.0 : -4.0;
            painter->drawLine(QPointF(x1 + 16.0, y + rise), QPointF(x2 - 3.0, y - rise));
        } else {
            QPainterPath slur(QPointF(x1 + 6.0, y - 7.0));
            slur.quadTo(QPointF((x1 + x2) / 2.0 + 6.0, y - 15.0), QPointF(x2 + 6.0, y - 7.0));
            painter->drawPath(slur);
        }
    }
    painter->setFont(sized(font_, 12, QFont::DemiBold));
    for (std::size_t i = 0; i < geometry_.bars.size(); ++i) {
        const NoteBar& bar = geometry_.bars[i];
        if (bar.ghost || bar.string <= 0) {
            continue;
        }
        const QString text = bar.deadNote   ? QStringLiteral("\u00D7")
                             : bar.harmonic ? QStringLiteral("\u2039%1\u203A").arg(bar.fret)
                                            : QString::number(bar.fret);
        const double x = static_cast<double>(bar.x);
        const double y = lineOf(bar.row);
        const QRectF box(x - 1.0, y - 7.5, widthOf(*painter, text) + 6.0, 15.0);
        const bool pointed = hoveredIndex_ == i;
        painter->setPen(bar.selected ? QPen(accent_, 1.2) : QPen(Qt::NoPen));
        painter->setBrush(surface_);
        painter->drawRoundedRect(box, 3.0, 3.0);
        if (bar.selected || pointed) {
            painter->setBrush(faded(accent_, bar.selected ? 0.25 : 0.12));
            painter->drawRoundedRect(box, 3.0, 3.0);
        }
        painter->setPen(colourByString_ ? stringHue(bar.string) : ink_);
        write(*painter, x + 2.0, y, text);
        if (bar.bend != 0) {
            painter->setPen(QPen(ink_, 1.3, Qt::SolidLine, Qt::RoundCap));
            QPainterPath up(QPointF(box.right() + 1.0, y));
            up.quadTo(QPointF(box.right() + 8.0, y), QPointF(box.right() + 8.0, y - 9.0));
            painter->setBrush(Qt::NoBrush);
            painter->drawPath(up);
            painter->drawPolyline(
                QPolygonF({QPointF(box.right() + 5.0, y - 6.0), QPointF(box.right() + 8.0, y - 9.5),
                           QPointF(box.right() + 11.0, y - 6.0)}));
        }
    }
}

void NotesLaneView::drawPreview(QPainter* painter) const {
    std::optional<GhostNote> ghost = ghost_;
    if (!ghost && twin_ != nullptr && twin_->ghost_) {
        ghost = twin_->ghost_; // in the row it has here
        const auto row = std::ranges::find_if(rows_, [&](const PitchRow& each) {
            return each.string > 0 ? each.string == ghost->string : each.key == ghost->key;
        });
        if (row == rows_.end()) {
            return;
        }
        ghost->row = static_cast<int>(row - rows_.begin());
    }
    if (!ghost || drag_.pressed || !band_.isEmpty()) {
        return;
    }
    const double high = barHeight();
    const double middle = (static_cast<double>(ghost->row) + 0.5) * rowHeight_ - scrollY_ + drop();
    const QRectF box(ghost->x, middle - high / 2.0, std::max(ghost->width - 1.0, 8.0), high);
    const bool guitar = aids() && ghost->string > 0;
    const QColor hue =
        guitar ? stringHue(ghost->string) : hueForTrack(static_cast<std::uint32_t>(currentTrack()));
    QPen pen(hue, 1.5);
    pen.setDashPattern({2.7, 2.0});
    painter->setPen(pen);
    painter->setBrush(faded(hue, 0.28));
    painter->drawRoundedRect(box, 4.0, 4.0);
    painter->setFont(sized(font_, 12, QFont::Bold));
    const QString text = rows_.empty() || rows_.front().drum ? QString()
                         : guitar                            ? QString::number(ghost->fret)
                                                             : pitchLabel(ghost->key, lastKey_);
    if (high >= 11.0 && box.width() > widthOf(*painter, text) + 6.0) {
        painter->setPen(ink_);
        write(*painter, box.x() + 6.0, middle, text);
    }
}

void NotesLaneView::drawDragLabel(QPainter* painter) const {
    if (dragText_.isEmpty()) {
        return;
    }
    painter->setFont(sized(font_, 12, QFont::DemiBold));
    const double w = widthOf(*painter, dragText_) + 16.0;
    const QRectF box(std::clamp(hoverPos_.x() + 14.0, 4.0, std::max(4.0, width() - w - 4.0)),
                     std::clamp(hoverPos_.y() - 34.0, 4.0, std::max(4.0, height() - 28.0)), w,
                     24.0);
    const QColor hue = refusedStrings_ != 0 ? warning_ : accent_;
    painter->setPen(QPen(hue, 1.2));
    painter->setBrush(surface_);
    painter->drawRoundedRect(box, 6.0, 6.0);
    painter->setPen(refusedStrings_ != 0 ? warning_ : ink_);
    write(*painter, box.x() + 8.0, box.center().y(), dragText_);
}

QString NotesLaneView::nameOf(const NoteBar& bar) const {
    return showsStrings() ? pitchLabel(bar.key, lastKey_)
                          : rows_[static_cast<std::size_t>(bar.row)].label;
}

} // namespace ghostnote::app
