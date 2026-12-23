// SPDX-License-Identifier: AGPL-3.0-or-later
#include "song_profile.hpp"

#include <ghostnote/audio/sequence.hpp>

#include <QPainter>
#include <QPainterPath>

#include <algorithm>
#include <cmath>

namespace ghostnote::app {

SongProfile::SongProfile(QQuickItem* parent) : QQuickPaintedItem(parent) {
    connect(this, &SongProfile::appearanceChanged, this, [this] { update(); });
}

QList<double> SongProfile::sample(ScoreDocument* document, int bins) const {
    const auto sequence = document ? document->sequence() : nullptr;
    if (!sequence || sequence->duration() <= 0 || bins < 1) {
        return {};
    }
    bins = std::min(bins, 8192);
    // Difference array of velocity squared. A long sustain costs two
    // writes just like a short attack, regardless of the window width.
    QList<double> levels(bins + 1, 0.);
    const double scale = bins / sequence->duration();
    for (const auto& note : sequence->notes()) {
        const auto first = std::clamp(static_cast<int>(note.start * scale), 0, bins - 1);
        const auto last =
            std::clamp(static_cast<int>(std::ceil(note.end * scale)), first + 1, bins);
        const double power = static_cast<double>(note.velocity) * note.velocity;
        levels[first] += power;
        levels[last] -= power;
    }
    levels.removeLast();
    double total = 0, peak = 127.;
    for (auto& level : levels) {
        total += level;
        level = std::sqrt(std::max(0., total));
        peak = std::max(peak, level);
    }
    for (auto& level : levels) {
        level /= peak;
    }
    return levels;
}

void SongProfile::paint(QPainter* painter) {
    if (width() <= 0 || height() <= 0) {
        return;
    }
    const auto mid = height() / 2;
    painter->setPen(QPen(ink_, 1.5));
    if (levels_.isEmpty() || mode_ > 1) {
        painter->drawLine(QPointF(0, mid), QPointF(width(), mid));
        return;
    }
    const auto step = width() / static_cast<double>(levels_.size());
    if (mode_ == 0) {
        // Bars of whole device pixels at a whole pitch, each taking the level
        // under its middle: all are as thick and as far apart at any width.
        const double scale = painter->deviceTransform().m11();
        const int across = static_cast<int>(width() * scale);
        const int pitch = std::max(2, static_cast<int>(std::lround(step * scale)));
        const int bar = (pitch + 1) / 2;
        for (int at = 0; at + bar <= across; at += pitch) {
            const double middle = (at + (bar / 2.0)) / scale;
            const auto index = std::min(static_cast<qsizetype>(middle / step), levels_.size() - 1);
            const auto half = std::max(1., levels_[index] * mid);
            painter->fillRect(QRectF(at / scale, mid - half, bar / scale, 2 * half), ink_);
        }
        return;
    }
    QPainterPath path;
    path.moveTo(0, height());
    double x = step / 2;
    for (const auto level : levels_) {
        path.lineTo(x, height() - std::max(1., level * height()));
        x += step;
    }
    path.lineTo(width(), height());
    painter->setRenderHint(QPainter::Antialiasing);
    painter->fillPath(path, ink_);
}

} // namespace ghostnote::app
