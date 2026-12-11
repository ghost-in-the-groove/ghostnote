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

constexpr double kAbsoluteGate = -70.0;     // LUFS
constexpr double kRelativeGate = -10.0;     // LU below the blocks above the absolute gate
constexpr std::size_t kStepsPerBlock = 4;   // 400 ms blocks every 100 ms
constexpr std::size_t kShortTermSteps = 30; // 3 s

// The interpolator's taps for its three phases between samples, oldest
// sample first, each in all four lanes: the phase at 0 is the sample itself,
// which the meter takes as it is.
struct PhaseTaps {
    alignas(16) std::array<float, 4> quarter;
    alignas(16) std::array<float, 4> half;
    alignas(16) std::array<float, 4> threeQuarters;
};
constexpr auto kBetween = [] {
    std::array<PhaseTaps, detail::kTruePeakSpan> rows{};
    for (std::size_t d = 0; d < detail::kTruePeakSpan; ++d) {
        const std::array<float, 4>& taps = detail::kTruePeakTaps[detail::kTruePeakSpan - 1 - d];
        for (std::size_t lane = 0; lane < 4; ++lane) {
            rows[d].quarter[lane] = taps[1];
            rows[d].half[lane] = taps[2];
            rows[d].threeQuarters[lane] = taps[3];
        }
    }
    return rows;
}();

// The frames the true-peak meter takes apart from their interleaving at once.
constexpr std::size_t kTruePeakRun = 64;

// The largest magnitude of the points between samples of `left` and `right`
// (oldest first) whose newest sample is one of samples `from` to `to - 1`,
// `to - from` a multiple of four, `from` at least kTruePeakSpan - 1: four
// points of a phase at once, each tap times four samples in a row, both
// channels in one pass so that their six sums run side by side.
float largestBetween(const float* left, const float* right, std::size_t from,
                     std::size_t to) noexcept {
    f4::F4 most = f4::all(0.0f);
    for (std::size_t n = from; n < to; n += 4) {
        const float* const l = left + n - (detail::kTruePeakSpan - 1);
        const float* const r = right + n - (detail::kTruePeakSpan - 1);
        f4::F4 lQuarter = f4::all(0.0f);
        f4::F4 lHalf = f4::all(0.0f);
        f4::F4 lThree = f4::all(0.0f);
        f4::F4 rQuarter = f4::all(0.0f);
        f4::F4 rHalf = f4::all(0.0f);
        f4::F4 rThree = f4::all(0.0f);
        for (std::size_t d = 0; d < detail::kTruePeakSpan; ++d) {
            const f4::F4 x = f4::loadu(l + d);
            const f4::F4 y = f4::loadu(r + d);
            const f4::F4 quarter = f4::load(kBetween[d].quarter.data());
            const f4::F4 half = f4::load(kBetween[d].half.data());
            const f4::F4 three = f4::load(kBetween[d].threeQuarters.data());
            lQuarter = lQuarter + (quarter * x);
            lHalf = lHalf + (half * x);
            lThree = lThree + (three * x);
            rQuarter = rQuarter + (quarter * y);
            rHalf = rHalf + (half * y);
            rThree = rThree + (three * y);
        }
        most =
            f4::larger(most, f4::larger(f4::larger(f4::magnitude(lQuarter), f4::magnitude(lHalf)),
                                        f4::magnitude(lThree)));
        most =
            f4::larger(most, f4::larger(f4::larger(f4::magnitude(rQuarter), f4::magnitude(rHalf)),
                                        f4::magnitude(rThree)));
    }
    return f4::largest(most);
}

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
    // The filters in locals for the run, up to the end of each 100 ms step
    // (ADR-0343: kept in registers so), the same sums in the same order.
    Channel left = left_;
    Channel right = right_;
    const std::size_t frames = interleaved.size() / 2;
    std::size_t at = 0;
    while (at < frames) {
        const std::size_t end = std::min(frames, at + (stepFrames_ - framesInStep_));
        double energy = stepEnergy_;
        for (std::size_t i = at; i < end; ++i) {
            const double l =
                left.highPass.process(left.shelf.process(static_cast<double>(interleaved[2 * i])));
            const double r = right.highPass.process(
                right.shelf.process(static_cast<double>(interleaved[(2 * i) + 1])));
            energy += (l * l) + (r * r);
        }
        framesInStep_ += end - at;
        at = end;
        if (framesInStep_ == stepFrames_) {
            steps_.push_back(energy);
            stepEnergy_ = 0.0;
            framesInStep_ = 0;
        } else {
            stepEnergy_ = energy;
        }
    }
    left_ = left;
    right_ = right;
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

