// SPDX-License-Identifier: AGPL-3.0-or-later
#include "lyric_row_item.hpp"

#include <QCursor>
#include <QFontMetricsF>
#include <QHoverEvent>
#include <QLineF>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPen>

#include <algorithm>
#include <cmath>
#include <utility>

namespace ghostnote::app {

namespace {

// Of the size of the words.
constexpr double kSmallest = 0.56;   // the words may shrink to
constexpr double kSmallText = 0.56;  // chord names and frets
constexpr double kStringGap = 0.52;  // between two strings
constexpr double kNoteHeight = 0.46; // a note of the melody
constexpr double kSemitone = 0.13;   // one note over another, at most
constexpr double kWordsHeight = 1.5;
constexpr double kBaseline = 1.08; // down from the top of the words
constexpr double kDragStarts = 5.0;

} // namespace

LyricRowItem::LyricRowItem(QQuickItem* parent) : QQuickPaintedItem(parent) {
    setAntialiasing(true);
    setAcceptedMouseButtons(Qt::LeftButton);
    setAcceptHoverEvents(true);
    connect(this, &LyricRowItem::coloursChanged, this, [this] { update(); });
}

void LyricRowItem::setSheet(LyricSheetModel* sheet) {
    if (sheet == sheet_) {
        return;
    }
    if (sheet_ != nullptr) {
        disconnect(sheet_, nullptr, this, nullptr);
    }
    sheet_ = sheet;
    if (sheet_ != nullptr) {
        connect(sheet_, &LyricSheetModel::rowEdited, this, [this](int row) {
            if (row == row_) {
                read();
            }
        });
        connect(sheet_, &LyricSheetModel::modelReset, this, &LyricRowItem::read);
        connect(sheet_, &LyricSheetModel::playedChanged, this, [this] {
            const bool lit = sheet_->playedRow() == row_;
            if (lit || lit_) {
                lit_ = lit;
                update();
            }
        });
    }
    read();
    emit sheetChanged();
}

void LyricRowItem::setRow(int row) {
    if (row == row_) {
        return;
    }
    row_ = row;
    read();
    emit rowChanged();
}

void LyricRowItem::setMusic(Music music) {
    if (music == music_) {
        return;
    }
    music_ = music;
    layOut();
    emit styleChanged();
}

void LyricRowItem::setFont(const QFont& font) {
    if (font == font_) {
        return;
    }
    font_ = font;
    layOut();
    emit styleChanged();
}

void LyricRowItem::setCursorAt(int cursor) {
    if (cursor != cursor_) {
        cursor_ = cursor;
        emit cursorChanged();
    }
}

void LyricRowItem::setSelectionStart(int position) {
    if (position != selectionStart_) {
        selectionStart_ = position;
        update();
        emit cursorChanged();
    }
}

void LyricRowItem::setSelectionEnd(int position) {
    if (position != selectionEnd_) {
        selectionEnd_ = position;
        update();
        emit cursorChanged();
    }
}

// The row's notes and words as they are now.
void LyricRowItem::read() {
    const bool dragged = dragging();
    drag_.reset();
    notes_ = sheet_ ? sheet_->music(row_) : LyricRowMusic{};
    words_ = sheet_ ? sheet_->words(row_) : LyricRowWords{};
    lit_ = sheet_ && sheet_->playedRow() == row_;
    const auto [low, high] =
        std::ranges::minmax_element(notes_.notes, {}, &LyricRowMusic::Note::pitch);
    lowest_ = low != notes_.notes.end() ? low->pitch : 0;
    range_ = low != notes_.notes.end() ? high->pitch - low->pitch : 0;
    layOut();
    if (dragged) {
        emit draggingChanged();
    }
}

LyricRowStyle LyricRowItem::style() const {
    const double size = wordFont().pixelSize();
    return {.width = width(),
            .size = size,
            .leastSize = size * kSmallest,
            .leastNote = size * (music_ == Tablature ? 0.75 : 0.45),
            .barRoom = size * 0.5,
            .flowing = music_ == Chords};
}

QFont LyricRowItem::wordFont() const {
    QFont font = font_;
    if (font.pixelSize() <= 0) {
        font.setPixelSize(26);
    }
    return font;
}

QFont LyricRowItem::smallFont(bool strong) const {
    QFont font = wordFont();
    font.setPixelSize(std::max(9, static_cast<int>(std::lround(font.pixelSize() * kSmallText))));
    font.setWeight(strong ? QFont::DemiBold : QFont::Medium);
    return font;
}

LyricRowItem::Heights LyricRowItem::heights() const {
    const double size = wordFont().pixelSize();
    Heights out{.chords = size * (notes_.chords.empty() ? 0.3 : 0.86),
                .words = size * kWordsHeight};
    if (music_ == Tablature && notes_.strings > 0) {
        out.music = size * kStringGap * notes_.strings;
    } else if (music_ != Chords) {
        out.music = size * 2.1;
    }
    out.step = out.chords + out.music + out.words + size * 0.4;
    return out;
}

void LyricRowItem::layOut() {
    const QFontMetricsF words(wordFont());
    const QFontMetricsF chords(smallFont(true));
    content_ = {.starts = notes_.starts,
                .length = notes_.length,
                .bars = notes_.bars,
                .notes = words_.notes};
    content_.marks.reserve(notes_.chords.size());
    for (const auto& [at, name] : notes_.chords) {
        content_.marks.emplace_back(at, chords.horizontalAdvance(name) + words.height() * 0.2);
    }
    for (const LyricRowWords::Part& part : words_.parts) {
        content_.widths.push_back(
            words.horizontalAdvance(words_.text.mid(part.begin, part.end - part.begin)));
        content_.wordStart.push_back(part.wordStart ? char{1} : char{0});
        content_.wordEnd.push_back(part.wordEnd ? char{1} : char{0});
    }
    geometry_ = layOutLyricRow(content_, style());
    const Heights parts = heights();
    setImplicitHeight(std::ceil(static_cast<double>(geometry_.lines) * parts.step -
                                wordFont().pixelSize() * 0.4));
    emit cursorChanged();
    update();
}

void LyricRowItem::geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) {
    QQuickPaintedItem::geometryChange(newGeometry, oldGeometry);
    if (newGeometry.width() != oldGeometry.width()) {
        layOut();
    }
}

