// SPDX-License-Identifier: AGPL-3.0-or-later
#include "track_card_items.hpp"

#include "eq_geometry.hpp"
#include "geometry_node.hpp"
#include "meter_bars.hpp"
#include <QQuickWindow>
#include <QSGGeometry>
#include <QSGGeometryNode>
#include <QSGNode>

#include <algorithm>
#include <cstddef>
#include <span>
#include <vector>

namespace ghostnote::app {

namespace {

QSGGeometryNode* child(QSGNode* root, int at) {
    return static_cast<QSGGeometryNode*>(root->childAtIndex(at));
}

} // namespace

TrackCurveItem::TrackCurveItem(QQuickItem* parent) : QQuickItem(parent) {
    setFlag(ItemHasContents, true);
}

void TrackCurveItem::setCard(TrackCard* card) {
    if (card_ == card) {
        return;
    }
    QObject::disconnect(connection_);
    card_ = card;
    if (card_) {
        connection_ = connect(card_, &TrackCard::curveChanged, this, &QQuickItem::update);
    }
    update();
    emit cardChanged();
}

void TrackCurveItem::setGrid(const QColor& colour) {
    if (grid_ != colour) {
        grid_ = colour;
        update();
        emit coloursChanged();
    }
}

void TrackCurveItem::setCurve(const QColor& colour) {
    if (curve_ != colour) {
        curve_ = colour;
        update();
        emit coloursChanged();
    }
}

void TrackCurveItem::setArea(const QColor& colour) {
    if (area_ != colour) {
        area_ = colour;
        update();
        emit coloursChanged();
    }
}

void TrackCurveItem::geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) {
    QQuickItem::geometryChange(newGeometry, oldGeometry);
    if (newGeometry.size() != oldGeometry.size()) {
        update();
    }
}

QSGNode* TrackCurveItem::updatePaintNode(QSGNode* old, UpdatePaintNodeData* /*data*/) {
    QSGNode* root = old;
    if (root == nullptr) {
        root = new QSGNode;
        // Back to front: the 0 dB line, the area, the curve.
        root->appendChildNode(newGeometryNode(QSGGeometry::DrawTriangleStrip));
        root->appendChildNode(newGeometryNode(QSGGeometry::DrawTriangleStrip));
        root->appendChildNode(newGeometryNode(QSGGeometry::DrawTriangleStrip));
    }
    ++paints_;
    const bool shows = card_ && !card_->curve().empty() && width() > 0.0 && height() > 0.0;
    const EqAxes axes{.width = width(), .height = height(), .range = card_ ? card_->range() : 12.0};
    const qreal ratio = window() != nullptr ? window()->effectiveDevicePixelRatio() : 1.0;
    thread_local std::vector<ArcVertex> vertices;
    const auto paint = [&](int at, const QColor& colour, auto&& build) {
        vertices.clear();
        build();
        fillGeometryNode(child(root, at), vertices, colour);
    };
    paint(0, grid_, [&] {
        if (shows) {
            // A flat curve at 0 dB, one device pixel thick.
            static const std::vector<float> flat(TrackCard::kPoints, 0.0f);
            appendEqCurve(vertices, std::span<const float>(flat).first(card_->curve().size()),
                          card_->frequencies(), axes, 0.5 / ratio);
        }
    });
    paint(1, area_, [&] {
        if (shows) {
            appendEqArea(vertices, card_->curve(), card_->frequencies(), axes);
        }
    });
    paint(2, curve_, [&] {
        if (shows) {
            appendEqCurve(vertices, card_->curve(), card_->frequencies(), axes, 1.5);
        }
    });
    return root;
}

// ---- The gain a chain takes off -----------------------------------------------

ChainReductionItem::ChainReductionItem(QQuickItem* parent) : MeterItem(parent) {}

void ChainReductionItem::take(const MeterLevels* levels, bool numbers) {
    float total = 0.0f;
    int deepest = 0;
    float deepestTaken = 0.0f;
    float leadTaken = 0.0f;
    const bool reads = levels != nullptr && levels->live;
    if (reads) {
        const std::size_t count =
            std::min<std::size_t>(levels->reading.effects, audio::kMeteredEffects);
        for (std::size_t i = 0; i < count; ++i) {
            const float taken = levels->reading.gainReduction[i];
            if (!(taken > 0.0f)) {
                continue;
            }
            total += taken;
            if (taken > deepestTaken) {
                deepestTaken = taken;
                deepest = static_cast<int>(levels->ids[i]);
            }
            if (static_cast<int>(levels->ids[i]) == lead_) {
                leadTaken = taken;
            }
        }
    }
    const auto eased = static_cast<float>(MeterBars::kFall * kTickSeconds);
    const float before = shown_;
    shown_ = std::max(total, std::max(0.0f, shown_ - eased));
    const int leadBefore = lead_;
    if (deepest != 0 && (lead_ == 0 || deepestTaken > leadTaken + kLeadMargin)) {
        lead_ = deepest;
    }
    setLive(reads);
    if (numbers || lead_ != leadBefore || (before > 0.0f) != (shown_ > 0.0f)) {
        emit numbersChanged();
    }
}

MeterShapes ChainReductionItem::shapes(double ratio) const {
    return MeterBars::reduction(std::span<const float>(&shown_, 1), width(), height(), ratio);
}

} // namespace ghostnote::app
