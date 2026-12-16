// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/delay_repeats.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <numbers>
#include <optional>
#include <span>

namespace ghostnote::core {

namespace {

using P = DelayParameter;

// The top of the high cut: there, none.
constexpr double kNoHighCut = 20000.0;

constexpr double decibels(double gain) noexcept {
    return gain > 0.0 ? 20.0 * std::log10(gain) : -std::numeric_limits<double>::infinity();
}

// The tangent the filters are warped by, of `frequency` held under the rate's
// Nyquist as the processor's cuts hold it (0.45 of the rate for the cut's
// own, a hair under half for what is asked).
double warped(double frequency, double rate, double most) noexcept {
    return std::tan(std::numbers::pi * std::min(frequency, most * rate) / rate);
}

} // namespace

double delaySeconds(std::span<const double> values, double secondsPerWhole) noexcept {
    const std::optional<Fraction> note =
        tempoSyncLength(static_cast<TempoSync>(values[P::kTimeNote]));
    const double seconds = note ? note->toDouble() * secondsPerWhole : values[P::kTime] / 1000.0;
    return std::clamp(seconds, kLeastDelaySeconds, kMostDelaySeconds);
}

double delayCutsDb(std::span<const double> values, double sampleRate, double frequency) noexcept {
    const double at = warped(frequency, sampleRate, 0.499);
    double gain = 1.0;
    if (values[P::kLowCut] > 0.0) {
        // A second-order high-pass: its half power at the cut.
        const double ratio = warped(values[P::kLowCut], sampleRate, 0.45) / at;
        gain *= 1.0 / std::sqrt(1.0 + std::pow(ratio, 4.0));
    }
    if (values[P::kHighCut] < kNoHighCut) {
        const double ratio = at / warped(values[P::kHighCut], sampleRate, 0.45);
        gain *= 1.0 / std::sqrt(1.0 + std::pow(ratio, 4.0));
    }
    return decibels(gain);
}

bool DelayRepeats::take(std::span<const double> values, double secondsPerWhole, double sampleRate) {
    const std::array<double, kDepends + 2> now{
        values[P::kTime], values[P::kTimeNote], values[P::kFeedback],
        values[P::kMode], values[P::kLowCut],   values[P::kHighCut],
        values[P::kMix],  secondsPerWhole,      sampleRate};
    if (primed_ && now == held_) {
        return false;
    }
    held_ = now;
    primed_ = true;
    seconds_ = delaySeconds(values, secondsPerWhole);
    feedback_ = values[P::kFeedback] / 100.0;
    pingPong_ = static_cast<DelayMode>(values[P::kMode]) == DelayMode::PingPong;
    lowCut_ = values[P::kLowCut] > 0.0;
    highCut_ = values[P::kHighCut] < kNoHighCut;
    const double mixDb = decibels(values[P::kMix] / 100.0);
    const double feedbackDb = decibels(feedback_);
    const double middle = delayCutsDb(values, sampleRate, kMiddleHz);
    const double highs = delayCutsDb(values, sampleRate, kHighsHz);
    const double lows = delayCutsDb(values, sampleRate, kLowsHz);
    count_ = 0;
    // Repeat n has been through the loop's cuts n times and its feedback
    // n - 1 times.
    for (std::size_t n = 1; n <= kMost; ++n) {
        const auto turns = static_cast<double>(n);
        const double loop = n == 1 ? 0.0 : (turns - 1.0) * feedbackDb;
        const DelayRepeat repeat{.seconds = turns * seconds_,
                                 .levelDb = mixDb + loop + (turns * middle),
                                 .highsDb = mixDb + loop + (turns * highs),
                                 .lowsDb = mixDb + loop + (turns * lows),
                                 .right = pingPong_ && n % 2 == 0};
        if (n > 1 &&
            (!std::isfinite(repeat.levelDb) || repeat.levelDb < repeats_[0].levelDb - kRangeDb)) {
            break;
        }
        repeats_[count_++] = repeat;
        if (!std::isfinite(repeat.levelDb)) {
            break;
        }
    }
    return true;
}

} // namespace ghostnote::core
