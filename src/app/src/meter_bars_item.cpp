// SPDX-License-Identifier: AGPL-3.0-or-later
#include "meter_bars_item.hpp"

#include <QQuickWindow>
#include <QSGGeometry>
#include <QSGGeometryNode>
#include <QSGVertexColorMaterial>
#include <QWindow>

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace ghostnote::app {

namespace {

// The words follow every this many ticks: five times a second.
constexpr int kNumberTicks = 6;

} // namespace

// ---- A display of a point --------------------------------------------------

MeterItem::MeterItem(QQuickItem* parent) : QQuickItem(parent) {
    setFlag(ItemHasContents, true);
}

MeterItem::~MeterItem() {
    // Before the hub hears of it: its last tick must not reach a display
    // half gone.
    disconnect(tickedConnection_);
    disconnect(windowConnection_);
    if (asked_ && hub_) {
        hub_->letGo(*asked_, askedSpectrum_);
    }
}

void MeterItem::setHub(MeterHub* hub) {
    if (hub != hub_) {
        if (asked_ && hub_) {
            hub_->letGo(*asked_, askedSpectrum_);
        }
        asked_.reset();
        disconnect(tickedConnection_);
        hub_ = hub;
        emit hubChanged();
        follow();
    }
}

void MeterItem::setPoint(const QString& point) {
    if (point != point_) {
        point_ = point;
        emit pointChanged();
        follow();
    }
}

void MeterItem::setSpectrum(bool spectrum) {
    if (spectrum != spectrum_) {
        spectrum_ = spectrum;
        emit spectrumChanged();
        follow();
    }
}

void MeterItem::setActive(bool active) {
    if (active != active_) {
        active_ = active;
        emit activeChanged();
        follow();
    }
}

void MeterItem::setTrack(const QColor& colour) {
    if (colour != track_) {
        track_ = colour;
        repaint();
        emit coloursChanged();
    }
}

void MeterItem::setColour(const QColor& colour) {
    if (colour != colour_) {
        colour_ = colour;
        repaint();
        emit coloursChanged();
    }
}

void MeterItem::setHot(const QColor& colour) {
    if (colour != hot_) {
        hot_ = colour;
        repaint();
        emit coloursChanged();
    }
}

void MeterItem::setLive(bool live) {
    if (live != live_) {
        live_ = live;
        emit numbersChanged();
    }
}

void MeterItem::itemChange(ItemChange change, const ItemChangeData& value) {
    QQuickItem::itemChange(change, value);
    if (change == ItemSceneChange || change == ItemVisibleHasChanged) {
        follow();
    }
}

void MeterItem::geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) {
    QQuickItem::geometryChange(newGeometry, oldGeometry);
    if (newGeometry.size() != oldGeometry.size()) {
        repaint();
    }
}

// A display that only asks or counts has nothing to draw, and Qt warns of an
// update() on such an item.
void MeterItem::repaint() {
    if (flags().testFlag(ItemHasContents)) {
        update();
    }
}

// It asks for its point while it shows, and only then hears the hub's ticks.
void MeterItem::follow() {
    // Its window's visibility is followed from here, not only when the item
    // moves to another: an item made with its parent in a window hears of it
    // before it is a MeterItem.
    QQuickWindow* shownIn = window();
    if (shownIn != watched_) {
        disconnect(windowConnection_);
        watched_ = shownIn;
        if (shownIn != nullptr) {
            windowConnection_ =
                connect(shownIn, &QWindow::visibilityChanged, this, &MeterItem::follow);
        }
    }
    const bool shown = active_ && isVisible() && shownIn != nullptr &&
                       shownIn->visibility() != QWindow::Minimized &&
                       shownIn->visibility() != QWindow::Hidden;
    const std::optional<audio::MeterPoint> wanted =
        shown && hub_ ? meterPointOf(point_) : std::nullopt;
    if (wanted == asked_ && (!wanted || spectrum_ == askedSpectrum_)) {
        return;
    }
    if (asked_ && hub_) {
        hub_->letGo(*asked_, askedSpectrum_);
    }
    disconnect(tickedConnection_);
    asked_ = wanted;
    askedSpectrum_ = asked_.has_value() && spectrum_;
    if (asked_) {
        hub_->ask(*asked_, askedSpectrum_);
        tickedConnection_ = connect(hub_, &MeterHub::ticked, this, &MeterItem::ticked);
    }
    ticks_ = 0;
    take(asked_ ? hub_->levels(*asked_) : nullptr, true);
    repaint();
    emit askingChanged();
}

void MeterItem::ticked() {
    if (!asked_ || !hub_) {
        return;
    }
    const bool numbers = ++ticks_ >= kNumberTicks;
    if (numbers) {
        ticks_ = 0;
    }
    take(hub_->levels(*asked_), numbers);
    repaint();
}

