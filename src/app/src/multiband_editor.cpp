// SPDX-License-Identifier: AGPL-3.0-or-later
#include "multiband_editor.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <optional>
#include <span>
#include <vector>

namespace ghostnote::app {

namespace {

using P = core::MultibandParameter;

constexpr std::array<std::size_t, 5> kPlaces{P::kLowCrossover, P::kHighCrossover, P::gain(0),
                                             P::gain(1), P::gain(2)};

bool isCrossover(int handle) noexcept {
    return handle == MultibandEditor::LowCrossover || handle == MultibandEditor::HighCrossover;
}

// Three significant figures, as a frequency is typed.
double threeFigures(double value) noexcept {
    if (value <= 0.0) {
        return value;
    }
    const double scale = std::pow(10.0, std::floor(std::log10(value)) - 2.0);
    return std::round(value / scale) * scale;
}

double tenth(double value) noexcept {
    return std::round(value * 10.0) / 10.0;
}

} // namespace

MultibandEditor::MultibandEditor(QObject* parent)
    : HandleEditor(core::EffectKind::Multiband, parent) {}

int MultibandEditor::bands() const noexcept {
    return shown().empty() ? 0 : static_cast<int>(core::multibandBands(shown()));
}

double MultibandEditor::lowCrossover() const noexcept {
    return shown().empty() ? 0.0 : shown()[P::kLowCrossover];
}

double MultibandEditor::highCrossover() const noexcept {
    return shown().empty() ? 0.0 : shown()[P::kHighCrossover];
}

double MultibandEditor::lowX() const noexcept {
    return shown().empty() ? 0.0 : spans().span[0].right;
}

double MultibandEditor::highX() const noexcept {
    return shown().empty() ? 0.0 : spans().span[bands() >= 3 ? 1 : 0].right;
}

void MultibandEditor::setSelected(int band) {
    const int count = std::max(bands(), 1);
    band = std::clamp(band, 0, count - 1);
    if (band != selected_) {
        selected_ = band;
        emit selectedChanged();
    }
}

double MultibandEditor::gain(int band) const noexcept {
    return shown().empty() || band < 0 || band > 2 ? 0.0
                                                   : shown()[P::gain(static_cast<size_t>(band))];
}

double MultibandEditor::gainY(int band) const noexcept {
    return 1.0 - gainShare(gain(band));
}

double MultibandEditor::bandLeft(int band) const noexcept {
    const BandSpans all = spans();
    return band >= 0 && static_cast<std::size_t>(band) < all.count
               ? all.span[static_cast<std::size_t>(band)].left
               : 0.0;
}

double MultibandEditor::bandRight(int band) const noexcept {
    const BandSpans all = spans();
    return band >= 0 && static_cast<std::size_t>(band) < all.count
               ? all.span[static_cast<std::size_t>(band)].right
               : 0.0;
}

int MultibandEditor::bandAt(double x) const noexcept {
    return static_cast<int>(spans().bandAt(x));
}

int MultibandEditor::placeOf(int handle) const noexcept {
    return hasHandle(handle) ? static_cast<int>(parameterOf(handle)) : -1;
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

double MultibandEditor::frequencyShare(double frequency) noexcept {
    return bandAxes(1.0, 1.0).x(frequency);
}

double MultibandEditor::gainShare(double decibels) noexcept {
    return 0.5 + (decibels / (2.0 * kBandGainRange));
}

QList<double> MultibandEditor::gridGains() {
    const std::vector<double> gains = eqGridGains(kBandGainRange);
    return {gains.begin(), gains.end()};
}

BandSpans MultibandEditor::spans() const noexcept {
    return shown().empty() ? BandSpans{}
                           : bandSpans(shown()[P::kLowCrossover], shown()[P::kHighCrossover],
                                       core::multibandBands(shown()));
}

bool MultibandEditor::hasHandle(int handle) const noexcept {
    if (shown().empty() || handle < 0 || handle >= static_cast<int>(kPlaces.size())) {
        return false;
    }
    // With two bands the high crossover and the high band are not heard.
    return bands() >= 3 || (handle != HighCrossover && handle != HighGain);
}

std::size_t MultibandEditor::parameterOf(int handle) const noexcept {
    return kPlaces[static_cast<std::size_t>(std::clamp(handle, 0, 4))];
}

std::optional<double> MultibandEditor::valueAt(int handle, double x, double y) const noexcept {
    const std::size_t parameter = parameterOf(handle);
    double value = 0.0;
    if (isCrossover(handle)) {
        value = threeFigures(bandAxes(1.0, 1.0).frequencyAt(x));
    } else {
        value = tenth(bandAxes(1.0, 1.0).decibelsAt(y));
    }
    return std::clamp(value, least(parameter), most(parameter));
}

double MultibandEditor::nudged(int handle, double value, double steps, bool fine) const noexcept {
    const std::size_t parameter = parameterOf(handle);
    double next = 0.0;
    if (isCrossover(handle)) {
        // A notch is a semitone, a tenth of it with Shift; right goes up.
        next = threeFigures(value * std::pow(2.0, steps * (fine ? 0.1 : 1.0) / 12.0));
    } else {
        // A notch is a decibel, a tenth of it with Shift; up raises it.
        next = tenth(value + (steps * (fine ? 0.1 : 1.0)));
    }
    return std::clamp(next, least(parameter), most(parameter));
}

void MultibandEditor::shownChanged() {
    for (std::size_t b = 0; b < gains_.size(); ++b) {
        gains_[b] = shown().empty() ? 0.0 : shown()[P::gain(b)];
    }
    const int count = std::max(bands(), 1);
    if (selected_ >= count) {
        selected_ = count - 1;
        emit selectedChanged();
    }
    emit curveChanged();
}

} // namespace ghostnote::app
