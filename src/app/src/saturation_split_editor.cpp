// SPDX-License-Identifier: AGPL-3.0-or-later
#include "saturation_split_editor.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <optional>

namespace ghostnote::app {

namespace {

using P = core::SaturationParameter;

constexpr std::array<std::size_t, 2> kPlaces{P::kLowSplit, P::kHighSplit};

} // namespace

SaturationSplitEditor::SaturationSplitEditor(QObject* parent)
    : HandleEditor(core::EffectKind::Saturation, parent) {}

int SaturationSplitEditor::bands() const noexcept {
    return shown().empty() ? 0 : static_cast<int>(core::saturationBands(shown()));
}

double SaturationSplitEditor::lowSplit() const noexcept {
    return shown().empty() ? 0.0 : shown()[P::kLowSplit];
}

double SaturationSplitEditor::highSplit() const noexcept {
    return shown().empty() ? 0.0 : shown()[P::kHighSplit];
}

double SaturationSplitEditor::lowX() const noexcept {
    return bands() < 2 ? 0.0 : spans().span[0].right;
}

double SaturationSplitEditor::highX() const noexcept {
    return bands() < 3 ? 0.0 : spans().span[1].right;
}

void SaturationSplitEditor::setSelected(int band) {
    band = std::clamp(band, 0, 2);
    if (band != selected_) {
        selected_ = band;
        emit selectedChanged();
    }
}

double SaturationSplitEditor::bandLeft(int band) const noexcept {
    const BandSpans all = spans();
    return band >= 0 && static_cast<std::size_t>(band) < all.count
               ? all.span[static_cast<std::size_t>(band)].left
               : 0.0;
}

double SaturationSplitEditor::bandRight(int band) const noexcept {
    const BandSpans all = spans();
    return band >= 0 && static_cast<std::size_t>(band) < all.count
               ? all.span[static_cast<std::size_t>(band)].right
               : 0.0;
}

int SaturationSplitEditor::bandAt(double x) const noexcept {
    const BandSpans all = spans();
    return all.count == 0 ? 0 : static_cast<int>(all.bandAt(x));
}

int SaturationSplitEditor::placeOf(int handle) const noexcept {
    return hasHandle(handle) ? static_cast<int>(parameterOf(handle)) : -1;
}

double SaturationSplitEditor::frequencyShare(double frequency) noexcept {
    return bandAxes(1.0, 1.0).x(frequency);
}

BandSpans SaturationSplitEditor::spans() const noexcept {
    return bands() < 2 ? BandSpans{}
                       : bandSpans(shown()[P::kLowSplit], shown()[P::kHighSplit],
                                   static_cast<std::size_t>(bands()));
}

bool SaturationSplitEditor::hasHandle(int handle) const noexcept {
    if (shown().empty() || handle < 0 || handle >= static_cast<int>(kPlaces.size())) {
        return false;
    }
    // One band has no split; two have the low one only.
    return bands() >= (handle == LowSplit ? 2 : 3);
}

std::size_t SaturationSplitEditor::parameterOf(int handle) const noexcept {
    return kPlaces[static_cast<std::size_t>(std::clamp(handle, 0, 1))];
}

std::optional<double> SaturationSplitEditor::valueAt(int handle, double x,
                                                     double /*y*/) const noexcept {
    const std::size_t parameter = parameterOf(handle);
    const double value = threeFigures(bandAxes(1.0, 1.0).frequencyAt(x));
    return std::clamp(value, least(parameter), most(parameter));
}

double SaturationSplitEditor::nudged(int handle, double value, double steps,
                                     bool fine) const noexcept {
    const std::size_t parameter = parameterOf(handle);
    // A notch is a semitone, a tenth of it with Shift; right goes up.
    const double next = threeFigures(value * std::pow(2.0, steps * (fine ? 0.1 : 1.0) / 12.0));
    return std::clamp(next, least(parameter), most(parameter));
}

void SaturationSplitEditor::shownChanged() {
    emit curveChanged();
}

} // namespace ghostnote::app