QRectF LyricRowItem::cursorRect(int position) const {
    const Heights parts = heights();
    const double size = wordFont().pixelSize();
    const auto at = [&](double x, std::size_t line) {
        return QRectF(
            x, static_cast<double>(line) * parts.step + parts.chords + parts.music + size * 0.12,
            2.0, size * 1.22);
    };
    if (position < 0 || geometry_.columns.empty()) {
        return {};
    }
    const std::vector<LyricRowWords::Part>& written = words_.parts;
    std::size_t k = written.size();
    if (!words_.borrowed) {
        while (k > 0 && written[k - 1].begin > position) {
            --k;
        }
    } else {
        k = 0;
    }
    if (k == 0) {
        const bool any = !written.empty() && !words_.borrowed;
        const auto line = any ? geometry_.spots.front().line : geometry_.columns.front().line;
        return at(any ? geometry_.spots.front().x : geometry_.columns.front().x, line);
    }
    const LyricRowWords::Part& part = written[k - 1];
    const LyricRowGeometry::Spot& spot = geometry_.spots[k - 1];
    if (position <= part.end) {
        const double before =
            QFontMetricsF(wordFont())
                .horizontalAdvance(words_.text.mid(part.begin, position - part.begin)) *
            geometry_.scale;
        return at(spot.x + before, spot.line);
    }
    if (k < written.size()) {
        return at(geometry_.spots[k].x, geometry_.spots[k].line);
    }
    const std::size_t next = words_.notes[k - 1] + 1;
    if (next < geometry_.columns.size()) {
        return at(geometry_.columns[next].x, geometry_.columns[next].line);
    }
    return at(spot.x + spot.width + size * geometry_.scale * 0.3, spot.line);
}

