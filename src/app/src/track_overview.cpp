// SPDX-License-Identifier: AGPL-3.0-or-later
#include "track_overview.hpp"

#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/song.hpp>

#include <QPainter>
#include <QQuickWindow>
#include <QSGNode>
#include <QSGRectangleNode>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <ranges>

namespace ghostnote::app {

TrackOverview::TrackOverview(QQuickItem* parent) : QQuickPaintedItem(parent) {
    connect(this, &TrackOverview::displayChanged, this, [this] { update(); });
}

void TrackOverview::setAxis(TimeAxis* axis) {
    if (axis == axis_) {
        return;
    }
    if (axis_) {
        disconnect(axis_, nullptr, this, nullptr);
    }
    axis_ = axis;
    if (axis_) {
        connect(axis_, &TimeAxis::timeChanged, this, &TrackOverview::refresh);
        connect(axis_, &TimeAxis::viewChanged, this, [this] { update(); });
    }
    refresh();
    emit axisChanged();
}

void TrackOverview::refresh() {
    update();
    if (!axis_ || !axis_->song() || !axis_->sequence()) {
        return;
    }
    const auto& song = *axis_->song();
    const bool reindex =
        indexed_.lock() != axis_->sequence() || ranges_.size() != song.trackCount();
    if (reindex) {
        ranges_.assign(song.trackCount(), Range{});
    }
    // A mix or colour edit can keep the same sequence. Resolve solos once
    // per change without rescanning the notes or doing work on each paint.
    const bool anySolo =
        std::ranges::any_of(std::views::iota(std::size_t{}, song.trackCount()),
                            [&song](std::size_t t) { return song.track(t).mix().solo; });
    for (std::size_t t = 0; t < ranges_.size(); ++t) {
        ranges_[t].audible = song.track(t).mix().audible(anySolo);
    }
    if (!reindex) {
        return;
    }
    indexed_ = axis_->sequence();
    longest_ = 0;
    for (const auto& note : axis_->sequence()->notes()) {
        if (note.track < ranges_.size()) {
            Range& range = ranges_[note.track];
            range.low = std::min(range.low, note.key);
            range.high = std::max(range.high, note.key);
            longest_ = std::max(longest_, note.end - note.start);
        }
    }
}

void TrackOverview::paint(QPainter* painter) {
    ++paints_;
    if (!axis_ || rowHeight_ < 12 || height() <= 0) {
        return;
    }
    const auto time = axis_->played(width());
    if (!time || !time->shows()) {
        return;
    }
    for (Range& range : ranges_) {
        range.shadedTo = 0;
    }
    const auto measures = time->sequence().measures();
    const auto& notes = time->sequence().notes();
    auto it =
        std::ranges::lower_bound(notes, time->from() - longest_, {}, &audio::PlayedNote::start);
    const double end = time->to();
    const double from = time->from();
    const double thickness = std::clamp(rowHeight_ / 14, 2.5, 4.0);
    for (; it != notes.end() && it->start < end; ++it) {
        const auto track = it->track;
        const double y = track * rowHeight_ - scroll_;
        if (it->end <= from || y >= height() || y + rowHeight_ <= 0 || track >= ranges_.size() ||
            static_cast<qsizetype>(track) >= hues_.size()) {
            continue;
        }
        Range& range = ranges_[track];
        const double pitch =
            0.5 + (0.5 * (range.low + range.high) - it->key) / std::max(12, range.high - range.low);
        const double x = std::max(0.0, time->x(it->start));
        const double right = std::min(width(), time->x(it->end));
        QColor hue = hues_.at(track);
        if (!range.audible) {
            hue.setAlphaF(0.42f);
        }
        const double top = y + 6;
        const double room = rowHeight_ - 12;
        // Notes arrive in attack order. Tint each sounding measure once,
        // including the part of a held note that crosses its bar line.
        if (it->pass < measures.size()) {
            const auto& measure = measures[it->pass];
            const double left = std::max(range.shadedTo, time->x(measure.start));
            const double limit = std::max(right, std::min(width(), time->x(measure.end)));
            if (limit > left) {
                QColor wash = hue;
                wash.setAlphaF(hue.alphaF() *
                               (static_cast<int>(track) == currentTrack_ ? 0.16f : 0.09f));
                painter->fillRect(QRectF(left, top, limit - left, room), wash);
                range.shadedTo = limit;
            }
        }
        painter->fillRect(QRectF(x, std::round(top + pitch * (room - thickness)),
                                 std::max(1.0, right - x - 1), thickness),
                          hue);
    }
}

TrackWashes::TrackWashes(QQuickItem* parent) : QQuickItem(parent) {
    setFlag(ItemHasContents, true);
    connect(this, &TrackWashes::displayChanged, this, &QQuickItem::update);
    connect(this, &QQuickItem::widthChanged, this, &QQuickItem::update);
    connect(this, &QQuickItem::heightChanged, this, &QQuickItem::update);
}

void TrackWashes::setAxis(TimeAxis* axis) {
    if (axis == axis_) {
        return;
    }
    if (axis_) {
        disconnect(axis_, nullptr, this, nullptr);
    }
    axis_ = axis;
    if (axis_) {
        connect(axis_, &TimeAxis::timeChanged, this, &QQuickItem::update);
        connect(axis_, &TimeAxis::viewChanged, this, &QQuickItem::update);
    }
    update();
    emit axisChanged();
}

std::vector<TrackWashes::Wash> TrackWashes::washes() const {
    std::vector<Wash> found;
    const auto time = axis_ ? axis_->played(width()) : std::nullopt;
    if (!time || !time->shows()) {
        return found;
    }
    const auto add = [&](int from, int to, const QColor& colour) {
        const std::size_t first = found.size();
        for (const audio::PlayedMeasure& pass : time->measuresInView()) {
            const auto measure = static_cast<int>(pass.measure);
            if (measure < from || measure > to) {
                continue;
            }
            const double left = std::max(0.0, time->x(pass.start));
            const double right = std::min(width(), time->x(pass.end));
            if (found.size() > first && left <= found.back().area.right() + 1e-6) {
                found.back().area.setRight(right);
            } else {
                found.push_back(
                    {.area = QRectF(left, 0, right - left, height()), .colour = colour});
            }
        }
    };
    if (currentMeasure_ >= 0) {
        add(currentMeasure_, currentMeasure_, highlight_);
    }
    if (selectedFrom_ >= 0) {
        add(selectedFrom_, selectedTo_, rangeTint_);
    }
    return found;
}

QSGNode* TrackWashes::updatePaintNode(QSGNode* old, UpdatePaintNodeData* /*data*/) {
    QSGNode* root = old != nullptr ? old : new QSGNode;
    // A handful at most, so they are made again rather than matched.
    while (QSGNode* child = root->firstChild()) {
        root->removeChildNode(child);
        delete child;
    }
    for (const Wash& wash : washes()) {
        QSGRectangleNode* node = window()->createRectangleNode();
        node->setRect(wash.area);
        node->setColor(wash.colour);
        root->appendChildNode(node);
    }
    return root;
}

} // namespace ghostnote::app
