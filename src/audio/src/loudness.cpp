// SPDX-License-Identifier: AGPL-3.0-or-later
// Loudness (ADR-0252), after ITU-R BS.1770-4 and EBU R 128, and the true
// peak (ADR-0348).
#include <ghostnote/audio/loudness.hpp>

#include "true_peak.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

namespace ghostnote::audio {

namespace {

namespace f4 = detail::f4;

constexpr double kAbsoluteGate = -70.0;   // LUFS
constexpr double kRelativeGate = -10.0;   // LU below the blocks above the absolute gate
constexpr std::size_t kStepsPerBlock = 4; // 400 ms blocks every 100 ms

// The loudness of a mean square summed over the channels.
double loudnessOf(double meanSquare) {
    return meanSquare <= 0.0 ? -std::numeric_limits<double>::infinity()
                             : -0.691 + (10.0 * std::log10(meanSquare));
}

} // namespace

LoudnessMeter::LoudnessMeter(double sampleRate)
    : stepFrames_(
          std::max<std::size_t>(1, static_cast<std::size_t>(std::lround(sampleRate / 10.0)))) {
    // BS.1770's two filters at any rate, from their analog prototypes, as
    // its 48 kHz coefficients were made (the values libebur128 uses).
    Biquad shelf;
    {
        const double f0 = 1681.974450955533;
        const double gainDb = 3.999843853973347;
        const double q = 0.7071752369554196;
        const double k = std::tan(std::numbers::pi * f0 / sampleRate);
        const double vh = std::pow(10.0, gainDb / 20.0);
        const double vb = std::pow(vh, 0.4996667741545416);
        const double a0 = 1.0 + (k / q) + (k * k);
        shelf.b0 = (vh + (vb * k / q) + (k * k)) / a0;
        shelf.b1 = 2.0 * ((k * k) - vh) / a0;
        shelf.b2 = (vh - (vb * k / q) + (k * k)) / a0;
        shelf.a1 = 2.0 * ((k * k) - 1.0) / a0;
        shelf.a2 = (1.0 - (k / q) + (k * k)) / a0;
    }
    Biquad highPass;
    {
        const double f0 = 38.13547087602444;
        const double q = 0.5003270373238773;
        const double k = std::tan(std::numbers::pi * f0 / sampleRate);
        const double a0 = 1.0 + (k / q) + (k * k);
        highPass.b0 = 1.0;
        highPass.b1 = -2.0;
        highPass.b2 = 1.0;
        highPass.a1 = 2.0 * ((k * k) - 1.0) / a0;
        highPass.a2 = (1.0 - (k / q) + (k * k)) / a0;
    }
    left_ = {.shelf = shelf, .highPass = highPass};
    right_ = left_;
}

void LoudnessMeter::add(std::span<const float> interleaved) noexcept {
    for (std::size_t i = 0; i + 1 < interleaved.size(); i += 2) {
        const double l =
            left_.highPass.process(left_.shelf.process(static_cast<double>(interleaved[i])));
        const double r =
            right_.highPass.process(right_.shelf.process(static_cast<double>(interleaved[i + 1])));
        stepEnergy_ += (l * l) + (r * r);
        if (++framesInStep_ == stepFrames_) {
            steps_.push_back(stepEnergy_);
            stepEnergy_ = 0.0;
            framesInStep_ = 0;
        }
    }
}

double LoudnessMeter::integrated() const {
    if (steps_.size() < kStepsPerBlock) {
        return -std::numeric_limits<double>::infinity();
    }
    // Each block's mean square, both channels summed (their weights are 1).
    const std::size_t blocks = steps_.size() - kStepsPerBlock + 1;
    const double blockFrames = static_cast<double>(stepFrames_ * kStepsPerBlock);
    std::vector<double> energy(blocks);
    double window = 0.0;
    for (std::size_t i = 0; i < steps_.size(); ++i) {
        window += steps_[i];
        if (i >= kStepsPerBlock) {
            window -= steps_[i - kStepsPerBlock];
        }
        if (i + 1 >= kStepsPerBlock) {
            energy[i + 1 - kStepsPerBlock] = std::max(window, 0.0) / blockFrames;
        }
    }
    const auto gatedMean = [&energy](double gate) {
        double sum = 0.0;
        std::size_t count = 0;
        for (const double e : energy) {
            if (loudnessOf(e) > gate) {
                sum += e;
                ++count;
            }
        }
        return count == 0 ? 0.0 : sum / static_cast<double>(count);
    };
    const double aboveAbsolute = gatedMean(kAbsoluteGate);
    if (aboveAbsolute <= 0.0) {
        return -std::numeric_limits<double>::infinity();
    }
    const double relative = loudnessOf(aboveAbsolute) + kRelativeGate;
    return loudnessOf(gatedMean(std::max(relative, kAbsoluteGate)));
}

static_assert(detail::kTruePeakSpan == 12);

void TruePeakMeter::add(std::span<const float> interleaved) noexcept {
    // The history as the limiter's (detail::TruePeakHistory), in locals.
    float* const left = left_.data();
    float* const right = right_.data();
    std::size_t at = at_;
    f4::F4 most = f4::all(peak_);
    for (std::size_t i = 0; i + 1 < interleaved.size(); i += 2) {
        at = (at == 0 ? kSpan : at) - 1;
        left[at] = interleaved[i];
        left[at + kSpan] = interleaved[i];
        right[at] = interleaved[i + 1];
        right[at + kSpan] = interleaved[i + 1];
        f4::F4 l = f4::all(0.0f);
        f4::F4 r = f4::all(0.0f);
        for (std::size_t d = 0; d < kSpan; ++d) {
            const f4::F4 taps = f4::load(detail::kTruePeakTaps[d].data());
            l = l + (taps * f4::all(left[at + d]));
            r = r + (taps * f4::all(right[at + d]));
        }
        most = f4::larger(most, f4::larger(f4::magnitude(l), f4::magnitude(r)));
    }
    at_ = at;
    peak_ = f4::largest(most);
}

float TruePeakMeter::peak() const noexcept {
    // The last samples and the points after them come out of the
    // interpolator once kTruePeakFrames more have gone in: silence after
    // the end.
    TruePeakMeter ended = *this;
    const std::array<float, 2 * detail::kTruePeakFrames> silence{};
    ended.add(silence);
    return ended.peak_;
}

double peakGain(float peak, double targetDbfs) noexcept {
    if (!(peak > 0.0f)) {
        return 1.0;
    }
    return std::pow(10.0, targetDbfs / 20.0) / static_cast<double>(peak);
}

double loudnessGain(double loudness, float peak, double targetLufs, double ceilingDbfs) noexcept {
    if (!std::isfinite(loudness) || !(peak > 0.0f)) {
        return 1.0;
    }
    const double gain = std::pow(10.0, (targetLufs - loudness) / 20.0);
    return std::min(gain, peakGain(peak, ceilingDbfs));
}

} // namespace ghostnote::audio