int LyricRowItem::positionAt(double x, double y) const {
    if (words_.borrowed || words_.parts.empty()) {
        return 0;
    }
    const auto line = static_cast<std::size_t>(
        std::clamp(std::floor(y / heights().step), 0.0, static_cast<double>(geometry_.lines - 1)));
    const std::size_t k = geometry_.syllableNear(x, line).value_or(0);
    const LyricRowWords::Part& part = words_.parts[k];
    const LyricRowGeometry::Spot& spot = geometry_.spots[k];
    if (k + 1 == words_.parts.size() && x > spot.x + spot.width + wordFont().pixelSize() * 0.5) {
        return static_cast<int>(words_.text.size());
    }
    const QFontMetricsF metrics(wordFont());
    int best = part.begin;
    double away = std::abs(spot.x - x);
    for (int at = part.begin + 1; at <= part.end; ++at) {
        const double here =
            spot.x + metrics.horizontalAdvance(words_.text.mid(part.begin, at - part.begin)) *
                         geometry_.scale;
        if (std::abs(here - x) < away) {
            away = std::abs(here - x);
            best = at;
        }
    }
    return best;
}

double LyricRowItem::lastLine() const {
    const Heights parts = heights();
    return static_cast<double>(geometry_.lines - 1) * parts.step + parts.chords + parts.music +
           parts.words / 2.0;
}

QPointF LyricRowItem::syllableCentre(int syllable) const {
    if (syllable < 0 || static_cast<std::size_t>(syllable) >= geometry_.spots.size()) {
        return {};
    }
    const LyricRowGeometry::Spot& spot = geometry_.spots[static_cast<std::size_t>(syllable)];
    const Heights parts = heights();
    return {spot.x + spot.width / 2.0, static_cast<double>(spot.line) * parts.step + parts.chords +
                                           parts.music + parts.words / 2.0};
}

double LyricRowItem::noteTop(std::size_t note) const {
    const double size = wordFont().pixelSize();
    const Heights parts = heights();
    const double tall = size * kNoteHeight;
    const double step =
        range_ > 0 ? std::min(size * kSemitone, (parts.music - tall) / range_) : 0.0;
    const double above = lowest_ + range_ / 2.0 - notes_.notes[note].pitch;
    return static_cast<double>(geometry_.columns[note].line) * parts.step + parts.chords +
           (parts.music - tall) / 2.0 + above * step;
}

QPointF LyricRowItem::noteCentre(int note) const {
    if (note < 0 || static_cast<std::size_t>(note) >= notes_.notes.size()) {
        return {};
    }
    const auto i = static_cast<std::size_t>(note);
    const double size = wordFont().pixelSize();
    const LyricRowGeometry::Column& column = geometry_.columns[i];
    if (music_ == Tablature && !notes_.notes[i].frets.empty()) {
        const Heights parts = heights();
        return {column.x + size * 0.35,
                static_cast<double>(column.line) * parts.step + parts.chords +
                    (notes_.notes[i].frets.front().first + 0.5) * size * kStringGap};
    }
    return {column.x + size * 0.2, noteTop(i) + size * kNoteHeight / 2.0};
}

std::optional<std::size_t> LyricRowItem::syllableUnder(QPointF point) const {
    if (words_.borrowed) {
        return std::nullopt;
    }
    const Heights parts = heights();
    for (std::size_t k = 0; k < geometry_.spots.size(); ++k) {
        const LyricRowGeometry::Spot& spot = geometry_.spots[k];
        const double top = static_cast<double>(spot.line) * parts.step + parts.chords + parts.music;
        if (QRectF(spot.x, top, spot.width, parts.words).contains(point)) {
            return k;
        }
    }
    return std::nullopt;
}

std::optional<std::size_t> LyricRowItem::noteUnder(QPointF point) const {
    if (music_ == Chords) {
        return std::nullopt;
    }
    const Heights parts = heights();
    for (std::size_t i = 0; i < geometry_.columns.size(); ++i) {
        const LyricRowGeometry::Column& column = geometry_.columns[i];
        const double top = static_cast<double>(column.line) * parts.step + parts.chords;
        if (QRectF(column.x, top, column.width * notes_.notes[i].part, parts.music)
                .contains(point)) {
            return i;
        }
    }
    return std::nullopt;
}

void LyricRowItem::mousePressEvent(QMouseEvent* event) {
    drag_ = Drag{.syllable = syllableUnder(event->position()), .from = event->position()};
    if (drag_->syllable) {
        drag_->grabbed = event->position().x() - geometry_.spots[*drag_->syllable].x;
    }
    setKeepMouseGrab(true); // not to scroll the sheet
    event->accept();
}

