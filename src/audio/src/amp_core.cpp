// SPDX-License-Identifier: AGPL-3.0-or-later
#include "amp_core.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>

namespace ghostnote::audio::detail {

namespace {

constexpr double kTwoPi = 2.0 * std::numbers::pi;
constexpr double kTiny = 1e-20;
constexpr double kQuiet = 1e-5;
constexpr std::size_t kGrid = 64; // frames between flushes
constexpr std::size_t kStep = 32; // frames between a glide's redesigns

// The stack's components (Yeh and Smith's values for the network): the
// treble, bass and middle pots, the slope resistor, and the three capacitors.
constexpr double kR1 = 250e3;
constexpr double kR2 = 1e6;
constexpr double kR3 = 25e3;
constexpr double kR4 = 56e3;
constexpr double kC1 = 250e-12;
constexpr double kC2 = 20e-9;
constexpr double kC3 = 20e-9;

// The stack's polynomials B(s) = b1 s + b2 s^2 + b3 s^3 over
// A(s) = 1 + a1 s + a2 s^2 + a3 s^3, from the published equations, for the
// treble `t`, the bass `l` and the middle `m`.
struct Analog {
    std::array<double, 4> b{};
    std::array<double, 4> a{};
};

Analog analog(const ToneStackKnobs& knobs) noexcept {
    const double t = knobs.treble;
    const double l = knobs.bass;
    const double m = knobs.middle;
    Analog out;
    out.b[1] = (t * kC1 * kR1) + (m * kC3 * kR3) + (l * ((kC1 * kR2) + (kC2 * kR2))) +
               ((kC1 * kR3) + (kC2 * kR3));
    out.b[2] = (t * ((kC1 * kC2 * kR1 * kR4) + (kC1 * kC3 * kR1 * kR4))) -
               (m * m * ((kC1 * kC3 * kR3 * kR3) + (kC2 * kC3 * kR3 * kR3))) +
               (m * ((kC1 * kC3 * kR1 * kR3) + (kC1 * kC3 * kR3 * kR3) + (kC2 * kC3 * kR3 * kR3))) +
               (l * ((kC1 * kC2 * kR1 * kR2) + (kC1 * kC2 * kR2 * kR4) + (kC1 * kC3 * kR2 * kR4))) +
               (l * m * ((kC1 * kC3 * kR2 * kR3) + (kC2 * kC3 * kR2 * kR3))) +
               ((kC1 * kC2 * kR1 * kR3) + (kC1 * kC2 * kR3 * kR4) + (kC1 * kC3 * kR3 * kR4));
    const double c123 = kC1 * kC2 * kC3;
    out.b[3] = (l * m * c123 * ((kR1 * kR2 * kR3) + (kR2 * kR3 * kR4))) -
               (m * m * c123 * ((kR1 * kR3 * kR3) + (kR3 * kR3 * kR4))) +
               (m * c123 * ((kR1 * kR3 * kR3) + (kR3 * kR3 * kR4))) + (t * c123 * kR1 * kR3 * kR4) -
               (t * m * c123 * kR1 * kR3 * kR4) + (t * l * c123 * kR1 * kR2 * kR4);
    out.a[0] = 1.0;
    out.a[1] = (kC1 * kR1) + (kC1 * kR3) + (kC2 * kR3) + (kC2 * kR4) + (kC3 * kR4) +
               (m * kC3 * kR3) + (l * ((kC1 * kR2) + (kC2 * kR2)));
    out.a[2] = (m * ((kC1 * kC3 * kR1 * kR3) - (kC2 * kC3 * kR3 * kR4) + (kC1 * kC3 * kR3 * kR3) +
                     (kC2 * kC3 * kR3 * kR3))) +
               (l * m * ((kC1 * kC3 * kR2 * kR3) + (kC2 * kC3 * kR2 * kR3))) -
               (m * m * ((kC1 * kC3 * kR3 * kR3) + (kC2 * kC3 * kR3 * kR3))) +
               (l * ((kC1 * kC2 * kR2 * kR4) + (kC1 * kC2 * kR1 * kR2) + (kC1 * kC3 * kR2 * kR4) +
                     (kC2 * kC3 * kR2 * kR4))) +
               ((kC1 * kC2 * kR1 * kR4) + (kC1 * kC3 * kR1 * kR4) + (kC1 * kC2 * kR3 * kR4) +
                (kC1 * kC2 * kR1 * kR3) + (kC1 * kC3 * kR3 * kR4) + (kC2 * kC3 * kR3 * kR4));
    out.a[3] = (l * m * c123 * ((kR1 * kR2 * kR3) + (kR2 * kR3 * kR4))) -
               (m * m * c123 * ((kR1 * kR3 * kR3) + (kR3 * kR3 * kR4))) +
               (m * c123 * ((kR3 * kR3 * kR4) + (kR1 * kR3 * kR3) - (kR1 * kR3 * kR4))) +
               (l * c123 * kR1 * kR2 * kR4) + (c123 * kR1 * kR3 * kR4);
    return out;
}

double gainOf(double db) noexcept {
    return std::pow(10.0, db / 20.0);
}

// How a voicing drives its stages: for the gain knob at 0 and at 1, the
// stage's gain in dB.
struct StageVoicing {
    Curve curve = Curve::Soft;
    double bias = 0.0;
    double lowDb = 0.0;
    double highDb = 0.0;
};
struct Voicing {
    std::size_t count = 2;
    std::array<StageVoicing, 3> stages{};
    double inputCut = 40.0;
    double coupling = 40.0;
    double rolloff = 9000.0;
    double presenceFrequency = 3500.0;
    // What brings the voicing's output to the level it was given at the rig's
    // reference input (ADR-0410, section 12), measured on a guitar after its probe.
    double makeup = 1.0;
};

constexpr std::array<Voicing, 3> kVoicings{{
    // Clean: two soft stages, a little bias, bright and open.
    {.count = 2,
     .stages = {{{Curve::Soft, 0.15, 3.0, 21.0}, {Curve::Soft, 0.10, 0.0, 6.0}, {}}},
     .inputCut = 40.0,
     .coupling = 40.0,
     .rolloff = 9000.0,
     .presenceFrequency = 3500.0,
     .makeup = 1.2},
    // Crunch: two stages pushed into each other.
    {.count = 2,
     .stages = {{{Curve::Soft, 0.25, 12.0, 36.0}, {Curve::Soft, 0.10, 6.0, 18.0}, {}}},
     .inputCut = 90.0,
     .coupling = 90.0,
     .rolloff = 7000.0,
     .presenceFrequency = 3000.0,
     .makeup = 0.43},
    // Lead: three stages, the last hard; the lows cut tighter, the top lower.
    {.count = 3,
     .stages = {{{Curve::Soft, 0.20, 18.0, 42.0},
                 {Curve::Soft, 0.10, 12.0, 24.0},
                 {Curve::Hard, 0.05, 6.0, 12.0}}},
     .inputCut = 150.0,
     .coupling = 120.0,
     .rolloff = 6000.0,
     .presenceFrequency = 2500.0,
     .makeup = 0.28},
}};

constexpr double kMostPresenceDb = 9.0;
// What the stage levels and the tone stack leave, brought to a guitar's level by the
// master.
constexpr double kStackMakeup = 0.6;

template <class T>
void flushed(T& value) noexcept {
    if (std::abs(value) < static_cast<T>(kTiny)) {
        value = T{};
    }
}

// The polynomial coefficients in z^-1 of c^k (1 - z^-1)^k (1 + z^-1)^(3 - k).
std::array<double, 4> bilinearTerm(std::size_t k, double c) noexcept {
    std::array<double, 4> p{1.0, 0.0, 0.0, 0.0};
    const auto times = [&p](double x0, double x1) {
        std::array<double, 4> q{};
        for (std::size_t i = 0; i < 4; ++i) {
            q[i] += p[i] * x0;
            if (i + 1 < 4) {
                q[i + 1] += p[i] * x1;
            }
        }
        p = q;
    };
    for (std::size_t i = 0; i < k; ++i) {
        times(1.0, -1.0);
    }
    for (std::size_t i = k; i < 3; ++i) {
        times(1.0, 1.0);
    }
    const double scale = std::pow(c, static_cast<double>(k));
    for (double& v : p) {
        v *= scale;
    }
    return p;
}

} // namespace

ToneStackKnobs toneStackKnobs(double bass, double middle, double treble) noexcept {
    ToneStackKnobs knobs;
    knobs.treble = std::clamp(treble / 100.0, 0.0, 1.0);
    knobs.middle = std::clamp(middle / 100.0, 0.0, 1.0);
    // A logarithmic pot: 0 at the bottom, 1 at the top, the middle at 0.03.
    const double x = std::clamp(bass / 100.0, 0.0, 1.0);
    knobs.bass = x <= 0.0 ? 0.0 : std::pow(10.0, 3.0 * (x - 1.0));
    return knobs;
}

std::complex<double> toneStackAnalog(const ToneStackKnobs& knobs, double frequency) noexcept {
    const Analog stack = analog(knobs);
    const std::complex<double> s(0.0, kTwoPi * frequency);
    const auto poly = [&s](const std::array<double, 4>& c) {
        return c[0] + (s * (c[1] + (s * (c[2] + (s * c[3])))));
    };
    return poly(stack.b) / poly(stack.a);
}

ToneStackFilter toneStackFilter(const ToneStackKnobs& knobs, double rate) noexcept {
    const Analog stack = analog(knobs);
    const double c = 2.0 * rate;
    std::array<double, 4> nb{};
    std::array<double, 4> na{};
    for (std::size_t k = 0; k < 4; ++k) {
        const std::array<double, 4> term = bilinearTerm(k, c);
        for (std::size_t i = 0; i < 4; ++i) {
            nb[i] += stack.b[k] * term[i];
            na[i] += stack.a[k] * term[i];
        }
    }
    ToneStackFilter filter;
    for (std::size_t i = 0; i < 4; ++i) {
        filter.b[i] = nb[i] / na[0];
        filter.a[i] = na[i] / na[0];
    }
    // Every pole of the network is real and negative, so each time constant is
    // under the sum of them all: a1.
    filter.slowest = stack.a[1];
    return filter;
}

std::complex<double> toneStackResponse(const ToneStackFilter& filter, double rate,
                                       double frequency) noexcept {
    const std::complex<double> z1 = std::polar(1.0, -kTwoPi * frequency / rate);
    const auto poly = [&z1](const std::array<double, 4>& c) {
        return c[0] + (z1 * (c[1] + (z1 * (c[2] + (z1 * c[3])))));
    };
    return poly(filter.b) / poly(filter.a);
}

AmpSettings ampSettings(std::span<const double> values, bool exporting) noexcept {
    using P = core::AmpParameter;
    const auto index = static_cast<std::size_t>(values[P::kVoicing]);
    const Voicing& voicing = kVoicings[std::min(index, kVoicings.size() - 1)];
    const double knob = std::clamp(values[P::kGain] / 100.0, 0.0, 1.0);
    AmpSettings settings;
    settings.count = voicing.count;
    for (std::size_t i = 0; i < voicing.count; ++i) {
        const StageVoicing& stage = voicing.stages[i];
        settings.stages[i] = {.curve = stage.curve,
                              .bias = stage.bias,
                              .gain = gainOf(stage.lowDb + ((stage.highDb - stage.lowDb) * knob))};
    }
    settings.inputCut = voicing.inputCut;
    settings.coupling = voicing.coupling;
    settings.rolloff = voicing.rolloff;
    settings.stack = toneStackKnobs(values[P::kBass], values[P::kMiddle], values[P::kTreble]);
    settings.presenceDb = kMostPresenceDb * values[P::kPresence] / 100.0;
    settings.presenceFrequency = voicing.presenceFrequency;
    settings.master = gainOf(values[P::kMaster]) * kStackMakeup * voicing.makeup;
    settings.factor = exporting ? 8 : 4;
    return settings;
}

void AmpCore::Ramp::go(double target, std::size_t frames) noexcept {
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

void AmpCore::Ramp::advance(std::size_t frames) noexcept {
    if (frames >= left) {
        now = to;
        left = 0;
        step = 0.0;
        return;
    }
    now += step * static_cast<double>(frames);
    left -= frames;
}

AmpCore::AmpCore(double sampleRate) : rate_(sampleRate), oversampler_(sampleRate, 4, 8) {
    settings_.factor = 0; // so that set() takes every setting
    set(AmpSettings{}, 0);
}

void AmpCore::set(const AmpSettings& settings, std::size_t glide) noexcept {
    const bool newFactor = settings.factor != settings_.factor;
    bool newVoicing = newFactor || settings.count != settings_.count;
    for (std::size_t i = 0; i < settings.count && !newVoicing; ++i) {
        newVoicing = settings.stages[i].curve != settings_.stages[i].curve ||
                     settings.stages[i].bias != settings_.stages[i].bias;
    }
    const ToneStackKnobs knobsBefore = knobsTo_;
    const double presenceBefore = presenceTo_;
    const bool firstTime = settings_.factor == 0;
    settings_ = settings;
    if (newFactor) {
        oversampler_.setFactor(settings.factor);
        settings_.factor = oversampler_.factor();
        glide = 0;
    }
    if (newVoicing) {
        glide = 0;
    }
    // The curves' rest, and the filters that depend on the rate.
    for (std::size_t i = 0; i < 3; ++i) {
        const AmpStage& stage = settings_.stages[i];
        offsets_[i] =
            Shaper::at(stage.curve, static_cast<float>(stage.bias), static_cast<float>(stage.bias));
    }
    design();
    const std::size_t high = glide * settings_.factor;
    for (std::size_t i = 0; i < 3; ++i) {
        gains_[i].go(settings_.stages[i].gain, high);
    }
    master_.go(settings_.master, glide);
    knobsTo_ = settings_.stack;
    presenceTo_ = settings_.presenceDb;
    if (glide == 0 || firstTime) {
        knobsFrom_ = knobsTo_;
        presenceFrom_ = presenceTo_;
        glideLength_ = 0;
        glideDone_ = 0;
        designStack(knobsTo_, presenceTo_);
    } else {
        knobsFrom_ = knobsBefore;
        presenceFrom_ = presenceBefore;
        glideLength_ = glide;
        glideDone_ = 0;
    }
    if (newVoicing) {
        reset();
    }
}

void AmpCore::design() noexcept {
    const double high = rate_ * static_cast<double>(settings_.factor);
    inputPass_ = static_cast<float>(1.0 / (1.0 + (kTwoPi * settings_.inputCut / rate_)));
    dcPass_ = static_cast<float>(1.0 / (1.0 + (kTwoPi * settings_.coupling / high)));
    lowpassGain_ = static_cast<float>(1.0 - std::exp(-kTwoPi * settings_.rolloff / high));
    for (Channel& channel : channels_) {
        channel.inputCut.b0 = static_cast<double>(inputPass_);
        channel.inputCut.b1 = -static_cast<double>(inputPass_);
        channel.inputCut.a1 = -static_cast<double>(inputPass_);
    }
}

void AmpCore::designStack(const ToneStackKnobs& knobs, double presenceDb) noexcept {
    stack_ = toneStackFilter(knobs, rate_);
    // A high shelf (Bristow-Johnson's, slope 1) at the presence frequency.
    const double a = std::pow(10.0, presenceDb / 40.0);
    const double w0 = kTwoPi * settings_.presenceFrequency / rate_;
    const double cosw = std::cos(w0);
    const double alpha = std::sin(w0) / 2.0 * std::sqrt(2.0);
    const double root = 2.0 * std::sqrt(a) * alpha;
    const double a0 = ((a + 1.0) - ((a - 1.0) * cosw)) + root;
    Biquad shelf;
    shelf.b0 = a * (((a + 1.0) + ((a - 1.0) * cosw)) + root) / a0;
    shelf.b1 = -2.0 * a * ((a - 1.0) + ((a + 1.0) * cosw)) / a0;
    shelf.b2 = a * (((a + 1.0) + ((a - 1.0) * cosw)) - root) / a0;
    shelf.a1 = 2.0 * ((a - 1.0) - ((a + 1.0) * cosw)) / a0;
    shelf.a2 = (((a + 1.0) - ((a - 1.0) * cosw)) - root) / a0;
    for (Channel& channel : channels_) {
        channel.presence.b0 = shelf.b0;
        channel.presence.b1 = shelf.b1;
        channel.presence.b2 = shelf.b2;
        channel.presence.a1 = shelf.a1;
        channel.presence.a2 = shelf.a2;
    }
    // The tail: the stack's slowest pole and the coupling's, each falling
    // 100 dB, after the section's own.
    const double high = rate_ * static_cast<double>(settings_.factor);
    const double coupling =
        std::log(kQuiet) / std::log(static_cast<double>(dcPass_)) * rate_ / high;
    const double slow = std::log(1.0 / kQuiet) * stack_.slowest * rate_;
    tail_ = static_cast<std::int64_t>(
        std::ceil(oversampler_.tail() + latency() + (3.0 * coupling) + slow + 2.0));
}

double AmpCore::latency() const noexcept {
    // Each stage's mean of two samples lags half a sample at the top rate.
    return oversampler_.latency() +
           (0.5 * static_cast<double>(settings_.count) / static_cast<double>(settings_.factor));
}

void AmpCore::reset() noexcept {
    oversampler_.reset();
    for (Channel& channel : channels_) {
        channel.inputCut.clear();
        for (std::size_t i = 0; i < 3; ++i) {
            StageState& state = channel.stages[i];
            state.shaper.setCurve(settings_.stages[i].curve);
            state.shaper.reset(static_cast<float>(settings_.stages[i].bias));
            state.dcIn = state.dcOut = state.lowpass = 0.0f;
        }
        channel.stack.fill(0.0);
        channel.presence.clear();
    }
    age_ = 0;
}

void AmpCore::stages(Channel& channel, std::span<float> frames) noexcept {
    const std::size_t n = frames.size();
    for (std::size_t k = 0; k < settings_.count; ++k) {
        StageState& state = channel.stages[k];
        const float bias = static_cast<float>(settings_.stages[k].bias);
        const float offset = offsets_[k];
        const float pass = dcPass_;
        const float lowpassGain = lowpassGain_;
        const Ramp& ramp = gains_[k];
        const bool moving = ramp.left > 0;
        const auto gain = static_cast<float>(ramp.to);
        float dcIn = state.dcIn;
        float dcOut = state.dcOut;
        float lowpass = state.lowpass;
        for (std::size_t i = 0; i < n; ++i) {
            const float g = moving ? static_cast<float>(ramp.at(i)) : gain;
            const float shaped = state.shaper.run((g * frames[i]) + bias) - offset;
            const float y = pass * (dcOut + shaped - dcIn);
            dcIn = shaped;
            dcOut = y;
            lowpass += lowpassGain * (y - lowpass);
            frames[i] = lowpass;
        }
        state.dcIn = dcIn;
        state.dcOut = dcOut;
        state.lowpass = lowpass;
    }
}

void AmpCore::finish(Channel& channel, std::span<float> frames) noexcept {
    const std::array<double, 4>& b = stack_.b;
    const std::array<double, 4>& a = stack_.a;
    std::array<double, 3>& s = channel.stack;
    for (float& sample : frames) {
        const auto x = static_cast<double>(sample);
        const double y = (b[0] * x) + s[0];
        s[0] = (b[1] * x) - (a[1] * y) + s[1];
        s[1] = (b[2] * x) - (a[2] * y) + s[2];
        s[2] = (b[3] * x) - (a[3] * y);
        sample = static_cast<float>(channel.presence.run(y));
    }
}

void AmpCore::stepGlide() noexcept {
    if (glideLength_ == 0) {
        return;
    }
    const double along =
        std::min(1.0, static_cast<double>(glideDone_) / static_cast<double>(glideLength_));
    const ToneStackKnobs knobs{
        .treble = knobsFrom_.treble + ((knobsTo_.treble - knobsFrom_.treble) * along),
        .bass = knobsFrom_.bass + ((knobsTo_.bass - knobsFrom_.bass) * along),
        .middle = knobsFrom_.middle + ((knobsTo_.middle - knobsFrom_.middle) * along)};
    designStack(knobs, presenceFrom_ + ((presenceTo_ - presenceFrom_) * along));
    if (glideDone_ >= glideLength_) {
        glideLength_ = 0;
    }
}

void AmpCore::process(std::span<float> left, std::span<float> right) noexcept {
    const bool stereo = !right.empty();
    std::size_t done = 0;
    while (done < left.size()) {
        // Up to the next place the glide redesigns or the states flush.
        std::size_t room = kGrid - (age_ % kGrid);
        if (glideLength_ > 0) {
            room = std::min(room, kStep - (glideDone_ % kStep));
        }
        const std::size_t n = std::min(left.size() - done, room);
        const std::span<float> l = left.subspan(done, n);
        const std::span<float> r = stereo ? right.subspan(done, n) : right;
        for (float& sample : l) {
            sample = static_cast<float>(channels_[0].inputCut.run(static_cast<double>(sample)));
        }
        if (stereo) {
            for (float& sample : r) {
                sample = static_cast<float>(channels_[1].inputCut.run(static_cast<double>(sample)));
            }
        }
        oversampler_.process(l, r, [&](std::span<float> hl, std::span<float> hr) {
            stages(channels_[0], hl);
            if (!hr.empty()) {
                stages(channels_[1], hr);
            }
            for (Ramp& ramp : gains_) {
                ramp.advance(hl.size());
            }
        });
        const auto step = master_;
        finish(channels_[0], l);
        if (stereo) {
            finish(channels_[1], r);
        }
        for (std::size_t i = 0; i < n; ++i) {
            const auto m = static_cast<float>(step.at(i));
            l[i] *= m;
            if (stereo) {
                r[i] *= m;
            }
        }
        master_.advance(n);
        done += n;
        age_ += n;
        if (glideLength_ > 0) {
            glideDone_ += n;
            if (glideDone_ % kStep == 0) {
                stepGlide();
            }
        }
        if (age_ % kGrid == 0) {
            flush();
        }
    }
}

void AmpCore::flush() noexcept {
    for (Channel& channel : channels_) {
        flushed(channel.inputCut.x1);
        flushed(channel.inputCut.y1);
        for (StageState& state : channel.stages) {
            flushed(state.dcIn);
            flushed(state.dcOut);
            flushed(state.lowpass);
        }
        for (double& v : channel.stack) {
            flushed(v);
        }
        flushed(channel.presence.s1);
        flushed(channel.presence.s2);
    }
}

} // namespace ghostnote::audio::detail
