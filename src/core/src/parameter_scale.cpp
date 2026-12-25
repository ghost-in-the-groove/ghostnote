// SPDX-License-Identifier: AGPL-3.0-or-later
// The scale an effect parameter's travel follows (ADR-0375, ADR-0413).
#include <ghostnote/core/parameter_scale.hpp>

#include <algorithm>
#include <cmath>

namespace ghostnote::core {

namespace {

// The distance from its least at which a ratio's travel is half done: where
// its default stands, or 3.
double ratioScale(const EffectParameter& spec) noexcept {
    return (std::isfinite(spec.initial) && spec.initial > spec.min) ? (spec.initial - spec.min)
                                                                    : 3.0;
}

// What a time that starts at nothing is past on its scale, in ms: a tenth, a
// few and a few tens of them each take a share of the travel.
double logOffset(const EffectParameter& spec) noexcept {
    return spec.unit == ParameterUnit::Milliseconds && spec.min == 0.0 ? 0.5 : 0.0;
}

bool usesLogScale(const EffectParameter& spec) noexcept {
    return (spec.unit == ParameterUnit::Hertz || spec.unit == ParameterUnit::Quality ||
            spec.unit == ParameterUnit::Milliseconds || spec.unit == ParameterUnit::Seconds) &&
           spec.min + logOffset(spec) > 0.0 && std::isfinite(spec.max) && spec.max > spec.min;
}

} // namespace

double clampParameterValue(const EffectParameter& spec, double value) noexcept {
    if (std::isnan(value)) {
        return spec.initial;
    }
    if (std::isinf(spec.max) && spec.max > 0.0) {
        if (std::isinf(value) && value > 0.0) {
            return spec.max;
        }
        return std::max(value, spec.min);
    }
    double clamped = std::clamp(value, spec.min, spec.max);
    if (spec.unit == ParameterUnit::Switch || spec.unit == ParameterUnit::Choice) {
        clamped = std::clamp(std::round(clamped), spec.min, spec.max);
    }
    if (clamped == 0.0) {
        clamped = 0.0; // no negative zero
    }
    return clamped;
}

double parameterShare(const EffectParameter& spec, double value) noexcept {
    const double clean = std::isnan(value) ? spec.initial : value;
    double share = 0.0;
    if (std::isinf(spec.max) && spec.max > 0.0) {
        if (std::isinf(clean) && clean > 0.0) {
            share = 1.0;
        } else {
            const double v = std::max(clean, spec.min);
            const double d = v - spec.min;
            const double scale = ratioScale(spec);
            share = d / (d + scale);
        }
    } else if (spec.max > spec.min) {
        const double clamped = std::clamp(clean, spec.min, spec.max);
        if (usesLogScale(spec)) {
            const double past = logOffset(spec);
            share = std::log((clamped + past) / (spec.min + past)) /
                    std::log((spec.max + past) / (spec.min + past));
        } else {
            share = (clamped - spec.min) / (spec.max - spec.min);
        }
    }
    return std::clamp(share, 0.0, 1.0);
}

double parameterValueAt(const EffectParameter& spec, double share) noexcept {
    const double upShare = std::isnan(share) ? 0.0 : std::clamp(share, 0.0, 1.0);
    if (std::isinf(spec.max) && spec.max > 0.0) {
        if (upShare >= 1.0 - 1e-4) {
            return spec.max;
        }
        return spec.min + (upShare * ratioScale(spec)) / (1.0 - upShare);
    }
    if (!(spec.max > spec.min)) {
        return spec.min;
    }
    double value = spec.min;
    if (usesLogScale(spec)) {
        const double past = logOffset(spec);
        value = ((spec.min + past) *
                 std::exp(upShare * std::log((spec.max + past) / (spec.min + past)))) -
                past;
    } else {
        value = spec.min + upShare * (spec.max - spec.min);
    }
    return clampParameterValue(spec, value);
}

} // namespace ghostnote::core
