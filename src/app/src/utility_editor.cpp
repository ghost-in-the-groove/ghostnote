// SPDX-License-Identifier: AGPL-3.0-or-later
#include "utility_editor.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>

namespace ghostnote::app {

namespace {

using P = core::UtilityParameter;

// The share of the lows axis under which a handle means none.
constexpr double kOffShare = 0.03;
// A notch of the lows: a twelfth of an octave.
constexpr double kNotchOctaves = 1.0 / 12.0;
// A notch of the width, in percent.
constexpr double kWidthNotch = 5.0;

} // namespace

UtilityEditor::UtilityEditor(QObject* parent) : HandleEditor(core::EffectKind::Utility, parent) {}

double UtilityEditor::width() const noexcept {
    return shown().empty() ? 100.0 : shown()[P::kWidth];
}

double UtilityEditor::lows() const noexcept {
    return shown().empty() ? 0.0 : shown()[P::kMonoBelow];
}

double UtilityEditor::gain() const noexcept {
    return shown().empty() ? 0.0 : shown()[P::kGain];
}

bool UtilityEditor::phase() const noexcept {
    return !shown().empty() && shown()[P::kPhase] != 0.0;
}

bool UtilityEditor::swap() const noexcept {
    return !shown().empty() && shown()[P::kSwap] != 0.0;
}

bool UtilityEditor::mono() const noexcept {
    return !shown().empty() && shown()[P::kMono] != 0.0;
}

double UtilityEditor::widthX() const noexcept {
    return 0.5 + (std::clamp(width(), 0.0, 200.0) / 400.0);
}

double UtilityEditor::lowsX() const noexcept {
    return lowsShare(lows());
}

double UtilityEditor::lowsShare(double hertz) noexcept {
    if (hertz <= 0.0) {
        return 0.0;
    }
    return std::clamp(std::log(hertz / kLowestHz) / std::log(kHighestHz / kLowestHz), 0.0, 1.0);
}

double UtilityEditor::lowsAt(double share) noexcept {
    if (share < kOffShare) {
        return 0.0;
    }
    return kLowestHz * std::pow(kHighestHz / kLowestHz, std::min(share, 1.0));
}

double UtilityEditor::correlationShare(double value) noexcept {
    return 0.5 + (std::clamp(value, -1.0, 1.0) / 2.0);
}

std::size_t UtilityEditor::parameterOf(int handle) const noexcept {
    return handle == Lows ? P::kMonoBelow : P::kWidth;
}

std::optional<double> UtilityEditor::valueAt(int handle, double x, double /*y*/) const noexcept {
    if (handle == Lows) {
        const double hertz = lowsAt(std::clamp(x, 0.0, 1.0));
        return std::min(std::round(hertz), most(P::kMonoBelow));
    }
    const double percent = std::round((std::clamp(x, 0.0, 1.0) - 0.5) * 400.0);
    return std::clamp(percent, least(P::kWidth), most(P::kWidth));
}

double UtilityEditor::nudged(int handle, double value, double steps, bool fine) const noexcept {
    const double notches = steps * (fine ? 0.1 : 1.0);
    if (handle == Lows) {
        if (value <= 0.0) {
            return notches > 0.0 ? kLowestHz : 0.0;
        }
        double moved = std::round(value * std::pow(2.0, notches * kNotchOctaves));
        if (moved == value && notches != 0.0) {
            moved += notches > 0.0 ? 1.0 : -1.0; // at least a hertz
        }
        return moved < kLowestHz ? 0.0 : std::min(moved, most(P::kMonoBelow));
    }
    const double moved = value + (notches * kWidthNotch);
    return std::clamp(fine ? std::round(moved * 10.0) / 10.0 : std::round(moved), least(P::kWidth),
                      most(P::kWidth));
}

} // namespace ghostnote::app