double LoudnessMeter::momentary() const noexcept {
    return lastSteps(kStepsPerBlock);
}

double LoudnessMeter::shortTerm() const noexcept {
    return lastSteps(kShortTermSteps);
}

double LoudnessMeter::lastSteps(std::size_t count) const noexcept {
    if (steps_.size() < count) {
        return -std::numeric_limits<double>::infinity();
    }
    double energy = 0.0;
    for (std::size_t i = steps_.size() - count; i < steps_.size(); ++i) {
        energy += steps_[i];
    }
    return loudnessOf(std::max(energy, 0.0) / static_cast<double>(stepFrames_ * count));
}

static_assert(detail::kTruePeakSpan == 12);

void TruePeakMeter::add(std::span<const float> interleaved) noexcept {
    constexpr std::size_t kBefore = kSpan - 1;
    // Each channel's samples apart, after the ones held from before.
    std::array<float, kHeld + kTruePeakRun> left{};
    std::array<float, kHeld + kTruePeakRun> right{};
    std::ranges::copy(left_, left.begin());
    std::ranges::copy(right_, right.begin());
    std::size_t held = kBefore + waiting_;
    float peak = peak_;
    const std::size_t frames = interleaved.size() / 2;
    for (std::size_t from = 0; from < frames;) {
        const std::size_t count = std::min(kTruePeakRun, frames - from);
        for (std::size_t i = 0; i < count; ++i) {
            const float l = interleaved[2 * (from + i)];
            const float r = interleaved[(2 * (from + i)) + 1];
            left[held + i] = l;
            right[held + i] = r;
            peak = std::max(peak, std::max(std::abs(l), std::abs(r)));
        }
        from += count;
        const std::size_t end = held + count;
        // The points whose newest sample is new, four frames at a time; the
        // rest wait for more.
        const std::size_t done = kBefore + ((end - kBefore) / 4 * 4);
        peak = std::max(peak, largestBetween(left.data(), right.data(), kBefore, done));
        held = kBefore + (end - done);
        std::copy(left.begin() + static_cast<std::ptrdiff_t>(done - kBefore),
                  left.begin() + static_cast<std::ptrdiff_t>(end), left.begin());
        std::copy(right.begin() + static_cast<std::ptrdiff_t>(done - kBefore),
                  right.begin() + static_cast<std::ptrdiff_t>(end), right.begin());
    }
    std::copy_n(left.begin(), kHeld, left_.begin());
    std::copy_n(right.begin(), kHeld, right_.begin());
    waiting_ = held - kBefore;
    peak_ = peak;
}

float TruePeakMeter::peak() const noexcept {
    // The last samples and the points after them come out of the
    // interpolator once kTruePeakFrames more have gone in, and the frames
    // waiting once there are four: silence after the end.
    TruePeakMeter ended = *this;
    const std::array<float, 2 * (detail::kTruePeakFrames + 3)> silence{};
    const std::size_t after =
        detail::kTruePeakFrames + ((4 - ((waiting_ + detail::kTruePeakFrames) % 4)) % 4);
    ended.add(std::span(silence).first(2 * after));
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
