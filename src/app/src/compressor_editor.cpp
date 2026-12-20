// SPDX-License-Identifier: AGPL-3.0-or-later
#include "compressor_editor.hpp"

#include "decibel_scale.hpp"
#include <QVariantList>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <span>

namespace ghostnote::app {

namespace {

using P = core::CompressorParameter;
using Levels = core::CompressorLevels;

constexpr double kInfinity = std::numeric_limits<double>::infinity();
// A ratio dragged past this is a limiter's; below one and a bit, none.
constexpr double kLimiterRatio = 30.0;
constexpr double kNoRatio = 1.05;
// A notch of the wheel or a key: an eighth of an octave of ratio.
constexpr double kNotchOctaves = 1.0 / 8.0;
// How much of a ratio's width the handle needs to stand above the knee, in dB.
constexpr double kHandleRoom = 0.5;

double toDb(double gain) noexcept {
    return 20.0 * std::log10(gain);
}

} // namespace

CompressorEditor::CompressorEditor(QObject* parent)
    : HandleEditor(core::EffectKind::Compressor, parent) {}

std::size_t CompressorEditor::parameterOf(int handle) const noexcept {
    return handle == Ratio ? P::kRatio : P::kThreshold;
}

void CompressorEditor::shownChanged() {
    if (shown().empty()) {
        top_ = 0.0;
    } else {
        static_cast<void>(curve_.take(shown()));
        refit();
    }
    emit curveChanged();
}

void CompressorEditor::refit() {
    // The highest the curve reaches, and where a ratio of 1 would put the full
    // scale: the handle dragged up must find room.
    double highest = 0.0;
    for (const float out : curve_.output()) {
        highest = std::max(highest, static_cast<double>(out));
    }
    const double mix = shown()[P::kMix] / 100.0;
    highest = std::max(highest, toDb((1.0 - mix) + (mix * std::pow(10.0, curve_.makeup() / 20.0))));
    const double needed = CompressorAxes::topFor(highest);
    top_ = held() >= 0 ? std::max(top_, needed) : needed;
}

double CompressorEditor::threshold() const noexcept {
    return shown().empty() ? 0.0 : shown()[P::kThreshold];
}

double CompressorEditor::ratio() const noexcept {
    return shown().empty() ? 1.0 : shown()[P::kRatio];
}

double CompressorEditor::xOf(double inputDb) const noexcept {
    return (inputDb - Levels::kLowest) / (Levels::kHighest - Levels::kLowest);
}

double CompressorEditor::yOf(double outputDb) const noexcept {
    return (top_ - outputDb) / (top_ - CompressorAxes::kBottom);
}

double CompressorEditor::outputAt(double inputDb) const noexcept {
    return curve_.outputAt(inputDb);
}

double CompressorEditor::thresholdX() const noexcept {
    return xOf(threshold());
}

double CompressorEditor::thresholdY() const noexcept {
    return shown().empty() ? 1.0 : yOf(core::compressorOutput(shown(), threshold()));
}

double CompressorEditor::ratioX() const noexcept {
    return xOf(Levels::kHighest);
}

double CompressorEditor::ratioY() const noexcept {
    return shown().empty() ? 1.0 : yOf(core::compressorOutput(shown(), Levels::kHighest));
}

bool CompressorEditor::ratioHandle() const noexcept {
    return !shown().empty() && shown()[P::kMix] > 0.0 &&
           2.0 * (Levels::kHighest - curve_.curve().threshold) >
               curve_.curve().knee + (2.0 * kHandleRoom);
}

double CompressorEditor::reductionAtTop() const noexcept {
    return curve_.curve().reduction(Levels::kHighest);
}

double CompressorEditor::levelShare(double decibels) noexcept {
    return DecibelScale::share(decibels);
}

QVariantList CompressorEditor::gridLevels() const {
    QVariantList out;
    for (const double level : compressorGridLevels(top_)) {
        out.append(level);
    }
    return out;
}

// ---- Gestures ---------------------------------------------------------------

std::optional<double> CompressorEditor::valueAt(int handle, double x, double y) const noexcept {
    if (handle == Threshold) {
        const double level =
            Levels::kLowest + (std::clamp(x, 0.0, 1.0) * (Levels::kHighest - Levels::kLowest));
        return std::round(level * 10.0) / 10.0;
    }
    const double wanted = top_ - (std::clamp(y, 0.0, 1.0) * (top_ - CompressorAxes::kBottom));
    // The ratio that puts the curve's right end there, with the rest as it is.
    const double ratio = core::compressorRatioFor(shown(), Levels::kHighest, wanted);
    if (std::isnan(ratio)) {
        return std::nullopt;
    }
    double value = ratio;
    if (value > kLimiterRatio) {
        value = kInfinity;
    } else if (value < kNoRatio) {
        value = 1.0;
    } else {
        value = std::round(value * (value < 10.0 ? 10.0 : 1.0)) / (value < 10.0 ? 10.0 : 1.0);
    }
    return value;
}

double CompressorEditor::nudged(int handle, double value, double steps, bool fine) const noexcept {
    if (handle == Threshold) {
        return std::clamp(std::round((value + (steps * (fine ? 0.1 : 1.0))) * 10.0) / 10.0,
                          Levels::kLowest, Levels::kHighest);
    }
    // From a limiter a step down comes back to the top of the range.
    const double from = std::isinf(value) ? kLimiterRatio : value;
    value = std::max(1.0, from * std::pow(2.0, steps * kNotchOctaves * (fine ? 0.1 : 1.0)));
    return value > kLimiterRatio ? kInfinity : value;
}

} // namespace ghostnote::app