void LyricRowItem::mouseMoveEvent(QMouseEvent* event) {
    if (!drag_ || !drag_->syllable || !sheet_ || sheet_->marking()) {
        return;
    }
    const QPointF at = event->position();
    if (!drag_->moved) {
        if (QLineF(drag_->from, at).length() < kDragStarts) {
            return;
        }
        drag_->moved = true;
        setCursor(Qt::ClosedHandCursor);
        emit draggingChanged();
    }
    drag_->x = at.x() - drag_->grabbed;
    drag_->y = at.y() - drag_->from.y();
    const std::size_t k = *drag_->syllable;
    const std::size_t least = k > 0 ? std::min(words_.notes[k - 1], notes_.notes.size() - 1) : 0;
    const auto line = static_cast<std::size_t>(std::clamp(
        std::floor(at.y() / heights().step), 0.0, static_cast<double>(geometry_.lines - 1)));
    const auto note = static_cast<int>(geometry_.noteNear(drag_->x, line, least));
    if (note != drag_->note) {
        drag_->note = note;
        drag_->notes = sheet_->moved(row_, static_cast<int>(k), note);
    }
    update();
}

void LyricRowItem::mouseReleaseEvent(QMouseEvent* event) {
    if (!drag_) {
        return;
    }
    const Drag done = *std::exchange(drag_, std::nullopt);
    setKeepMouseGrab(false);
    if (done.moved) {
        unsetCursor();
        update();
        emit draggingChanged();
        if (done.note >= 0 && words_.notes[*done.syllable] != static_cast<std::size_t>(done.note)) {
            emit dropped(static_cast<int>(*done.syllable), done.note);
        }
        return;
    }
    const QPointF at = event->position();
    if (!done.syllable) {
        if (const auto note = noteUnder(at)) {
            emit notePressed(static_cast<int>(*note));
            return;
        }
    }
    emit pressed(positionAt(at.x(), at.y()), false);
}

void LyricRowItem::mouseUngrabEvent() {
    if (drag_) {
        const bool moved = drag_->moved;
        drag_.reset();
        update();
        if (moved) {
            unsetCursor();
            emit draggingChanged();
        }
    }
}

void LyricRowItem::mouseDoubleClickEvent(QMouseEvent* event) {
    emit pressed(positionAt(event->position().x(), event->position().y()), true);
}

void LyricRowItem::hoverMoveEvent(QHoverEvent* event) {
    if (!drag_) {
        setCursor(syllableUnder(event->position()) ? Qt::OpenHandCursor
                  : noteUnder(event->position())   ? Qt::PointingHandCursor
                                                   : Qt::IBeamCursor);
    }
}

void LyricRowItem::paint(QPainter* painter) {
    if (geometry_.columns.empty()) {
        return;
    }
    const bool moving = drag_ && drag_->moved && drag_->notes.size() == words_.notes.size();
    const std::vector<std::size_t>& notes = moving ? drag_->notes : words_.notes;
    painter->setRenderHint(QPainter::TextAntialiasing);
    drawMusic(*painter, notes);
    if (moving) {
        std::vector<LyricRowGeometry::Spot> spots =
            lyricSpots(geometry_, content_, drag_->notes, style());
        drawWords(*painter, notes, spots);
    } else {
        drawWords(*painter, notes, geometry_.spots);
    }
}

