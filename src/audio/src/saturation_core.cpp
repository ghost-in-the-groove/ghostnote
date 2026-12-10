// SPDX-License-Identifier: AGPL-3.0-or-later
#include "saturation_core.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <span>

namespace ghostnote::audio::detail {

namespace {

constexpr double kTwoPi = 2.0 * std::numbers::pi;
constexpr double kTinyState = 1e-20; // below this a filter's memory is silence
constexpr double kQuiet = 1e-5;      // -100 dB: a tail's end
constexpr double kBumpQ = 0.9;       // the head bump's width
constexpr std::size_t kGrid = Oversampler::kPiece;
// The dynamics (ADR-0425): the level followed as a peak rising in 3 ms and
// falling in 120 ms; the makeup for the drive it asks for estimated from 16
// points of a sine at each grid point.
constexpr double kLevelRise = 0.003;
constexpr double kLevelFall = 0.120;
constexpr int kDynamicsPoints = 16;
constexpr double kFloorDb = -120.0;
// The highest a wet cut may sit, as a share of the top rate; the lowest
// frequency a low cut's ringing is counted at.
constexpr double kHighestCut = 0.45;
constexpr double kLowestCut = 10.0;
// The correction of the shaper's roll-off: the taps -a, 1 + 2a, -a.
constexpr float kLiftSide = 0.125f;
constexpr float kLift = 1.0f + (2.0f * kLiftSide);

// The first-order section of the analog (n1 s + n0) / (d1 s + d0), by the
// bilinear transform with `k` (2 times the rate, or prewarped).
FirstOrder bilinear(double n1, double n0, double d1, double d0, double k) noexcept {
    const double a0 = (d1 * k) + d0;
    return {.b0 = ((n1 * k) + n0) / a0, .b1 = (n0 - (n1 * k)) / a0, .a1 = (d0 - (d1 * k)) / a0};
}

// A first-order shelf of `gain` at corner `frequency`, and its inverse: low
// shelf (s + g w) / (s + w), high shelf (g s + w) / (s + w), prewarped at
// the corner. The inverse is the transform of the inverse, so the two undo
// each other exactly but for rounding.
struct Shelves {
    FirstOrder before;
    FirstOrder after;
};

Shelves shelf(bool low, double gain, double frequency, double rate) noexcept {
    const double w = kTwoPi * frequency;
    const double k = w / std::tan(w / (2.0 * rate));
    const double n1 = low ? 1.0 : gain;
    const double n0 = low ? gain * w : w;
    return {.before = bilinear(n1, n0, 1.0, w, k), .after = bilinear(1.0, w, n1, n0, k)};
}

// The tone's tilt at `rate`: a first-order shelf rising `tone` times
// 2 kToneDb from the lows to the highs, 0 dB at kTonePivot.
FirstOrder tilt(double tone, double rate) noexcept {
    const double t = std::pow(10.0, tone * 2.0 * kToneDb / 20.0);
    // (t s + w) / (s + w) / sqrt t: sqrt(1/t) below, sqrt t above, 1 about
    // w / sqrt t, which is put at the pivot.
    const double w = kTwoPi * std::min(kTonePivot * std::sqrt(t), 0.45 * rate);
    const double k = 2.0 * rate;
    const double scale = 1.0 / std::sqrt(t);
    return bilinear(t * scale, w * scale, 1.0, w, k);
}

// The frames, at `rate` over `base` (the base rate), a pole of `radius`
// takes to fall 100 dB.
double decay(double radius, double rate, double base) noexcept {
    const double r = std::abs(radius);
    if (r < 1e-12) {
        return 1.0;
    }
    if (r >= 1.0) {
        return 0.0;
    }
    return (std::log(kQuiet) / std::log(r)) * base / rate;
}

double softAt(double x) noexcept {
    return x / std::sqrt(1.0 + (x * x));
}

double curveOf(Curve curve, double x) noexcept {
    switch (curve) {
    case Curve::Soft:
        return softAt(x);
    case Curve::Hard:
        return std::clamp(x, -1.0, 1.0);
    case Curve::Fold:
        return std::sin(x);
    case Curve::Steps:
        return roundedStep(x);
    }
    return x;
}

template <class T>
void flushed(T& value) noexcept {
    if (std::abs(value) < static_cast<T>(kTinyState)) {
        value = T{};
    }
}

} // namespace

double matchedMakeup(Curve curve, double drive, double bias, int points) noexcept {
    // The RMS of the curve's output, its mean taken off (as the DC blocker
    // does), against the input's, for one period of a sine.
    const double rest = curveOf(curve, bias);
    const double count = static_cast<double>(points);
    double sum = 0.0;
    double squares = 0.0;
    for (int i = 0; i < points; ++i) {
        const double x = kMatchedLevel * std::sin(kTwoPi * static_cast<double>(i) / count);
        const double y = curveOf(curve, (drive * x) + bias) - rest;
        sum += y;
        squares += y * y;
    }
    const double mean = sum / count;
    const double out = std::sqrt(std::max(0.0, (squares / count) - (mean * mean)));
    const double in = kMatchedLevel / std::numbers::sqrt2;
    return out > 1e-9 ? in / out : 1.0;
}

double makeupAt(const SaturationSettings& settings, double drive, int points) noexcept {
    double makeup = settings.makeup;
    if (settings.matched) {
        makeup = matchedMakeup(settings.curve, drive, settings.bias, points);
    } else if (settings.perDrive) {
        makeup = 1.0 / drive;
    } else {
        return makeup;
    }
    if (settings.mostMakeup > 0.0) {
        makeup = std::min(makeup, settings.mostMakeup);
    }
    if (settings.mostLift > 0.0) {
        makeup = std::min(makeup, settings.mostLift / drive);
    }
    return makeup;
}

void SaturationCore::Glide::go(double target, std::size_t frames) noexcept {
    // Where it stands now: a glide under way goes on from there.
    if (frames == 0 || target == now) {
        now = to = target;
        step = 0.0;
        left = 0;
        return;
    }
    to = target;
    left = frames;
    step = (target - now) / static_cast<double>(frames);
}

void SaturationCore::Glide::advance(std::size_t frames) noexcept {
    if (left == 0) {
        return;
    }
    if (frames >= left) {
        now = to;
        left = 0;
        step = 0.0;
        return;
    }
    now += step * static_cast<double>(frames);
    left -= frames;
}

SaturationCore::SaturationCore(double sampleRate, std::size_t mostFactor)
    : rate_(sampleRate), oversampler_(sampleRate, 2, mostFactor) {
    SaturationSettings first;
    first.factor = std::min<std::size_t>(2, mostFactor);
    settings_.factor = 0; // so that set() takes every setting
    set(first, 0);
}

void SaturationCore::set(const SaturationSettings& settings, std::size_t glide) noexcept {
    const bool followed = followsLevel();
    const bool newFactor = settings.factor != settings_.factor;
    const bool newRest = settings.curve != settings_.curve || settings.bias != settings_.bias;
    const auto shift = static_cast<float>(settings.bias - settings_.bias);
    settings_ = settings;
    if (newFactor) {
        oversampler_.setFactor(settings.factor);
        settings_.factor = oversampler_.factor();
        glide = 0;
    }
    if (newRest) {
        offset_ = Shaper::at(settings.curve, static_cast<float>(settings.bias),
                             static_cast<float>(settings.bias));
        for (Channel& channel : channels_) {
            channel.shaper.shift(shift);
            channel.shaper.setCurve(settings.curve);
        }
    }
    for (Channel& channel : channels_) {
        channel.shaper.setAntialiased(settings.antialiased);
    }
    design();
    const std::size_t high = glide * settings_.factor;
    drive_.go(settings.drive, high);
    wet_.go(settings.mix * settings.makeup, high);
    dry_.go(1.0 - settings.mix, high);
    output_.go(settings.output, glide);
    const double top = rate_ * static_cast<double>(settings_.factor);
    const FirstOrder tone = tilt(settings.tone, top);
    tone_[0].go(tone.b0, high);
    tone_[1].go(tone.b1, high);
    tone_[2].go(tone.a1, high);
    // The wet cuts glide in from where they cut nothing and out to there
    // before they stop: the low cut from 0 Hz, where it passes everything
    // from a reset state, the high cut from the highest it may sit, its
    // state started on the sound it first hears. A glide of 0 (the first
    // values, a seek) sets them at once.
    const double topTan = std::tan(std::numbers::pi * kHighestCut);
    const auto cutTan = [&](double frequency) {
        return std::tan(std::numbers::pi * std::min(frequency, kHighestCut * top) / top);
    };
    const std::size_t cutGlide = glide == 0 ? 0 : std::max<std::size_t>(high, kGrid);
    if (settings.wetLowCut > 0.0) {
        if (!lowCutOn_) {
            lowCutOn_ = true;
            lowTan_.go(0.0, 0);
            for (Channel& channel : channels_) {
                channel.wetLow = {};
            }
        }
        lowTan_.go(cutTan(settings.wetLowCut), cutGlide);
        lowCutHz_ = settings.wetLowCut;
    } else if (lowCutOn_) {
        lowTan_.go(0.0, cutGlide);
    }
    if (settings.wetHighCut > 0.0) {
        if (!highCutOn_) {
            highCutOn_ = true;
            highTan_.go(topTan, 0);
            for (Channel& channel : channels_) {
                channel.wetHigh = {};
                channel.primeHigh = true;
            }
        }
        highTan_.go(cutTan(settings.wetHighCut), cutGlide);
        highCutHz_ = settings.wetHighCut;
    } else if (highCutOn_) {
        highTan_.go(topTan, cutGlide);
    }
    settleCuts();
    // The cuts' ringing, at the last frequency each was set to: gliding out,
    // they ring as they did.
    if (lowCutOn_) {
        tail_ += crossoverTail(std::max(kLowestCut, lowCutHz_), rate_);
    }
    if (highCutOn_) {
        tail_ += crossoverTail(highCutHz_, rate_);
    }
    // The dynamics: the level followed afresh when they turn on, from the
    // reference, where they leave the drive as it is set.
    if (settings.dynamics != 0.0) {
        if (!followed) {
            level_ = kDynamicsLevel;
        }
        levelRise_ = 1.0 - std::exp(-1.0 / (kLevelRise * top));
        levelFall_ = 1.0 - std::exp(-1.0 / (kLevelFall * top));
        baseMakeup_ = makeupAt(settings_, settings_.drive, kDynamicsPoints);
    }
    if (newFactor) {
        reset();
    }
}

void SaturationCore::design() noexcept {
    const double high = rate_ * static_cast<double>(settings_.factor);
    lowCut_ = settings_.lowCut > 0.0;
    const double cut = 1.0 / (1.0 + (kTwoPi * settings_.lowCut / rate_));
    emphasis_ = settings_.lowShelf != 1.0 || settings_.highShelf != 1.0;
    const Shelves low = shelf(true, settings_.lowShelf, kLowShelf, rate_);
    const Shelves highShelf = shelf(false, settings_.highShelf, kHighShelf, rate_);
    dcPass_ = settings_.dcCut > 0.0
                  ? static_cast<float>(1.0 / (1.0 + (kTwoPi * settings_.dcCut / high)))
                  : 1.0f;
    lossPass_ = settings_.highLoss > 0.0
                    ? static_cast<float>(1.0 - std::exp(-kTwoPi * settings_.highLoss / high))
                    : 0.0f;
    bump_ = settings_.bumpGain != 1.0;
    // A peaking bell (Bristow-Johnson's) at the top rate.
    const double a = std::sqrt(settings_.bumpGain);
    const double w0 = kTwoPi * settings_.bumpFrequency / high;
    const double alpha = std::sin(w0) / (2.0 * kBumpQ);
    const double a0 = 1.0 + (alpha / a);
    for (Channel& channel : channels_) {
        channel.lowCut.b0 = cut;
        channel.lowCut.b1 = -cut;
        channel.lowCut.a1 = -cut;
        channel.emphasis[0].b0 = low.before.b0;
        channel.emphasis[0].b1 = low.before.b1;
        channel.emphasis[0].a1 = low.before.a1;
        channel.emphasis[1].b0 = highShelf.before.b0;
        channel.emphasis[1].b1 = highShelf.before.b1;
        channel.emphasis[1].a1 = highShelf.before.a1;
        channel.deemphasis[0].b0 = low.after.b0;
        channel.deemphasis[0].b1 = low.after.b1;
        channel.deemphasis[0].a1 = low.after.a1;
        channel.deemphasis[1].b0 = highShelf.after.b0;
        channel.deemphasis[1].b1 = highShelf.after.b1;
        channel.deemphasis[1].a1 = highShelf.after.a1;
        channel.bump.b0 = (1.0 + (alpha * a)) / a0;
        channel.bump.b1 = -2.0 * std::cos(w0) / a0;
        channel.bump.b2 = (1.0 - (alpha * a)) / a0;
        channel.bump.a1 = channel.bump.b1;
        channel.bump.a2 = (1.0 - (alpha / a)) / a0;
    }
    // The tail: each filter's slowest pole falling 100 dB, one after another.
    double tail = oversampler_.tail() + latency() + 2.0;
    if (lowCut_) {
        tail += decay(cut, rate_, rate_);
    }
    if (emphasis_) {
        tail += decay(low.before.a1, rate_, rate_) + decay(low.after.a1, rate_, rate_);
        tail += decay(highShelf.before.a1, rate_, rate_) + decay(highShelf.after.a1, rate_, rate_);
    }
    tail += decay(static_cast<double>(dcPass_), high, rate_);
    if (lossPass_ > 0.0f) {
        tail += settings_.highLossPoles * decay(1.0 - static_cast<double>(lossPass_), high, rate_);
    }
    if (bump_) {
        tail += decay(std::sqrt(std::abs(channels_[0].bump.a2)), high, rate_);
    }
    tail += decay(tilt(settings_.tone, high).a1, high, rate_);
    tail_ = static_cast<std::int64_t>(std::ceil(tail));
}

void SaturationCore::reset() noexcept {
    oversampler_.reset();
    const auto rest = static_cast<float>(settings_.bias);
    for (Channel& channel : channels_) {
        channel.lowCut.clear();
        for (FirstOrder& section : channel.emphasis) {
            section.clear();
        }
        for (FirstOrder& section : channel.deemphasis) {
            section.clear();
        }
        channel.shaper.reset(rest);
        channel.dryBefore = 0.0f;
        channel.mixed.fill(0.0f);
        channel.dcIn = channel.dcOut = 0.0f;
        channel.loss.fill(0.0f);
        channel.bump.clear();
        channel.toneIn = channel.toneOut = 0.0;
        channel.wetLow = {};
        channel.wetHigh = {};
        channel.primeHigh = highCutOn_;
    }
    sinceFlush_ = 0;
    level_ = kDynamicsLevel;
    gainFrom_ = gainTo_ = 1.0;
    makeupFrom_ = makeupTo_ = 1.0;
}

double SaturationCore::latency() const noexcept {
    // The shaper's mean of two samples lags half a sample at the top rate.
    // The shaper's mean of two samples lags half a sample at the top rate,
    // and the roll-off's correction one more.
    return oversampler_.latency() + (1.5 / static_cast<double>(settings_.factor));
}

double SaturationCore::curve(const SaturationSettings& settings, double x) noexcept {
    const double rest = curveOf(settings.curve, settings.bias);
    const double wet =
        settings.makeup * (curveOf(settings.curve, (settings.drive * x) + settings.bias) - rest);
    return settings.output * ((settings.mix * wet) + ((1.0 - settings.mix) * x));
}

template <bool kExtras>
void SaturationCore::shape(Channel& channel, std::span<float> frames) noexcept {
    const auto bias = static_cast<float>(settings_.bias);
    const float offset = offset_;
    const float dcPass = dcPass_;
    const float lossPass = lossPass_;
    const bool twoPoles = settings_.highLossPoles > 1;
    const bool tone = settings_.tone != 0.0 || tone_[0].moving();
    const bool moving = drive_.moving() || wet_.moving() || dry_.moving();
    auto drive = static_cast<float>(drive_.to);
    auto wet = static_cast<float>(wet_.to);
    auto dry = static_cast<float>(dry_.to);
    // The channel's memory in locals, so that the compiler keeps it in
    // registers.
    float dryBefore = channel.dryBefore;
    float mixed0 = channel.mixed[0];
    float mixed1 = channel.mixed[1];
    float dcIn = channel.dcIn;
    float dcOut = channel.dcOut;
    float loss0 = channel.loss[0];
    float loss1 = channel.loss[1];
    double toneIn = channel.toneIn;
    double toneOut = channel.toneOut;
    // The extras (ADR-0425): the cuts' coefficients, and where in the grid's
    // piece the dynamics' factors stand.
    [[maybe_unused]] const bool lowOn = lowCutOn_;
    [[maybe_unused]] const bool highOn = highCutOn_;
    [[maybe_unused]] const bool cutsMoving = lowTan_.moving() || highTan_.moving();
    [[maybe_unused]] Cut lowCut = Cut::at(lowTan_.to);
    [[maybe_unused]] Cut highCut = Cut::at(highTan_.to);
    [[maybe_unused]] const bool follows = followsLevel();
    [[maybe_unused]] const double span = static_cast<double>(kGrid * settings_.factor);
    [[maybe_unused]] const double start = static_cast<double>(sinceFlush_ * settings_.factor);
    for (std::size_t i = 0; i < frames.size(); ++i) {
        if (moving) {
            drive = static_cast<float>(drive_.at(i));
            wet = static_cast<float>(wet_.at(i));
            dry = static_cast<float>(dry_.at(i));
        }
        float u = frames[i];
        // The dry, half a sample late as the shaper is.
        const float late = 0.5f * (u + dryBefore);
        dryBefore = u;
        float gain = drive;
        float share = wet;
        if constexpr (kExtras) {
            if (cutsMoving) {
                lowCut = Cut::at(lowTan_.at(i));
                highCut = Cut::at(highTan_.at(i));
            }
            if (lowOn) {
                u = channel.wetLow.high(lowCut, u);
            }
            if (follows) {
                const double t = (start + static_cast<double>(i + 1)) / span;
                gain *= static_cast<float>(gainFrom_ + ((gainTo_ - gainFrom_) * t));
                share *= static_cast<float>(makeupFrom_ + ((makeupTo_ - makeupFrom_) * t));
            }
        }
        const float shaped = channel.shaper.run((gain * u) + bias) - offset;
        // The DC blocker: y = p (y' + x - x').
        float y = dcPass * (dcOut + shaped - dcIn);
        dcIn = shaped;
        dcOut = y;
        if (lossPass > 0.0f) {
            loss0 += lossPass * (y - loss0);
            y = loss0;
            if (twoPoles) {
                loss1 += lossPass * (y - loss1);
                y = loss1;
            }
        }
        if (bump_) {
            y = static_cast<float>(channel.bump.run(static_cast<double>(y)));
        }
        if (tone) {
            const double t = (tone_[0].at(i) * static_cast<double>(y)) + (tone_[1].at(i) * toneIn) -
                             (tone_[2].at(i) * toneOut);
            toneIn = static_cast<double>(y);
            toneOut = t;
            y = static_cast<float>(t);
        }
        if constexpr (kExtras) {
            if (highOn) {
                if (channel.primeHigh) {
                    // As if it had always heard this sample: no dip.
                    channel.wetHigh.ic1 = 0.0f;
                    channel.wetHigh.ic2 = y;
                    channel.primeHigh = false;
                }
                y = channel.wetHigh.low(highCut, y);
            }
        }
        // The mean of two samples rolls the highs off as cos(w / 2): a short
        // symmetric filter, 1 + 2a - 2a cos w with a = 1/8, gives most of it
        // back below 20 kHz, a sample later.
        const float mixed = (share * y) + (dry * late);
        frames[i] = (kLift * mixed1) - (kLiftSide * (mixed0 + mixed));
        mixed0 = mixed1;
        mixed1 = mixed;
    }
    channel.dryBefore = dryBefore;
    channel.mixed = {mixed0, mixed1};
    channel.dcIn = dcIn;
    channel.dcOut = dcOut;
    channel.loss = {loss0, loss1};
    channel.toneIn = toneIn;
    channel.toneOut = toneOut;
}

void SaturationCore::process(std::span<float> left, std::span<float> right) noexcept {
    const bool stereo = !right.empty();
    const std::size_t channels = stereo ? 2 : 1;
    // Before the rate goes up: the low cut and the emphasis.
    if (lowCut_ || emphasis_) {
        for (std::size_t c = 0; c < channels; ++c) {
            Channel& channel = channels_[c];
            for (float& sample : c == 0 ? left : right) {
                auto x = static_cast<double>(sample);
                if (lowCut_) {
                    x = channel.lowCut.run(x);
                }
                if (emphasis_) {
                    x = channel.emphasis[1].run(channel.emphasis[0].run(x));
                }
                sample = static_cast<float>(x);
            }
        }
    }
    oversampler_.process(left, right, [&](std::span<float> l, std::span<float> r) {
        if (extras()) {
            if (settings_.dynamics != 0.0) {
                follow(l, r);
            }
            shape<true>(channels_[0], l);
            if (!r.empty()) {
                shape<true>(channels_[1], r);
            }
        } else {
            shape<false>(channels_[0], l);
            if (!r.empty()) {
                shape<false>(channels_[1], r);
            }
        }
        const std::size_t high = l.size();
        drive_.advance(high);
        wet_.advance(high);
        dry_.advance(high);
        for (Glide& glide : tone_) {
            glide.advance(high);
        }
        lowTan_.advance(high);
        highTan_.advance(high);
        settleCuts();
        sinceFlush_ += high / settings_.factor;
        if (sinceFlush_ >= kGrid) {
            sinceFlush_ = 0;
            if (followsLevel()) {
                aim();
            }
            flush();
        }
    });
    // Back at the rate: the emphasis undone, then the output.
    for (std::size_t c = 0; c < channels; ++c) {
        Channel& channel = channels_[c];
        const std::span<float> frames = c == 0 ? left : right;
        if (emphasis_) {
            for (float& sample : frames) {
                sample = static_cast<float>(channel.deemphasis[1].run(
                    channel.deemphasis[0].run(static_cast<double>(sample))));
            }
        }
        if (output_.moving()) {
            for (std::size_t i = 0; i < frames.size(); ++i) {
                frames[i] *= static_cast<float>(output_.at(i));
            }
        } else if (output_.to != 1.0) {
            const auto gain = static_cast<float>(output_.to);
            for (float& sample : frames) {
                sample *= gain;
            }
        }
    }
    output_.advance(left.size());
}

void SaturationCore::settleCuts() noexcept {
    // A cut asked off stops once it has glided to where it cuts nothing.
    if (lowCutOn_ && settings_.wetLowCut <= 0.0 && !lowTan_.moving()) {
        lowCutOn_ = false;
    }
    if (highCutOn_ && settings_.wetHighCut <= 0.0 && !highTan_.moving()) {
        highCutOn_ = false;
    }
}

void SaturationCore::follow(std::span<const float> left, std::span<const float> right) noexcept {
    // The louder side's peak, rising fast and falling slowly.
    double level = level_;
    const double rise = levelRise_;
    const double fall = levelFall_;
    for (std::size_t i = 0; i < left.size(); ++i) {
        float peak = std::abs(left[i]);
        if (!right.empty()) {
            peak = std::max(peak, std::abs(right[i]));
        }
        const auto x = static_cast<double>(peak);
        level += (x > level ? rise : fall) * (x - level);
    }
    level_ = level < kTinyState ? 0.0 : level;
}

void SaturationCore::aim() noexcept {
    gainFrom_ = gainTo_;
    makeupFrom_ = makeupTo_;
    if (settings_.dynamics == 0.0) {
        // Back to the drive set, over the next piece.
        gainTo_ = 1.0;
        makeupTo_ = 1.0;
        return;
    }
    const double levelDb = level_ > 0.0 ? std::max(kFloorDb, 20.0 * std::log10(level_)) : kFloorDb;
    const double referenceDb = 20.0 * std::log10(kDynamicsLevel);
    const double shiftDb =
        std::clamp(settings_.dynamics * (levelDb - referenceDb), -kMostDynamicsDb, kMostDynamicsDb);
    gainTo_ = std::pow(10.0, shiftDb / 20.0);
    makeupTo_ = makeupAt(settings_, settings_.drive * gainTo_, kDynamicsPoints) / baseMakeup_;
}

void SaturationCore::flush() noexcept {
    for (Channel& channel : channels_) {
        flushed(channel.lowCut.x1);
        flushed(channel.lowCut.y1);
        for (FirstOrder& section : channel.emphasis) {
            flushed(section.x1);
            flushed(section.y1);
        }
        for (FirstOrder& section : channel.deemphasis) {
            flushed(section.x1);
            flushed(section.y1);
        }
        flushed(channel.dryBefore);
        flushed(channel.mixed[0]);
        flushed(channel.mixed[1]);
        flushed(channel.dcIn);
        flushed(channel.dcOut);
        flushed(channel.loss[0]);
        flushed(channel.loss[1]);
        flushed(channel.bump.s1);
        flushed(channel.bump.s2);
        flushed(channel.toneIn);
        flushed(channel.toneOut);
    }
}

} // namespace ghostnote::audio::detail
