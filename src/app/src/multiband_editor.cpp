// SPDX-License-Identifier: AGPL-3.0-or-later
#include "multiband_editor.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <span>
#include <vector>

namespace ghostnote::app {

namespace {

using P = core::MultibandParameter;

bool isCrossover(int handle) noexcept {
    return handle == MultibandEditor::LowCrossover || handle == MultibandEditor::HighCrossover;
}

double tenth(double value) noexcept {
    return std::round(value * 10.0) / 10.0;
}

} // namespace

MultibandEditor::MultibandEditor(QObject* parent)
    : BandSplitEditor(core::EffectKind::Multiband, P::kLowCrossover, P::kHighCrossover, 0, true,
                      parent) {}

std::size_t MultibandEditor::bandCount(std::span<const double> values) const noexcept {
    return core::multibandBands(values);
}

double MultibandEditor::gain(int band) const noexcept {
    return shown().empty() || band < 0 || band > 2
               ? 0.0
               : shown()[P::gain(static_cast<std::size_t>(band))];
}

double MultibandEditor::gainY(int band) const noexcept {
    return 1.0 - gainShare(gain(band));
}

int MultibandEditor::gainPlace(int band) noexcept {
    return static_cast<int>(P::gain(static_cast<std::size_t>(std::clamp(band, 0, 2))));
}

int MultibandEditor::thresholdPlace(int band) noexcept {
    return static_cast<int>(P::threshold(static_cast<std::size_t>(std::clamp(band, 0, 2))));
}

int MultibandEditor::ratioPlace(int band) noexcept {
    return static_cast<int>(P::ratio(static_cast<std::size_t>(std::clamp(band, 0, 2))));
}

int MultibandEditor::depthPlace() noexcept {
    return static_cast<int>(P::kDepth);
}

double MultibandEditor::gainShare(double decibels) noexcept {
    return 0.5 + (decibels / (2.0 * kBandGainRange));
}

QList<double> MultibandEditor::gridGains() {
    const std::vector<double> gains = eqGridGains(kBandGainRange);
    return {gains.begin(), gains.end()};
}

bool MultibandEditor::hasHandle(int handle) const noexcept {
    if (isCrossover(handle)) {
        return hasCrossoverHandle(handle);
    }
    if (shown().empty() || handle < LowGain || handle > HighGain) {
        return false;
    }
    // With two bands the high band is not heard.
    return bands() >= 3 || handle != HighGain;
}

std::size_t MultibandEditor::parameterOf(int handle) const noexcept {
    if (isCrossover(handle)) {
        return crossoverParameter(handle);
    }
    return P::gain(static_cast<std::size_t>(std::clamp(handle - LowGain, 0, 2)));
}

std::optional<double> MultibandEditor::valueAt(int handle, double x, double y) const noexcept {
    if (isCrossover(handle)) {
        return crossoverValueAt(handle, x);
    }
    const std::size_t parameter = parameterOf(handle);
    return std::clamp(tenth(bandAxes(1.0, 1.0).decibelsAt(y)), least(parameter), most(parameter));
}

double MultibandEditor::nudged(int handle, double value, double steps, bool fine) const noexcept {
    if (isCrossover(handle)) {
        return crossoverNudged(handle, value, steps, fine);
    }
    const std::size_t parameter = parameterOf(handle);
    // A notch is a decibel, a tenth of it with Shift; up raises it.
    return std::clamp(tenth(value + (steps * (fine ? 0.1 : 1.0))), least(parameter),
                      most(parameter));
}

void MultibandEditor::shownChanged() {
    for (std::size_t b = 0; b < gains_.size(); ++b) {
        gains_[b] = shown().empty() ? 0.0 : shown()[P::gain(b)];
    }
    BandSplitEditor::shownChanged();
}

} // namespace ghostnote::app