void LyricRowItem::drawMusic(QPainter& painter, const std::vector<std::size_t>& notes) const {
    const double size = wordFont().pixelSize();
    const Heights parts = heights();
    const std::size_t count = notes_.notes.size();
    const auto top = [&](std::size_t line) {
        return static_cast<double>(line) * parts.step;
    };

    painter.setFont(smallFont(true));
    painter.setPen(ink_);
    for (const auto& [when, name] : notes_.chords) {
        const LyricRowGeometry::Spot at = geometry_.at(content_, when);
        painter.drawText(QPointF(at.x, top(at.line) + size * 0.55), name);
    }
    if (music_ == Chords) {
        return;
    }

    const bool tab = music_ == Tablature && notes_.strings > 0;
    const double gap = size * kStringGap;
    painter.setPen(QPen(staffLine_, 1.0));
    if (tab) {
        for (std::size_t line = 0; line < geometry_.lines; ++line) {
            for (int s = 0; s < notes_.strings; ++s) {
                const double y = std::round(top(line) + parts.chords + (s + 0.5) * gap) + 0.5;
                painter.drawLine(QPointF(0.0, y), QPointF(width(), y));
            }
        }
    }
    for (const double when : notes_.bars) {
        const LyricRowGeometry::Spot at = geometry_.at(content_, when);
        const auto onNote = std::ranges::find_if(
            content_.starts, [&](double start) { return std::abs(start - when) < 1e-9; });
        const double x =
            std::round(at.x - (onNote != content_.starts.end() ? size * 0.28 : 0.0)) + 0.5;
        if (x > 1.0) {
            const double from = top(at.line) + parts.chords + (tab ? gap / 2.0 : 0.0);
            painter.drawLine(QPointF(x, from), QPointF(x, from + parts.music - (tab ? gap : 0.0)));
        }
    }

    // The note each syllable is heard on: it goes on over the notes slurred to
    // its own and up to the next syllable.
    std::vector<char> sung(count);
    std::size_t last = 0;
    if (!words_.borrowed) {
        for (const std::size_t note : notes) {
            if (note < count) {
                sung[note] = 1;
                last = std::max(last, note);
            }
        }
    }
    for (std::size_t i = 1; i < count; ++i) {
        if (sung[i] == 0 && sung[i - 1] != 0 && (notes_.notes[i].slurred || i < last)) {
            sung[i] = 1;
        }
    }
    const int lit = lit_ && sheet_ && sheet_->sounding() ? sheet_->playedNote() : -1;
    const int aimed = drag_ && drag_->moved ? drag_->note : -1;
    const double tall = size * kNoteHeight;
    for (std::size_t i = 0; i < count; ++i) {
        const LyricRowGeometry::Column& column = geometry_.columns[i];
        const LyricRowMusic::Note& note = notes_.notes[i];
        const bool on = static_cast<int>(i) == lit;
        const bool aim = static_cast<int>(i) == aimed;
        const bool joins = i + 1 < count && notes_.notes[i + 1].slurred &&
                           geometry_.columns[i + 1].line == column.line && note.part > 0.999;
        if (tab) {
            painter.setFont(smallFont(true));
            const QFontMetricsF metrics(painter.font());
            for (const auto& [string, fret] : note.frets) {
                const QString text = QString::number(fret);
                const double y = top(column.line) + parts.chords + (string + 0.5) * gap;
                const QRectF box(column.x, y - gap * 0.55,
                                 metrics.horizontalAdvance(text) + size * 0.2, gap * 1.1);
                painter.setPen(aim ? QPen(accent_, 2.0) : QPen(Qt::NoPen));
                painter.setBrush(on ? accent_ : surface_);
                painter.drawRoundedRect(box, 3.0, 3.0);
                painter.setPen(on ? accentText_ : sung[i] != 0 ? ink_ : inkSoft_);
                painter.drawText(box, Qt::AlignCenter, text);
            }
            continue;
        }
        const double y = noteTop(i);
        if (note.slurred && i > 0 && geometry_.columns[i - 1].line == column.line) {
            const double before = noteTop(i - 1);
            painter.setPen(QPen(inkSoft_, 2.0));
            painter.drawLine(QPointF(column.x, std::min(before, y) + tall / 2.0),
                             QPointF(column.x, std::max(before, y) + tall / 2.0));
        }
        const double wide =
            std::max(size * 0.3, column.width * note.part - (joins ? 0.0 : size * 0.16));
        QRectF bar(column.x, y, wide, tall);
        if (sung[i] != 0 || on) {
            QColor fill = inkSoft_;
            fill.setAlphaF(on ? 1.0F : 0.55F);
            painter.setPen(Qt::NoPen);
            painter.setBrush(on ? accent_ : fill);
        } else {
            bar.adjust(0.75, 0.75, -0.75, -0.75);
            painter.setPen(QPen(inkSoft_, 1.25));
            painter.setBrush(Qt::NoBrush);
        }
        painter.drawRoundedRect(bar, size * 0.13, size * 0.13);
        if (aim) {
            painter.setPen(QPen(accent_, 2.0));
            painter.setBrush(Qt::NoBrush);
            painter.drawRoundedRect(bar.adjusted(-2.0, -2.0, 2.0, 2.0), size * 0.18, size * 0.18);
        }
    }
}

