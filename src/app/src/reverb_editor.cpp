// SPDX-License-Identifier: AGPL-3.0-or-later
#include "reverb_editor.hpp"

#include <ghostnote/audio/reverb.hpp>

#include "effect_editor.hpp"
#include <QString>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <span>

namespace ghostnote::app {

namespace {

using P = core::ReverbParameter;

// The values the curve depends on, then the tail's: the type, the space, the
// decay and its two shares, the crossovers, and the pre-delay in seconds.
constexpr std::array<std::size_t, 7> kCurveValues{P::kType,         P::kSpace,     P::kDecay,
                                                  P::kLowDecay,     P::kHighDecay, P::kLowCrossover,
                                                  P::kHighCrossover};

// One unit of the last of three significant figures of `value`.
double unitOf(double value) noexcept {
    return std::pow(10.0, std::floor(std::log10(std::max(std::abs(value), 1e-9))) - 2.0);
}

} // namespace

ReverbEditor::ReverbEditor(QObject* parent)
    : HandleEditorBase(core::EffectKind::Reverb, parent),
      effect_(core::Effect::of(core::EffectKind::Reverb)) {}

bool ReverbEditor::preDelaySynced() const noexcept {
    return !shown().empty() && shown()[P::kPreDelayNote] != 0.0;
}

void ReverbEditor::shownChanged() {
    if (shown().empty()) {
        primed_ = false;
        emit curveChanged();
        return;
    }
    work();
    emit curveChanged();
}

// The curve and the tail, worked out again only when a value they depend on
// (or the tempo, for a pre-delay in note values) is not what they were worked
// out from.
void ReverbEditor::work() {
    const std::span<const double> values = shown();
    std::array<double, 8> now{};
    for (std::size_t i = 0; i < kCurveValues.size(); ++i) {
        now[i] = values[kCurveValues[i]];
    }
    const double whole = editor() ? editor()->secondsPerWhole() : 2.0;
    now[kCurveValues.size()] = whole;
    effect_.values.assign(values.begin(), values.end());
    preDelay_ = audio::reverbPreDelay(effect_, whole);
    // The curve is kept when only the pre-delay or the tempo moved.
    const bool curveMoved =
        !primed_ || !std::ranges::equal(std::span(now).first(kCurveValues.size()),
                                        std::span(worked_).first(kCurveValues.size()));
    if (curveMoved) {
        ++curvesWorked_;
        std::array<double, kDecayPoints + kBandHz.size()> frequencies{};
        for (std::size_t i = 0; i < kDecayPoints; ++i) {
            frequencies[i] = decayPointHz(i);
        }
        std::ranges::copy(kBandHz, frequencies.begin() + kDecayPoints);
        std::array<double, kDecayPoints + kBandHz.size()> seconds{};
        audio::reverbDecayCurve(effect_, kRate, frequencies, seconds);
        for (std::size_t i = 0; i < kDecayPoints; ++i) {
            curve_[i] = static_cast<float>(seconds[i]);
        }
        for (std::size_t i = 0; i < bands_.size(); ++i) {
            bands_[i] = seconds[kDecayPoints + i];
        }
    }
    worked_ = now;
    primed_ = true;
    tailSpan_ = TailAxes::spanFor(preDelay_ + *std::ranges::max_element(bands_));
}

int ReverbEditor::parameterOf(int handle) noexcept {
    switch (handle) {
    case Decay:
        return static_cast<int>(P::kDecay);
    case LowDecay:
        return static_cast<int>(P::kLowDecay);
    case HighDecay:
        return static_cast<int>(P::kHighDecay);
    case LowCrossover:
        return static_cast<int>(P::kLowCrossover);
    case HighCrossover:
        return static_cast<int>(P::kHighCrossover);
    default:
        return -1;
    }
}

double ReverbEditor::valueOf(int handle) const noexcept {
    const int parameter = parameterOf(handle);
    return shown().empty() || parameter < 0 ? 0.0 : shown()[static_cast<std::size_t>(parameter)];
}

QString ReverbEditor::textOf(int handle) const {
    const int parameter = parameterOf(handle);
    return editor() == nullptr || parameter < 0 ? QString()
                                                : editor()->formatValue(parameter, valueOf(handle));
}

std::array<double, 2> ReverbEditor::crossovers() const noexcept {
    return shown().empty()
               ? std::array<double, 2>{250.0, 4000.0}
               : std::array<double, 2>{shown()[P::kLowCrossover], shown()[P::kHighCrossover]};
}

double ReverbEditor::xOfHz(double hz) noexcept {
    return DecayAxes::xShare(hz);
}

double ReverbEditor::yOfSeconds(double seconds) noexcept {
    return DecayAxes::yShare(seconds);
}

double ReverbEditor::tailX(double seconds) const noexcept {
    return tailSpan_ > 0.0 ? std::clamp(seconds / tailSpan_, 0.0, 1.0) : 0.0;
}

double ReverbEditor::tailY(double decibels) noexcept {
    return TailAxes::yShare(decibels);
}

double ReverbEditor::decayAt(double hz) const noexcept {
    // On the curve, between its points, straight along the log axes.
    const double share = DecayAxes::xShare(hz) * static_cast<double>(kDecayPoints - 1);
    const auto i = std::min(static_cast<std::size_t>(share), kDecayPoints - 2);
    const double t = share - static_cast<double>(i);
    const double a = static_cast<double>(curve_[i]);
    const double b = static_cast<double>(curve_[i + 1]);
    return a > 0.0 && b > 0.0 ? std::exp(std::log(a) + (t * (std::log(b) - std::log(a)))) : a;
}

double ReverbEditor::bandSeconds(int band) const noexcept {
    return band >= 0 && band < 3 ? bands_[static_cast<std::size_t>(band)] : 0.0;
}

double ReverbEditor::xOf(int handle) const noexcept {
    switch (handle) {
    case Decay:
        return xOfHz(std::sqrt(crossovers()[0] * crossovers()[1]));
    case LowDecay:
        return xOfHz(kLowHandleHz);
    case HighDecay:
        return xOfHz(kHighHandleHz);
    case LowCrossover:
        return xOfHz(crossovers()[0]);
    case HighCrossover:
        return xOfHz(crossovers()[1]);
    default:
        return 0.0;
    }
}

double ReverbEditor::yOf(int handle) const noexcept {
    return yOfSeconds(decayAt(DecayAxes::hzAt(xOf(handle))));
}

// ---- Gestures ---------------------------------------------------------------

void ReverbEditor::grab(int handle) {
    grabHandle(handle, false);
}

void ReverbEditor::move(double shift) {
    moveBy(shift);
}

void ReverbEditor::release() {
    releaseHeld();
}

void ReverbEditor::cancel() {
    cancelHeld();
}

void ReverbEditor::nudge(int handle, double steps, bool fine) {
    nudgeHandle(handle, steps, fine);
}

std::optional<double> ReverbEditor::valueForShift(int handle, double from,
                                                  double shift) const noexcept {
    const core::EffectParameter& spec = parameterSpec(parameterIndex(handle));
    const bool across = handle == LowCrossover || handle == HighCrossover;
    // Down is less for the decays, to the right is more for the crossovers.
    const double decades =
        across ? shift * DecayAxes::decadesAcross() : -shift * DecayAxes::decadesUp();
    const double wanted = from * std::pow(10.0, decades);
    return std::clamp(threeFigures(wanted), spec.min, spec.max);
}

double ReverbEditor::nudged(int handle, double value, double steps, bool fine) const noexcept {
    const bool across = handle == LowCrossover || handle == HighCrossover;
    // Up raises a decay, to the right raises a crossover.
    const double share = steps * (fine ? kNudgeFine : kNudge) * (across ? 1.0 : -1.0);
    double next = *valueForShift(handle, value, share);
    const core::EffectParameter& spec = parameterSpec(parameterIndex(handle));
    if (next == value) {
        // A step too small for three figures: one unit of the last.
        next =
            std::clamp(value + (steps > 0.0 ? unitOf(value) : -unitOf(value)), spec.min, spec.max);
    }
    return next;
}

} // namespace ghostnote::app
