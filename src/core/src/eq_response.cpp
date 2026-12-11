// SPDX-License-Identifier: AGPL-3.0-or-later
// What an equaliser does to each frequency (ADR-0424), from the sections the
// audio thread runs: each a trapezoidal state-variable filter, whose transfer
// function at z = e^jw is its analog prototype's at s = j tan(w/2) / g.
#include <ghostnote/core/eq_response.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <optional>
#include <span>

namespace ghostnote::core {

namespace {

using EqP = EqParameter;

// The highest share of the sample rate a response is worked out at: just
// under the Nyquist frequency, where the tangent runs off.
constexpr double kTopShare = 0.4999;
// The quietest a response is written as, in dB: a cut's depth far below its
// frequency, and a notch's on it.
constexpr double kFloor = -240.0;

float decibelsOf(double power) noexcept {
    return power > 0.0 ? static_cast<float>(std::max(10.0 * std::log10(power), kFloor))
                       : static_cast<float>(kFloor);
}

std::array<double, kEqEstimatePoints> makeEstimateFrequencies() noexcept {
    std::array<double, kEqEstimatePoints> out{};
    logFrequencies(kEqLowest, kEqHighest, out);
    return out;
}

} // namespace

void logFrequencies(double low, double high, std::span<double> out) noexcept {
    if (out.empty()) {
        return;
    }
    if (out.size() == 1) {
        out[0] = low;
        return;
    }
    const double from = std::log(low);
    const double step = (std::log(high) - from) / static_cast<double>(out.size() - 1);
    for (std::size_t i = 0; i < out.size(); ++i) {
        out[i] = std::exp(from + (step * static_cast<double>(i)));
    }
    out.front() = low; // exactly, as the grid and the labels write them
    out.back() = high;
}

double sectionsPower(const BandDesign& design, double frequency, double sampleRate) noexcept {
    const double f = std::clamp(frequency, 0.0, kTopShare * sampleRate);
    const double t = std::tan(std::numbers::pi * f / sampleRate);
    double power = 1.0;
    for (std::size_t s = 0; s < design.count; ++s) {
        const SvfCoefficients& c = design.sections[s];
        // H(s) = m0 + (m1 s + m2) / (s^2 + k s + 1) at s = j w.
        const double w = t / c.g;
        const double dRe = 1.0 - (w * w);
        const double dIm = c.k * w;
        const double nRe = (c.m0 * dRe) + c.m2;
        const double nIm = (c.m0 * dIm) + (c.m1 * w);
        const double den = (dRe * dRe) + (dIm * dIm);
        power *= den > 0.0 ? ((nRe * nRe) + (nIm * nIm)) / den : 1.0;
    }
    return power;
}

void eqBandResponse(const EqBand& band, double sampleRate, std::span<const double> frequencies,
                    std::span<float> decibels) noexcept {
    const std::size_t n = std::min(frequencies.size(), decibels.size());
    if (!band.changesSound()) {
        std::fill_n(decibels.begin(), n, 0.0f);
        return;
    }
    const BandDesign design = designBand(band, sampleRate);
    for (std::size_t i = 0; i < n; ++i) {
        decibels[i] = decibelsOf(sectionsPower(design, frequencies[i], sampleRate));
    }
}

const std::array<double, kEqEstimatePoints>& eqEstimateFrequencies() noexcept {
    static const std::array<double, kEqEstimatePoints> frequencies = makeEstimateFrequencies();
    return frequencies;
}

double eqLevelChange(std::span<const float> decibels) noexcept {
    if (decibels.empty()) {
        return 0.0;
    }
    double sum = 0.0;
    for (const float db : decibels) {
        sum += std::pow(10.0, static_cast<double>(db) / 10.0);
    }
    const double mean = sum / static_cast<double>(decibels.size());
    return mean > 0.0 ? 10.0 * std::log10(mean) : kFloor;
}

double eqAutoGain(std::span<const double> values, double sampleRate) noexcept {
    const std::array<double, kEqEstimatePoints>& frequencies = eqEstimateFrequencies();
    std::array<float, kEqEstimatePoints> sum{};
    std::array<float, kEqEstimatePoints> one{};
    for (std::size_t b = 0; b < EqP::kBands; ++b) {
        const EqBand band = eqBand(values, b);
        if (!band.changesSound()) {
            continue;
        }
        eqBandResponse(band, sampleRate, frequencies, one);
        for (std::size_t i = 0; i < kEqEstimatePoints; ++i) {
            sum[i] += one[i];
        }
    }
    return std::clamp(-eqLevelChange(sum), -kMostAutoGain, kMostAutoGain);
}

EqCurve::EqCurve(double sampleRate, std::span<const double> frequencies)
    : rate_(sampleRate), frequencies_(frequencies.begin(), frequencies.end()),
      responses_(EqP::kBands * frequencies.size(), 0.0f), sum_(frequencies.size(), 0.0f) {}

std::span<const float> EqCurve::band(std::size_t band) const noexcept {
    return std::span(responses_).subspan(band * frequencies_.size(), frequencies_.size());
}

void EqCurve::redo(std::size_t band, const EqBand& value) noexcept {
    held_[band] = value;
    const std::span<float> own =
        std::span(responses_).subspan(band * frequencies_.size(), frequencies_.size());
    eqBandResponse(value, rate_, frequencies_, own);
    sounds_[band] = value.changesSound();
    // The sum again from the bands that sound: an exact sum however often a
    // band is dragged, for 24 additions a point at most.
    std::ranges::fill(sum_, 0.0f);
    for (std::size_t b = 0; b < EqP::kBands; ++b) {
        if (!sounds_[b]) {
            continue;
        }
        const std::span<const float> response = this->band(b);
        for (std::size_t i = 0; i < sum_.size(); ++i) {
            sum_[i] += response[i];
        }
    }
}

bool EqCurve::take(std::span<const double> values) noexcept {
    bool changed = false;
    for (std::size_t b = 0; b < EqP::kBands; ++b) {
        const EqBand value = eqBand(values, b);
        if (primed_ && value == held_[b]) {
            continue;
        }
        // A free band and one that changes nothing both draw flat: their
        // values move without the curve changing.
        const bool flatBefore = primed_ ? !sounds_[b] : true;
        if (flatBefore && !value.changesSound()) {
            held_[b] = value;
            continue;
        }
        redo(b, value);
        changed = true;
    }
    primed_ = true;
    return changed;
}

bool EqCurve::takeBand(std::size_t band, const EqBand& value) noexcept {
    if (band >= EqP::kBands || (primed_ && value == held_[band])) {
        return false;
    }
    if (!sounds_[band] && !value.changesSound()) {
        held_[band] = value;
        return false;
    }
    redo(band, value);
    return true;
}

EqShape eqShapeAt(double frequency) noexcept {
    if (frequency < kEqCutBelow) {
        return EqShape::LowCut;
    }
    if (frequency > kEqCutAbove) {
        return EqShape::HighCut;
    }
    return EqShape::Bell;
}

std::optional<EqShape> eqShelfOf(EqShape shape) noexcept {
    switch (shape) {
    case EqShape::LowCut:
        return EqShape::LowShelf;
    case EqShape::HighCut:
        return EqShape::HighShelf;
    case EqShape::None:
    case EqShape::Bell:
    case EqShape::LowShelf:
    case EqShape::HighShelf:
    case EqShape::Notch:
        break;
    }
    return std::nullopt;
}

} // namespace ghostnote::core