QColor MeterItem::colourOf(MeterInk ink) const {
    switch (ink) {
    case MeterInk::Track:
        return track_;
    case MeterInk::Hot:
        return hot_;
    case MeterInk::Level:
    case MeterInk::Loudness:
    case MeterInk::Hold:
    case MeterInk::Reduction:
        break;
    }
    return colour_;
}

QSGNode* MeterItem::updatePaintNode(QSGNode* old, UpdatePaintNodeData* /*data*/) {
    auto* node = static_cast<QSGGeometryNode*>(old);
    if (node == nullptr) {
        node = new QSGGeometryNode;
        // Its vertices are allocated once, for the most rectangles a meter
        // has, and written over in place: unused ones are empty triangles.
        auto* geometry = new QSGGeometry(QSGGeometry::defaultAttributes_ColoredPoint2D(),
                                         static_cast<int>(6 * MeterShapes::kMost));
        geometry->setDrawingMode(QSGGeometry::DrawTriangles);
        node->setGeometry(geometry);
        node->setMaterial(new QSGVertexColorMaterial);
        node->setFlags(QSGNode::OwnsGeometry | QSGNode::OwnsMaterial);
    }
    const qreal ratio = window() != nullptr ? window()->effectiveDevicePixelRatio() : 1.0;
    const MeterShapes painted = shapes(ratio);
    QSGGeometry::ColoredPoint2D* vertex = node->geometry()->vertexDataAsColoredPoint2D();
    // Premultiplied, as the material takes them.
    const auto channel = [](double value, double alpha) {
        return static_cast<unsigned char>(std::clamp((value * alpha * 255.0) + 0.5, 0.0, 255.0));
    };
    for (const MeterRect& rect : painted.shown()) {
        const QColor colour = colourOf(rect.ink);
        const double alpha = static_cast<double>(colour.alphaF());
        const unsigned char r = channel(static_cast<double>(colour.redF()), alpha);
        const unsigned char g = channel(static_cast<double>(colour.greenF()), alpha);
        const unsigned char b = channel(static_cast<double>(colour.blueF()), alpha);
        const unsigned char a = channel(1.0, alpha);
        (vertex++)->set(rect.left, rect.top, r, g, b, a);
        (vertex++)->set(rect.right, rect.top, r, g, b, a);
        (vertex++)->set(rect.left, rect.bottom, r, g, b, a);
        (vertex++)->set(rect.right, rect.top, r, g, b, a);
        (vertex++)->set(rect.right, rect.bottom, r, g, b, a);
        (vertex++)->set(rect.left, rect.bottom, r, g, b, a);
    }
    for (std::size_t rest = 6 * (MeterShapes::kMost - painted.count); rest > 0; --rest) {
        (vertex++)->set(0.0f, 0.0f, 0, 0, 0, 0);
    }
    node->markDirty(QSGNode::DirtyGeometry);
    return node;
}

// ---- A level ---------------------------------------------------------------

LevelMeterItem::LevelMeterItem(QQuickItem* parent) : MeterItem(parent) {}

void LevelMeterItem::setShowsCorrelation(bool shows) {
    if (shows != showsCorrelation_) {
        showsCorrelation_ = shows;
        update();
        emit shapeChanged();
    }
}

void LevelMeterItem::setLoudness(const QColor& colour) {
    if (colour != loudness_) {
        loudness_ = colour;
        update();
        emit coloursChanged();
    }
}

void LevelMeterItem::setHold(const QColor& colour) {
    if (colour != hold_) {
        hold_ = colour;
        update();
        emit coloursChanged();
    }
}

void LevelMeterItem::take(const MeterLevels* levels, bool numbers) {
    if (levels == nullptr || !levels->live) {
        values_ = LevelValues{};
        shortTerm_ = integrated_ = truePeakHeld_ = LevelValues::kNothing;
        correlation_ = 0.0;
        setLive(false);
        emit numbersChanged();
        return;
    }
    const audio::MeterReading& reading = levels->reading;
    values_.peak = MeterBars::fall(values_.peak, reading.peak, kTickSeconds);
    values_.momentary = MeterBars::fall(values_.momentary, reading.momentary, kTickSeconds);
    values_.truePeakHeld = reading.truePeakHeld;
    values_.correlation = reading.correlation;
    setLive(true);
    if (numbers) {
        shortTerm_ = reading.shortTerm;
        integrated_ = reading.integrated;
        truePeakHeld_ = reading.truePeakHeld;
        correlation_ = reading.correlation;
        emit numbersChanged();
    }
}

MeterShapes LevelMeterItem::shapes(double ratio) const {
    return MeterBars::level(values_, width(), height(), ratio, showsCorrelation_);
}

QColor LevelMeterItem::colourOf(MeterInk ink) const {
    switch (ink) {
    case MeterInk::Loudness:
        return loudness_.isValid() ? loudness_ : colour();
    case MeterInk::Hold:
        return hold_;
    case MeterInk::Track:
    case MeterInk::Level:
    case MeterInk::Hot:
    case MeterInk::Reduction:
        break;
    }
    return MeterItem::colourOf(ink);
}