void LyricRowItem::drawWords(QPainter& painter, const std::vector<std::size_t>& notes,
                             const std::vector<LyricRowGeometry::Spot>& spots) const {
    const double size = wordFont().pixelSize() * geometry_.scale;
    const Heights parts = heights();
    const std::size_t count = notes_.notes.size();
    const auto baseline = [&](std::size_t line) {
        return static_cast<double>(line) * parts.step + parts.chords + parts.music +
               wordFont().pixelSize() * kBaseline;
    };
    QFont font = wordFont();
    font.setPixelSize(std::max(1, static_cast<int>(std::lround(size))));
    const QFontMetricsF full(wordFont());

    // The text selected, under it.
    const int from = std::min(selectionStart_, selectionEnd_);
    const int to = std::max(selectionStart_, selectionEnd_);
    if (to > from && !words_.borrowed) {
        for (std::size_t k = 0; k < words_.parts.size(); ++k) {
            const LyricRowWords::Part& part = words_.parts[k];
            const int first = std::max(from, part.begin);
            const int end = std::min(to, part.end);
            if (end > first) {
                const auto wide = [&](int begin, int stop) {
                    return full.horizontalAdvance(words_.text.mid(begin, stop - begin)) *
                           geometry_.scale;
                };
                painter.fillRect(QRectF(spots[k].x + wide(part.begin, first),
                                        baseline(spots[k].line) - size * 0.95, wide(first, end),
                                        size * 1.25),
                                 selection_);
            }
        }
    }

    painter.setFont(font);
    const int played = lit_ && sheet_ ? sheet_->playedNote() : -1;
    const std::size_t dragged = drag_ && drag_->moved ? *drag_->syllable : words_.parts.size();
    QColor faint = inkSoft_;
    faint.setAlphaF(0.55F);
    for (std::size_t k = 0; k < words_.parts.size(); ++k) {
        const LyricRowWords::Part& part = words_.parts[k];
        const LyricRowGeometry::Spot& spot = spots[k];
        const bool over = notes[k] >= count;
        const bool sung = played >= 0 && notes[k] <= static_cast<std::size_t>(played);
        painter.setPen(k == dragged      ? accent_
                       : over            ? warning_
                       : words_.borrowed ? faint
                       : sung            ? accent_
                                         : ink_);
        const double y = baseline(spot.line);
        const double x = k == dragged ? drag_->x : spot.x;
        painter.drawText(QPointF(x, k == dragged ? y + drag_->y * 0.4 : y),
                         words_.text.mid(part.begin, part.end - part.begin));
        if (k == dragged) {
            continue;
        }
        // What joins it to the next one: a tie on the same note, a hyphen
        // inside a word, or a line over the notes it is held on.
        const double end = spot.x + spot.width;
        const bool more = k + 1 < words_.parts.size();
        painter.setPen(QPen(faint, 1.6));
        if (more && notes[k + 1] == notes[k]) {
            if (words_.parts[k + 1].wordStart) {
                QPainterPath tie(QPointF(end - size * 0.24, y + size * 0.14));
                tie.quadTo(QPointF(end + size * 0.12, y + size * 0.36),
                           QPointF(end + size * 0.48, y + size * 0.14));
                painter.setBrush(Qt::NoBrush);
                painter.drawPath(tie);
            }
            continue;
        }
        const double middle = y - size * 0.28;
        if (!part.wordEnd) {
            const bool near = more && spots[k + 1].line == spot.line;
            const double room = near ? spots[k + 1].x - end : size;
            if (room > size * 0.28) {
                const double wide = std::min(size * 0.32, room - size * 0.16);
                const double left = near ? end + (room - wide) / 2.0 : end + size * 0.14;
                painter.drawLine(QPointF(left, middle), QPointF(left + wide, middle));
            }
        } else if (music_ != Chords && !words_.borrowed && notes[k] < count) {
            std::size_t held = notes[k];
            const std::size_t stop = more ? std::min(notes[k + 1], count) : count;
            while (held + 1 < stop && (notes_.notes[held + 1].slurred || more)) {
                ++held;
            }
            if (held > notes[k]) {
                const LyricRowGeometry::Column& column = geometry_.columns[held];
                const double until = column.line == spot.line
                                         ? column.x + column.width * notes_.notes[held].part
                                         : end + size;
                if (until - size * 0.2 > end + size * 0.2) {
                    painter.drawLine(QPointF(end + size * 0.2, y), QPointF(until - size * 0.2, y));
                }
            }
        }
    }
}

} // namespace ghostnote::app
