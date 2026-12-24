// SPDX-License-Identifier: AGPL-3.0-or-later
#include "song_map_item.hpp"

#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/song.hpp>

#include "score_document.hpp"
#include <QFontMetricsF>
#include <QPainter>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace ghostnote::app {

SongMapView::SongMapView(QQuickItem* parent) : QQuickPaintedItem(parent) {
    connect(this, &SongMapView::looksChanged, this, &SongMapView::redraw);
}

void SongMapView::redraw() {
    if (isVisible()) {
        update();
    }
}

void SongMapView::itemChange(ItemChange change, const ItemChangeData& value) {
    QQuickPaintedItem::itemChange(change, value);
    if (change == ItemVisibleHasChanged) {
        redraw(); // what changed while it was hidden is not painted yet
    }
}

void SongMapView::setAxis(TimeAxis* axis) {
    if (axis == axis_) {
        return;
    }
    if (axis_ != nullptr) {
        disconnect(axis_, nullptr, this, nullptr);
    }
    axis_ = axis;
    if (axis_ != nullptr) {
        connect(axis_, &TimeAxis::timeChanged, this, &SongMapView::redraw);
    }
    redraw();
    emit axisChanged();
}

void SongMapView::setDocument(ScoreDocument* document) {
    if (document == document_) {
        return;
    }
    if (document_ != nullptr) {
        disconnect(document_, nullptr, this, nullptr);
    }
    document_ = document;
    if (document_ != nullptr) {
        connect(document_, &ScoreDocument::selectionChanged, this, &SongMapView::redraw);
        connect(document_, &ScoreDocument::caretChanged, this, [this] {
            if (staff_ != std::pair(document_->caretTrack(), document_->caret().staff)) {
                redraw();
            }
        });
    }
    redraw();
    emit documentChanged();
}

void SongMapView::paint(QPainter* painter) {
    if (axis_ == nullptr || document_ == nullptr || !axis_->sequence() || !axis_->song()) {
        return;
    }
    const audio::Sequence& sequence = *axis_->sequence();
    const core::Song& song = *axis_->song();
    const auto& measures = sequence.measures();
    if (measures.empty() || !(measures.back().end > 0.0)) {
        return;
    }
    staff_ = {document_->caretTrack(), document_->caret().staff};
    const double scale = width() / measures.back().end;
    const double top = slim_ ? 4.0 : 17.0;
    const double room = std::max(2.0, height() - top - 5.0);

    if (!slim_) {
        QFont font = font_;
        font.setPixelSize(11);
        font.setWeight(QFont::DemiBold);
        const QFontMetricsF metrics(font);
        painter->setFont(font);
        double free = 0.0; // where the last number or name ends
        std::size_t before = song.measureCount();
        for (const audio::PlayedMeasure& played : measures) {
            const double x = std::floor(played.start * scale) + 0.5;
            const QString number = QString::number(played.measure + 1);
            if (x + 4.0 >= free) {
                painter->setPen(QPen(line_, 1.0));
                painter->drawLine(QPointF(x, 3.0), QPointF(x, height() - 3.0));
                painter->setPen(inkSoft_);
                painter->drawText(QPointF(x + 5.0, 10.0 + metrics.capHeight() / 2.0), number);
                free = x + 9.0 + metrics.horizontalAdvance(number);
                const std::string* const section = played.measure < song.measureCount()
                                                       ? &song.measureHeader(played.measure).section
                                                       : nullptr;
                if (showSections_ && section != nullptr && !section->empty() &&
                    played.measure != before) {
                    const QString name = QString::fromStdString(*section);
                    painter->setPen(ink_);
                    painter->drawText(QPointF(free, 10.0 + metrics.capHeight() / 2.0), name);
                    free += metrics.horizontalAdvance(name) + 8.0;
                }
            }
            before = played.measure;
        }
    }

    const auto mine = [&](const audio::PlayedNote& note) {
        return static_cast<int>(note.track) == staff_.first && note.staff == staff_.second;
    };
    int low = 127;
    int high = 0;
    for (const audio::PlayedNote& note : sequence.notes()) {
        if (mine(note)) {
            low = std::min(low, static_cast<int>(note.key));
            high = std::max(high, static_cast<int>(note.key));
        }
    }
    const double step = high > low ? (room - 2.0) / (high - low) : 0.0;
    const double tall = slim_ ? 1.6 : 2.6;
    std::vector<core::RollNoteRef> chosen = document_->rollSelection();
    std::ranges::sort(chosen);
    painter->setPen(Qt::NoPen);
    for (const audio::PlayedNote& note : sequence.notes()) {
        if (!mine(note)) {
            continue;
        }
        const bool selected =
            !chosen.empty() && std::ranges::binary_search(chosen, core::RollNoteRef{
                                                                      .track = note.track,
                                                                      .staff = note.staff,
                                                                      .measure = note.measure,
                                                                      .voice = note.voice,
                                                                      .beat = note.beat,
                                                                      .note = note.note,
                                                                  });
        QColor colour = selected ? ink_
                        : !slim_ && note.string > 0 && note.string <= stringHues_.size()
                            ? stringHues_.at(note.string - 1).value<QColor>()
                            : inkSoft_;
        colour.setAlphaF(selected ? 1.0F : slim_ ? 0.6F : 0.85F);
        painter->fillRect(QRectF(note.start * scale, top + (high - note.key) * step,
                                 std::max(1.5, (note.end - note.start) * scale - 0.5), tall),
                          colour);
    }
}

} // namespace ghostnote::app
