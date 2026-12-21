// SPDX-License-Identifier: AGPL-3.0-or-later
#include "tuner_wire.hpp"

#include <QPainter>

#include <array>
#include <cmath>
#include <numbers>

namespace {
constexpr std::size_t kSteps = 80;
constexpr double kTurn = 2 * std::numbers::pi;

// The nodes at both ends stay fixed regardless of frequency.
const auto kModes = [] {
    std::array<TunerController::Partials, kSteps + 1> modes{};
    for (std::size_t i = 1; i < kSteps; ++i) {
        for (std::size_t k = 0; k < modes[i].size(); ++k) {
            modes[i][k] = std::sin(std::numbers::pi * static_cast<double>(i * (k + 1)) / kSteps);
        }
    }
    return modes;
}();
} // namespace

TunerWire::TunerWire(QQuickItem* parent) : QQuickPaintedItem(parent) {
    connect(this, &TunerWire::inkChanged, this, [this] { update(); });
    connect(this, &TunerWire::thicknessChanged, this, [this] { update(); });
}

void TunerWire::advance(TunerController* input, double hz, double drive, double seconds) {
    // At full visual speed, 40 Hz is one visible cycle per second.
    phase_ = std::fmod(phase_ + seconds * kTurn * hz / 40.0, kTurn);
    constexpr TunerController::Partials pluck{0.65, 0.22, 0.09, 0.04};
    const auto& weights = input ? input->partials() : pluck;
    for (std::size_t k = 0; k < weights.size(); ++k) {
        displacement_[k] = drive * weights[k] * std::cos(phase_ * static_cast<double>(k + 1));
    }
    update();
}

void TunerWire::rest() {
    displacement_ = {};
    phase_ = 0;
    update();
}

void TunerWire::paint(QPainter* painter) {
    std::array<QPointF, kSteps + 1> points;
    for (std::size_t i = 0; i <= kSteps; ++i) {
        double y = 0;
        for (std::size_t k = 0; k < displacement_.size(); ++k) {
            y += displacement_[k] * kModes[i][k];
        }
        points[i] = QPointF(width() * static_cast<double>(i) / kSteps, height() * (0.5 - 0.42 * y));
    }
    painter->setRenderHint(QPainter::Antialiasing);
    painter->setPen(QPen(ink_, thickness_));
    painter->drawPolyline(points.data(), static_cast<int>(points.size()));
}
