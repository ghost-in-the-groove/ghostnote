// SPDX-License-Identifier: AGPL-3.0-or-later
#include "limiter_editor.hpp"

#include "decibel_scale.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>

namespace ghostnote::app {

namespace {

using P = core::LimiterParameter;

double tenth(double value) noexcept {
    return std::round(value * 10.0) / 10.0;
}

} // namespace

LimiterEditor::LimiterEditor(QObject* parent) : HandleEditor(core::EffectKind::Limiter, parent) {}

double LimiterEditor::ceiling() const noexcept {
    return shown().empty() ? 0.0 : shown()[P::kCeiling];
}

double LimiterEditor::gain() const noexcept {
    return shown().empty() ? 0.0 : shown()[P::kGain];
}

bool LimiterEditor::truePeak() const noexcept {
    return !shown().empty() && shown()[P::kTruePeak] != 0.0;
}

double LimiterEditor::levelShare(double decibels) noexcept {
    return DecibelScale::share(decibels);
}

double LimiterEditor::ceilingY() const noexcept {
    return 1.0 - DecibelScale::share(ceiling());
}

std::size_t LimiterEditor::parameterOf(int /*handle*/) const noexcept {
    return P::kCeiling;
}

std::optional<double> LimiterEditor::valueAt(int /*handle*/, double /*x*/,
                                             double y) const noexcept {
    const double level = DecibelScale::decibelsAt(1.0 - std::clamp(y, 0.0, 1.0));
    return std::clamp(tenth(level), least(P::kCeiling), most(P::kCeiling));
}

double LimiterEditor::nudged(int /*handle*/, double value, double steps, bool fine) const noexcept {
    // A notch is a dB, a tenth of it with Shift; up raises the ceiling.
    return std::clamp(tenth(value + (steps * (fine ? 0.1 : 1.0))), least(P::kCeiling),
                      most(P::kCeiling));
}

} // namespace ghostnote::app