// ---- A gain reduction ------------------------------------------------------

ReductionMeterItem::ReductionMeterItem(QQuickItem* parent) : MeterItem(parent) {
    connect(this, &ReductionMeterItem::lineChanged, this, &QQuickItem::update);
}

void ReductionMeterItem::setEffectId(int id) {
    if (id != effectId_) {
        effectId_ = id;
        shown_.fill(0.0f);
        count_ = 0;
        update();
        emit effectIdChanged();
    }
}

void ReductionMeterItem::take(const MeterLevels* levels, bool numbers) {
    std::array<float, audio::kMeteredBands> taken{};
    const std::size_t count =
        levels != nullptr && levels->live && effectId_ > 0
            ? levels->reductionOf(static_cast<core::EffectId>(effectId_), taken)
            : 0;
    if (count == 0) {
        shown_.fill(0.0f);
    } else {
        // It falls as a level does: rises at once, eases back to none.
        const auto eased = static_cast<float>(MeterBars::kFall * kTickSeconds);
        for (std::size_t b = 0; b < count; ++b) {
            shown_[b] = std::max(taken[b], std::max(0.0f, shown_[b] - eased));
        }
    }
    const bool bandsChanged = count != count_;
    count_ = count;
    setLive(levels != nullptr && levels->live);
    if (numbers || bandsChanged) {
        reduction_ = count_ > 0 ? static_cast<double>(*std::ranges::max_element(shown())) : 0.0;
        emit numbersChanged();
    }
}

MeterShapes ReductionMeterItem::shapes(double ratio) const {
    return line_ ? MeterBars::reductionLine(shown(), width(), height(), ratio)
                 : MeterBars::reduction(shown(), width(), height(), ratio);
}

TrackPeakItem::TrackPeakItem(QQuickItem* parent) : MeterItem(parent) {
    connect(this, &TrackPeakItem::paletteChanged, this, &QQuickItem::update);
    connect(this, &MeterItem::pointChanged, this, [this] { clearPeak(); });
}

void TrackPeakItem::preview() {
    // Static sample for the preferences dialog, never a live meter.
    if (!hub()) {
        left_ = {.level = -5, .held = -3};
        right_ = {.level = -18, .held = -12};
        emit sampleChanged();
        update();
    }
}

void TrackPeakItem::clearPeak() {
    left_.reset();
    right_.reset();
    peak_ = level_ = LevelValues::kNothing;
    emit sampleChanged();
    update();
    emit numbersChanged();
}

void TrackPeakItem::take(const MeterLevels* levels, bool numbers) {
    if (levels == nullptr || !levels->live) {
        if (peak_ != std::max(left_.held, right_.held)) {
            peak_ = std::max(left_.held, right_.held);
            emit numbersChanged();
        }
        left_.level = right_.level = level_ = LevelValues::kNothing;
        setGlow(LevelValues::kNothing);
        if (dots_ && live()) {
            emit sampleChanged();
        }
        setLive(false);
        return;
    }
    const auto& reading = levels->reading;
    left_.take(reading.leftPeak, kTickSeconds);
    right_.take(reading.rightPeak, kTickSeconds);
    setGlow(std::max(left_.level, right_.level));
    if (dots_) {
        emit sampleChanged();
    }
    setLive(true);
    const double held = std::max(left_.held, right_.held);
    if (numbers || (!std::isfinite(peak_) && std::isfinite(held)) || (peak_ < 0 && held >= 0)) {
        peak_ = held;
        level_ = std::max(left_.level, right_.level);
        emit numbersChanged();
    }
}

void TrackPeakItem::setGlow(double decibels) {
    const double glow = std::round(std::clamp((decibels + 60) / 60, 0.0, 1.0) * 12) / 12;
    if (glow != glow_) {
        glow_ = glow;
        emit glowChanged();
    }
}

MeterShapes TrackPeakItem::shapes(double ratio) const {
    MeterShapes bars;
    const double half = height() / 2;
    if (stereo_) {
        left_.append(bars, width(), 0, half - 1, ratio);
        right_.append(bars, width(), half + 1, height(), ratio);
    } else {
        // Leave the held peak taller than the continuous bar.
        ChannelPeak combined{.level = std::max(leftLevel(), rightLevel()),
                             .held = std::max(heldLeft(), heldRight())};
        combined.append(bars, width(), 0, height(), ratio, 2);
    }
    return bars;
}

QColor TrackPeakItem::colourOf(MeterInk ink) const {
    if (ink == MeterInk::Loudness) {
        return warning_;
    }
    if (ink == MeterInk::Hold) {
        return marker_;
    }
    return MeterItem::colourOf(ink);
}

} // namespace ghostnote::app
