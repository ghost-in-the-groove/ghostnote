// SPDX-License-Identifier: AGPL-3.0-or-later
#include "transient_editor.hpp"

#include "decibel_scale.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>

namespace ghostnote::app {

namespace {

using P = core::TransientShaperParameter;

constexpr ResponseAxes kAxes{.width = 1.0, .height = 1.0};

double tenth(double value) noexcept {
    return std::round(value * 10.0) / 10.0;
}

} // namespace

TransientEditor::TransientEditor(QObject* parent)
    : HandleEditor(core::EffectKind::TransientShaper, parent) {}

double TransientEditor::attack() const noexcept {
    return shown().empty() ? 0.0 : shown()[P::kAttack];
}

double TransientEditor::sustain() const noexcept {
    return shown().empty() ? 0.0 : shown()[P::kSustain];
}

double TransientEditor::attackX() noexcept {
    return kAxes.x(core::kTransientAttackFullDb);
}

double TransientEditor::sustainX() noexcept {
    return kAxes.x(core::kTransientSustainFullDb);
}

double TransientEditor::attackY() const noexcept {
    return kAxes.y(attack());
}

double TransientEditor::sustainY() const noexcept {
    return kAxes.y(sustain());
}

double TransientEditor::deadLeft() noexcept {
    return kAxes.x(-core::kTransientDeadDb);
}

double TransientEditor::deadRight() noexcept {
    return kAxes.x(core::kTransientDeadDb);
}

std::optional<audio::FollowerSettings> TransientEditor::listening() const noexcept {
    if (shown().empty()) {
        return std::nullopt;
    }
    return audio::FollowerSettings{.speed = shown()[P::kSpeed],
                                   .link = shown()[P::kLink],
                                   .attack = shown()[P::kAttack],
                                   .sustain = shown()[P::kSustain]};
}

double TransientEditor::levelShare(double decibels) noexcept {
    return DecibelScale::share(decibels);
}

std::size_t TransientEditor::parameterOf(int handle) const noexcept {
    return handle == Sustain ? P::kSustain : P::kAttack;
}

std::optional<double> TransientEditor::valueAt(int handle, double /*x*/, double y) const noexcept {
    const double gain = ResponseAxes::kGainRange * (1.0 - (2.0 * std::clamp(y, 0.0, 1.0)));
    const std::size_t parameter = parameterOf(handle);
    return std::clamp(tenth(gain), least(parameter), most(parameter));
}

double TransientEditor::nudged(int handle, double value, double steps, bool fine) const noexcept {
    // A notch is a dB, a tenth of it with Shift; up raises it.
    const std::size_t parameter = parameterOf(handle);
    return std::clamp(tenth(value + (steps * (fine ? 0.1 : 1.0))), least(parameter),
                      most(parameter));
}

} // namespace ghostnote::app
