// SPDX-License-Identifier: AGPL-3.0-or-later
#include "track_overview.hpp"

#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/song.hpp>

#include "mix_lane.hpp"
#include <QPainter>
#include <QPen>
#include <QQuickWindow>
#include <QSGNode>
#include <QSGRectangleNode>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <ranges>

namespace ghostnote::app {

TrackOverview::TrackOverview(QQuickItem* parent) : PaintedItem(parent) {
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
        connect(axis_, &TimeAxis::viewChanged, this, [this] {
            if (!map_) { // which is of the whole song
                update();
            }
        });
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
    const audio::Sequence& sequence = *axis_->sequence();
    const bool reindex = indexed_.lock() != axis_->sequence() || rows_.size() != song.trackCount();
    if (reindex) {
        rows_.assign(song.trackCount(), Row{});
    }
    // A mix or colour edit can keep the same sequence. Resolve solos once
    // per change without rescanning the notes or doing work on each paint.
    const bool anySolo =
        std::ranges::any_of(std::views::iota(std::size_t{}, song.trackCount()),
                            [&song](std::size_t t) { return song.track(t).mix().solo; });
    for (std::size_t t = 0; t < rows_.size(); ++t) {
        rows_[t].audible = song.track(t).mix().audible(anySolo);
        rows_[t].levels = std::ranges::contains(
            song.track(t).mixChanges(), core::MixParameter::Volume, &core::MixChange::parameter);
    }
    if (!reindex) {
        return;
    }
    indexed_ = axis_->sequence();
    longest_ = 0;
    const auto& measures = sequence.measures();
    const auto opensSection = [&](std::size_t pass) {
        const std::size_t written = measures[pass].measure;
        return written < song.measureCount() && !song.measureHeader(written).section.empty();
    };
    for (const auto& note : sequence.notes()) {
        if (note.track >= rows_.size()) {
            continue;
        }
        Row& row = rows_[note.track];
        row.low = std::min(row.low, note.key);
        row.high = std::max(row.high, note.key);
        longest_ = std::max(longest_, note.end - note.start);
        // A hand lets go a little late (ADR-0513), which is not to hold into the next measure.
        const double late = song.track(note.track).humanTouch() ? 0.05 : 1e-6;
        // The measures it sounds in, those it is held into included.
        for (std::size_t pass = std::max<std::size_t>(note.pass, row.reached);
             pass < measures.size() &&
             (pass == note.pass || measures[pass].start < note.end - late);
             ++pass) {
            if (row.clips.empty() || pass != row.reached || opensSection(pass)) {
                row.clips.push_back({.start = measures[pass].start, .end = 0});
            }
            row.clips.back().end = measures[pass].end;
            row.reached = pass + 1;
        }
    }
}

std::vector<TrackOverview::Clip> TrackOverview::clips(std::size_t track) const {
    return track < rows_.size() ? rows_[track].clips : std::vector<Clip>{};
}

namespace {

QColor mixed(const QColor& from, const QColor& to, float share) {
    return QColor::fromRgbF(std::lerp(from.redF(), to.redF(), share),
                            std::lerp(from.greenF(), to.greenF(), share),
                            std::lerp(from.blueF(), to.blueF(), share));
}

QColor faded(QColor colour, double alpha) {
    colour.setAlphaF(static_cast<float>(alpha));
    return colour;
}

} // namespace

void TrackOverview::paintMap(QPainter& painter) const {
    const auto& measures = axis_->sequence()->measures();
    if (measures.empty() || rows_.empty() || !(measures.back().end > 0)) {
        return;
    }
    const double scale = width() / measures.back().end;
    const double tall = (height() - 4) / static_cast<double>(rows_.size());
    for (std::size_t t = 0; t < rows_.size() && static_cast<qsizetype>(t) < hues_.size(); ++t) {
        const QColor hue = faded(hues_.at(static_cast<qsizetype>(t)), 0.75);
        for (const Clip& clip : rows_[t].clips) {
            painter.fillRect(QRectF(clip.start * scale, 2 + static_cast<double>(t) * tall,
                                    std::max(1.0, (clip.end - clip.start) * scale - 1),
                                    std::max(1.0, tall - 0.4)),
                             hue);
        }
    }
}

void TrackOverview::paint(QPainter* painter) {
    ++paints_;
    if (!axis_ || !axis_->sequence() || height() <= 0) {
        return;
    }
    if (map_) {
        paintMap(*painter);
        return;
    }
    const auto time = axis_->played(width());
    if (rowHeight_ < 12 || !time || !time->shows()) {
        return;
    }
    const double pad = rowHeight_ < 36 ? 2 : 3;
    const auto topOf = [&](std::size_t track) {
        return static_cast<double>(track) * rowHeight_ - scroll_;
    };
    const auto first = static_cast<std::size_t>(std::max(0.0, std::floor(scroll_ / rowHeight_)));
    const std::size_t end = std::min(
        {rows_.size(), static_cast<std::size_t>(hues_.size()),
         static_cast<std::size_t>(std::max(0.0, std::ceil((scroll_ + height()) / rowHeight_)))});

    // Where each track plays.
    painter->setRenderHint(QPainter::Antialiasing);
    painter->setPen(Qt::NoPen);
    for (std::size_t t = first; t < end; ++t) {
        const Row& row = rows_[t];
        painter->setBrush(faded(row.audible ? hues_.at(static_cast<qsizetype>(t)) : quiet_,
                                !row.audible                           ? 0.1
                                : static_cast<int>(t) == currentTrack_ ? 0.34
                                                                       : 0.2));
        for (auto clip = std::ranges::lower_bound(row.clips, time->from(), {}, &Clip::end);
             clip != row.clips.end() && clip->start < time->to(); ++clip) {
            // Past the edges by its corners, so that one cut off looks cut off.
            const double left = std::max(-8.0, time->x(clip->start) + 1);
            const double right = std::min(width() + 8, time->x(clip->end) - 1);
            painter->drawRoundedRect(
                QRectF(left, topOf(t) + pad, std::max(2.0, right - left), rowHeight_ - pad * 2 - 1),
                4, 4);
        }
    }

    // The notes: higher the higher they sound, fainter the softer.
    painter->setRenderHint(QPainter::Antialiasing, false);
    const bool dark = ink_.lightnessF() > 0.5F;
    std::vector<QColor> inks(end);
    for (std::size_t t = first; t < end; ++t) {
        const QColor hue = hues_.at(static_cast<qsizetype>(t));
        inks[t] = !rows_[t].audible ? quiet_
                  : dark
                      ? mixed(hue, Qt::white, static_cast<int>(t) == currentTrack_ ? 0.35F : 0.18F)
                      : mixed(hue, Qt::black, 0.12F);
    }
    const auto& notes = time->sequence().notes();
    const double room = rowHeight_ - pad * 2 - 9;
    for (auto it = std::ranges::lower_bound(notes, time->from() - longest_, {},
                                            &audio::PlayedNote::start);
         it != notes.end() && it->start < time->to(); ++it) {
        const std::size_t track = it->track;
        if (it->end <= time->from() || track < first || track >= end) {
            continue;
        }
        const Row& row = rows_[track];
        const double tall = std::clamp(room / (row.high - row.low + 1), 1.6, 4.0);
        const double x = std::max(0.0, time->x(it->start));
        const double right = std::min(width(), time->x(it->end));
        const double y = topOf(track) + pad + 4 +
                         (static_cast<double>(row.high - it->key) /
                          std::max(1, row.high - row.low) * (room - tall));
        painter->fillRect(QRectF(x, y, std::max(1.2, right - x - 1), tall),
                          faded(inks[track], (row.audible ? 1.0 : 0.5) *
                                                 std::clamp(it->velocity / 100.0, 0.45, 1.0)));
    }

    if (!volumes_ || rowHeight_ < 36) {
        return;
    }
    painter->setRenderHint(QPainter::Antialiasing);
    const QColor line = faded(ink_, 0.85);
    for (std::size_t t = first; t < end; ++t) {
        if (!rows_[t].levels) {
            continue;
        }
        const MixLaneGeometry volume =
            mixLaneGeometry(*time, t, core::MixParameter::Volume, rowHeight_);
        painter->save();
        painter->translate(0, topOf(t));
        painter->setPen(QPen(line, 1.3));
        painter->drawPolyline(volume.line.data(), static_cast<int>(volume.line.size()));
        painter->setPen(Qt::NoPen);
        painter->setBrush(line);
        for (const MixLanePoint& point : volume.points) {
            painter->drawEllipse(point.pos, 2.4, 2.4);
        }
        painter->restore();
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
