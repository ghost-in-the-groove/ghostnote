// SPDX-License-Identifier: AGPL-3.0-or-later
#include "track_overview.hpp"

#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/song.hpp>

#include <QPainter>

#include <algorithm>
#include <cmath>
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
    // Only the visible passes, including repeated measures. The playhead
    // remains a separate item, so it never invalidates the note drawing.
    if (currentMeasure_ >= 0) {
        for (const auto& pass : time->measuresInView()) {
            if (pass.measure == static_cast<std::size_t>(currentMeasure_)) {
                const double x = std::max(0.0, time->x(pass.start));
                painter->fillRect(QRectF(x, 0, std::min(width(), time->x(pass.end)) - x, height()),
                                  highlight_);
            }
        }
    }
    const auto measures = time->sequence().measures();
    if (selectedFrom_ >= 0 && selectedTo_ >= selectedFrom_) {
        auto first = std::lower_bound(measures.begin(), measures.end(), time->from(),
                                      [](const auto& m, double start) { return m.end < start; });
        for (; first != measures.end() && first->start < time->to(); ++first) {
            const auto m = static_cast<int>(first->measure);
            if (m >= selectedFrom_ && m <= selectedTo_) {
                const double x = time->x(first->start);
                painter->fillRect(QRectF(x, 0, time->x(first->end) - x, height()), rangeTint_);
            }
        }
    }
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

} // namespace ghostnote::app
