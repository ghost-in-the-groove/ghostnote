// SPDX-License-Identifier: AGPL-3.0-or-later
#include "tuner_wire.hpp"

#include <QPainter>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace {
constexpr std::size_t kSteps = 192;
constexpr double kTurn = 2 * std::numbers::pi;

struct Position {
    TunerController::Partials basis{};
    double taper{};
};

// A close-up of the speaking length. Taper only the ends against the
// supports, preserving the travelling contour through the middle.
const auto kPositions = [] {
    std::array<Position, kSteps + 1> positions{};
    for (std::size_t i = 0; i <= kSteps; ++i) {
        const double x = static_cast<double>(i) / kSteps;
        const double t = std::min(1.0, std::min(x, 1.0 - x) / 0.095);
        positions[i].taper = t * t * (3 - 2 * t);
        auto& basis = positions[i].basis;
        for (std::size_t k = 0; k < basis.size(); ++k) {
            basis[k] = std::sin(std::numbers::pi * static_cast<double>(k + 1) * (0.26 + 0.34 * x));
        }
    }
    return positions;
}();

// Release a triangular displacement a third of the way along the string.
const auto kPluck = [] {
    TunerController::Partials modes{};
    constexpr double point = 0.33;
    for (std::size_t k = 0; k < modes.size(); ++k) {
        const double n = std::numbers::pi * static_cast<double>(k + 1);
        modes[k] = 2 * std::sin(n * point) / (n * n * point * (1 - point));
    }
    return modes;
}();
} // namespace

TunerWire::TunerWire(QQuickItem* parent) : QQuickPaintedItem(parent) {
    connect(this, &TunerWire::inkChanged, this, [this] { update(); });
    connect(this, &TunerWire::thicknessChanged, this, [this] { update(); });
}

void TunerWire::strike(double hz) {
    plucked_ = true;
    hz_ = hz;
    age_ = 0;
    phase_ = 0;
}

bool TunerWire::advance(TunerController* input, double seconds, double speed, bool horizontal,
                        double toneHz) {
    const double dt = std::clamp(seconds, 0.0, 0.08);
    const bool tone = toneHz > 0;
    if (input || tone) {
        if (plucked_) {
            modes_ = {};
            strength_ = 0;
            plucked_ = false;
        }
        hz_ = tone ? toneHz : input->frequency();
        constexpr TunerController::Partials sine{1.0};
        const auto& desired = tone ? sine : input->partials();
        const double blend = 1 - std::exp(-dt * 22);
        for (std::size_t k = 0; k < modes_.size(); ++k) {
            modes_[k] += (desired[k] - modes_[k]) * blend;
        }
    }
    if (plucked_) {
        age_ += dt;
        const double decay = age_ * (horizontal ? 0.75 : 1.0);
        const double t = decay * std::clamp(0.65 + hz_ * 0.0023, 0.77, 1.85);
        if (t >= 7) {
            return false;
        }
        strength_ = std::min(1.0, age_ / 0.027) * std::min(1.0, 7 - t) *
                    (0.53 * std::exp(-1.17 * t) + 0.47 * std::exp(-0.30 * t));
        const double rolloff = std::exp(-1.75 * decay);
        double fall = 1;
        for (std::size_t k = 0; k < modes_.size(); ++k) {
            modes_[k] = kPluck[k] * fall;
            fall *= rolloff;
        }
    } else {
        // The reference output is a sine at 0.2 peak (0.79 visual drive).
        const double drive = tone ? 0.79 : input ? input->vibration() : 0.0;
        const double response = drive > strength_ ? 0.018 : 0.072;
        strength_ += (drive - strength_) * (1 - std::exp(-dt / response));
        if (!input && !tone && strength_ < 0.002) {
            return false;
        }
    }
    phase_ = std::fmod(phase_ + dt * kTurn * hz_ / 40.0 * speed, kTurn);
    update();
    return true;
}

void TunerWire::rest() {
    modes_ = {};
    strength_ = 0;
    plucked_ = false;
    phase_ = 0;
    update();
}

void TunerWire::paint(QPainter* painter) {
    painter->setRenderHint(QPainter::Antialiasing);
    painter->setPen(QPen(ink_, thickness_));
    const double centre = height() / 2;
    if (strength_ == 0 || hz_ <= 0) {
        painter->drawLine(QPointF(0, centre), QPointF(width(), centre));
        return;
    }

    // Sample a 14 ms scan across the string. The spatial phase changes with
    // pitch independently of the speed at which the scan advances in time.
    const double cycles = std::min(16.0, hz_ * 0.014);
    const double step = kTurn * cycles / kSteps;
    const double cs = std::cos(step), sn = std::sin(step);
    double c = std::cos(phase_ - std::numbers::pi * cycles);
    double s = std::sin(phase_ - std::numbers::pi * cycles);
    const double gain = strength_ * std::clamp(1.03 - hz_ * 0.00082, 0.66, 1.0);
    const auto orders = std::min(modes_.size(), static_cast<std::size_t>(kSteps / (4 * cycles)));
    std::array<QPointF, kSteps + 1> points;
    for (std::size_t i = 0; i <= kSteps; ++i) {
        const auto& position = kPositions[i];
        double previous = 1, harmonic = c, offset = 0;
        for (std::size_t k = 0; k < orders; ++k) {
            offset += modes_[k] * position.basis[k] * harmonic;
            const double next = 2 * c * harmonic - previous;
            previous = harmonic;
            harmonic = next;
        }
        const double y = std::clamp(offset * gain, -1.0, 1.0) * position.taper;
        points[i] =
            QPointF(width() * static_cast<double>(i) / kSteps, centre - height() * 0.42 * y);
        const double next = c * cs - s * sn;
        s = c * sn + s * cs;
        c = next;
    }
    const auto count = static_cast<int>(points.size());
    auto halo = ink_;
    halo.setAlphaF(static_cast<float>(0.15 * strength_));
    painter->setPen(QPen(halo, thickness_ + 3));
    painter->drawPolyline(points.data(), count);
    painter->setPen(QPen(ink_, thickness_));
    painter->drawPolyline(points.data(), count);
    painter->setPen(QPen(ink_.lighter(135), 0.45));
    painter->drawPolyline(points.data(), count);
}
