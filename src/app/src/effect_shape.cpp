// SPDX-License-Identifier: AGPL-3.0-or-later
#include "effect_shape.hpp"

#include <ghostnote/core/compressor_curve.hpp>
#include <ghostnote/core/eq_response.hpp>
#include <ghostnote/core/saturation_curve.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <string_view>

namespace ghostnote::app {

namespace {

using core::EffectKind;

/// What a sideways drag must pass before it moves a second value, in pixels.
constexpr double kToneSlack = 24.0;
constexpr double kRateSlack = 6.0;
/// The seconds of a modulation a display shows.
constexpr double kModulationSeconds = 2.4;
constexpr double kGridSeconds = 0.6;
/// The gate's display, in dB, both ways.
constexpr double kGateFloor = -80.0;
constexpr double kInset = 4.0;

enum class Family { None, Drive, Modulation, Wah, Travel, Octaver, Gate };

Family familyOf(EffectKind kind) noexcept {
    switch (kind) {
    case EffectKind::Overdrive:
    case EffectKind::Distortion:
    case EffectKind::Fuzz:
    case EffectKind::Amp:
        return Family::Drive;
    case EffectKind::Chorus:
    case EffectKind::Flanger:
    case EffectKind::Phaser:
    case EffectKind::Tremolo:
    case EffectKind::Rotary:
        return Family::Modulation;
    case EffectKind::Wah:
        return Family::Wah;
    case EffectKind::Volume:
    case EffectKind::Whammy:
        return Family::Travel;
    case EffectKind::Octaver:
        return Family::Octaver;
    case EffectKind::Gate:
        return Family::Gate;
    default:
        return Family::None;
    }
}

/// The values of one effect, looked up by the names of its parameters.
struct Values {
    EffectKind kind;
    std::span<const double> values;

    [[nodiscard]] int place(std::string_view name) const noexcept {
        const std::optional<std::size_t> at = core::parameterIndex(kind, name);
        return at && *at < values.size() ? static_cast<int>(*at) : -1;
    }
    [[nodiscard]] double operator()(std::string_view name, double otherwise = 0.0) const noexcept {
        const int at = place(name);
        return at < 0 ? otherwise : values[static_cast<std::size_t>(at)];
    }
};

/// Puts points given in pixels into a shape, held inside the display.
struct Canvas {
    double width;
    double height;

    [[nodiscard]] ShapePoint at(double x, double y) const noexcept {
        return {static_cast<float>(std::clamp(x / width, 0.0, 1.0)),
                static_cast<float>(std::clamp(y / height, 0.0, 1.0))};
    }
    [[nodiscard]] ShapeBar bar(double left, double top, double right,
                               double bottom) const noexcept {
        const ShapePoint a = at(left, top);
        const ShapePoint b = at(right, bottom);
        return {.left = a[0], .top = a[1], .right = b[0], .bottom = b[1]};
    }
    void line(std::vector<ShapePoint>& out, double x0, double y0, double x1, double y1) const {
        out.push_back(at(x0, y0));
        out.push_back(at(x1, y1));
    }
    [[nodiscard]] ShapeHandle handle(double x, double y, int xPlace, int yPlace,
                                     int place) const noexcept {
        const ShapePoint p = at(x, y);
        return {.x = p[0], .y = p[1], .xPlace = xPlace, .yPlace = yPlace, .place = place};
    }
};

// ---- Drives -------------------------------------------------------------------

/// What a drive's curve makes of a sample, the drive already in it.
struct Shaper {
    EffectKind kind;
    double gain;

    [[nodiscard]] double operator()(double sample) const noexcept {
        const double x = sample * gain;
        if (kind == EffectKind::Distortion) {
            return std::clamp(x, -0.8, 0.8);
        }
        if (kind == EffectKind::Fuzz) {
            return x > 0.0 ? 1.0 - std::exp(-1.6 * x) : -0.7 * (1.0 - std::exp(2.4 * x));
        }
        return (std::tanh(x + 0.25) - 0.2449) * 1.05;
    }
};

Shaper shaperOf(const Values& v) noexcept {
    double decibels = 0.0;
    if (v.kind == EffectKind::Amp) {
        constexpr std::array<double, 3> kVoiced{4.0, 16.0, 26.0};
        const auto voicing = static_cast<std::size_t>(std::clamp(v("voicing"), 0.0, 2.0));
        decibels = kVoiced[voicing] + (v("gain") * 0.22);
    } else {
        const double offset = v.kind == EffectKind::Distortion ? 6.0
                              : v.kind == EffectKind::Fuzz     ? 8.0
                                                               : 0.0;
        decibels = v("drive") + offset;
    }
    return {.kind = v.kind, .gain = std::pow(10.0, decibels / 20.0)};
}

std::string_view driveName(EffectKind kind) noexcept {
    return kind == EffectKind::Amp ? "gain" : "drive";
}

void drive(EffectShape& shape, const Values& v, const Canvas& c) {
    constexpr int kSamples = 260;
    constexpr double kAmplitude = 0.75;
    // A narrow one is a single wave: three and the curve would be a smear.
    const bool narrow = c.width < 160.0;
    const double cycles = narrow ? 1.5 : 3.0;
    const Shaper f = shaperOf(v);
    const double zero = f(0.0);
    const double square = narrow ? 0.0 : std::min(c.height, c.width * 0.36);
    const double wide = c.width - square;
    const double mid = c.height / 2.0;
    const double reach = std::max(mid - 7.0, 0.0);
    const auto sine = [cycles](double u) {
        return std::sin(u * 2.0 * std::numbers::pi * cycles);
    };

    double top = 0.001;
    for (int i = 0; i < 40; ++i) {
        const double s = std::sin(static_cast<double>(i) / 40.0 * 2.0 * std::numbers::pi);
        top = std::max(top, std::abs(f(s * kAmplitude) - zero));
    }
    shape.floor = 0.5f;
    shape.wave.reserve(kSamples + 1);
    shape.faint.reserve(kSamples + 1);
    for (int i = 0; i <= kSamples; ++i) {
        const double u = static_cast<double>(i) / kSamples;
        shape.faint.push_back(c.at(u * wide, mid - (sine(u) * reach)));
        shape.wave.push_back(
            c.at(u * wide, mid - ((f(sine(u) * kAmplitude) - zero) * reach / top)));
    }

    c.line(shape.grid, 0.0, mid, wide, mid);
    if (!narrow) {
        c.line(shape.grid, wide, 0.0, wide, c.height);
        const double span = std::max(square - 16.0, 0.0);
        const auto across = [&](double input) {
            return wide + 8.0 + ((input + 1.0) / 2.0 * span);
        };
        c.line(shape.grid, across(-1.0), c.height - 6.0, across(1.0), 6.0);
        constexpr int kCurve = 90;
        const double most = std::max(0.3, std::abs(f(1.0) - zero));
        shape.curve.reserve(kCurve + 1);
        for (int i = 0; i <= kCurve; ++i) {
            const double input = (static_cast<double>(i) / kCurve * 2.0) - 1.0;
            const double out = std::clamp((f(input) - zero) / most, -1.05, 1.05);
            shape.curve.push_back(c.at(across(input), mid - (out * (mid - 8.0))));
        }
    }

    const std::string_view name = driveName(v.kind);
    const int place = v.place(name);
    const std::optional<std::size_t> spec = core::parameterIndex(v.kind, name);
    if (place < 0 || !spec) {
        return;
    }
    const core::EffectParameter& parameter = core::effectParameters(v.kind)[*spec];
    const double share = (v(name) - parameter.min) / (parameter.max - parameter.min);
    // The handle reads both values: up with the drive, sideways with the tone.
    shape.handle =
        c.handle(wide * (0.5 + (v("tone") / 100.0 * 0.3)),
                 c.height - 7.0 - (share * (c.height - 14.0)), v.place("tone"), place, place);
}

// ---- Modulations --------------------------------------------------------------

/// The name of the parameter a modulation's rate in Hz is: a rotary speaker's
/// is the one of the speed it turns at.
std::string_view rateName(const Values& v) noexcept {
    if (v.kind == EffectKind::Rotary) {
        return v("speed") >= 0.5 ? "fast" : "slow";
    }
    return "rate";
}

/// The rate it swings at, in Hz: a note value's when one is chosen.
double rateOf(const Values& v, double secondsPerWhole) noexcept {
    const double sync = v("rate-note");
    if (sync > 0.0) {
        const std::optional<core::Fraction> length =
            core::tempoSyncLength(static_cast<core::TempoSync>(static_cast<int>(sync)));
        if (length && secondsPerWhole > 0.0) {
            return 1.0 / (length->toDouble() * secondsPerWhole);
        }
    }
    return v(rateName(v), 1.0);
}

enum class Swing { Sine, Triangle, Square };

Swing swingOf(const Values& v) noexcept {
    const std::optional<std::size_t> at = core::parameterIndex(v.kind, "shape");
    if (!at) {
        return Swing::Sine;
    }
    const core::EffectParameter& spec = core::effectParameters(v.kind)[*at];
    const auto chosen = static_cast<std::size_t>(std::max(v("shape"), 0.0));
    if (chosen >= spec.choices.size()) {
        return Swing::Sine;
    }
    return spec.choices[chosen] == "square"     ? Swing::Square
           : spec.choices[chosen] == "triangle" ? Swing::Triangle
                                                : Swing::Sine;
}

/// Where the wave stands, -1 to 1, `turns` cycles in.
double swing(Swing shape, double turns) noexcept {
    const double x = turns - std::floor(turns);
    switch (shape) {
    case Swing::Square:
        return x < 0.5 ? 1.0 : -1.0;
    case Swing::Triangle:
        return 1.0 - (4.0 * std::abs(x - 0.5));
    case Swing::Sine:
        break;
    }
    return std::sin(x * 2.0 * std::numbers::pi);
}

void modulation(EffectShape& shape, const Values& v, const Canvas& c, double secondsPerWhole) {
    const double rate = std::max(rateOf(v, secondsPerWhole), 0.001);
    const double mid = c.height / 2.0;
    const double depth = v("depth") / 100.0 * std::max(mid - 8.0, 0.0);
    const Swing form = swingOf(v);
    const double cycles = rate * kModulationSeconds;
    // Enough points for the fastest wave to keep its shape.
    const int samples = std::max(220, static_cast<int>(std::ceil(cycles * 24.0)));
    const auto trace = [&](std::vector<ShapePoint>& out, double phase) {
        out.reserve(static_cast<std::size_t>(samples) + 1);
        for (int i = 0; i <= samples; ++i) {
            const double u = static_cast<double>(i) / samples;
            out.push_back(c.at(u * c.width, mid - (swing(form, (u * cycles) + phase) * depth)));
        }
    };
    c.line(shape.grid, 0.0, mid, c.width, mid);
    for (int i = 1; i * kGridSeconds < kModulationSeconds - 0.01; ++i) {
        const double x = i * kGridSeconds / kModulationSeconds * c.width;
        c.line(shape.grid, x, 0.0, x, c.height);
    }
    if (v("width") > 5.0) {
        trace(shape.faint, 0.5);
    }
    trace(shape.wave, 0.0);

    const int place = v.place("depth");
    if (place < 0) {
        return;
    }
    const double period = c.width / cycles;
    double x = period * (form == Swing::Triangle ? 0.5 : 0.25);
    while (x < 10.0 && period > 0.0) {
        x += period;
    }
    double y = mid - depth;
    if (x > c.width - 10.0) {
        x = c.width - 10.0;
        y = mid - (swing(form, x / period) * depth);
    }
    shape.handle = c.handle(x, y, v.place(rateName(v)), place, place);
}

// ---- The wah ------------------------------------------------------------------

/// Where `frequency` stands across 20 Hz to 20 kHz.
double frequencyShare(double frequency) noexcept {
    return std::log(std::max(frequency, 20.0) / 20.0) / std::log(1000.0);
}

void wah(EffectShape& shape, const Values& v, const Canvas& c) {
    constexpr int kSamples = 200;
    const double low = v("low", 350.0);
    const double high = v("high", 2200.0);
    const double q = v("resonance", 5.0);
    const double centre = low * std::pow(high / low, v("position") / 100.0);
    shape.range =
        c.bar(frequencyShare(low) * c.width, 0.0, frequencyShare(high) * c.width, c.height);
    shape.floor = 1.0f;
    shape.wave.reserve(kSamples + 1);
    for (int i = 0; i <= kSamples; ++i) {
        const double u = static_cast<double>(i) / kSamples;
        const double f = 20.0 * std::pow(1000.0, u);
        const double off = q * ((f / centre) - (centre / f));
        const double gain = 1.0 / std::sqrt(1.0 + (off * off));
        shape.wave.push_back(c.at(u * c.width, c.height - 6.0 - (gain * (c.height - 16.0))));
    }
    const int place = v.place("position");
    if (place >= 0) {
        shape.handle =
            c.handle(frequencyShare(centre) * c.width, 10.0, place, v.place("resonance"), place);
    }
}

// ---- Volume and whammy ----------------------------------------------------------

/// What the pedal gives at position `p`, 0 to 1, as a share of the display
/// from the bottom.
double travelAt(const Values& v, double p) noexcept {
    if (v.kind == EffectKind::Volume) {
        // The first choice is the audio taper.
        return v("taper") < 0.5 ? p * p : p;
    }
    const double heel = v("heel");
    const double toe = v("toe");
    const double low = std::min({0.0, heel, toe});
    const double high = std::max({0.0, heel, toe, low + 1.0});
    return (heel + ((toe - heel) * p) - low) / (high - low);
}

void travel(EffectShape& shape, const Values& v, const Canvas& c) {
    constexpr int kSamples = 64;
    const auto x = [&](double p) {
        return kInset + (p * (c.width - (2.0 * kInset)));
    };
    const auto y = [&](double p) {
        return c.height - kInset - (travelAt(v, p) * (c.height - (2.0 * kInset)));
    };
    shape.floor = 1.0f;
    shape.wave.reserve(kSamples + 1);
    for (int i = 0; i <= kSamples; ++i) {
        const double p = static_cast<double>(i) / kSamples;
        shape.wave.push_back(c.at(x(p), y(p)));
    }
    const double position = std::clamp(v("position") / 100.0, 0.0, 1.0);
    c.line(shape.grid, 0.0, c.height - kInset, c.width, c.height - kInset);
    c.line(shape.grid, x(position), 0.0, x(position), c.height);
    const int place = v.place("position");
    if (place >= 0) {
        shape.handle = c.handle(x(position), y(position), place, place, place);
    }
}

// ---- The octaver and the gate ----------------------------------------------------

void octaver(EffectShape& shape, const Values& v, const Canvas& c) {
    const std::array<double, 3> levels{v("dry"), v("first-level"), v("second-level")};
    const double wide = c.width / 5.0;
    const double base = c.height - kInset;
    for (std::size_t i = 0; i < levels.size(); ++i) {
        const double left = wide * (0.5 + (1.5 * static_cast<double>(i)));
        const double tall = std::clamp(levels[i] / 100.0, 0.0, 1.0) * (c.height - (2.0 * kInset));
        shape.bars.push_back(c.bar(left, base - tall, left + wide, base));
    }
    c.line(shape.grid, 0.0, base, c.width, base);
}

void gate(EffectShape& shape, const Values& v, const Canvas& c) {
    const double threshold = std::clamp(v("threshold"), kGateFloor, 0.0);
    const double range = v("range");
    const auto x = [&](double db) {
        return kInset + ((db - kGateFloor) / -kGateFloor * (c.width - (2.0 * kInset)));
    };
    const auto y = [&](double db) {
        const double share = (std::max(db, kGateFloor) - kGateFloor) / -kGateFloor;
        return c.height - kInset - (share * (c.height - (2.0 * kInset)));
    };
    shape.faint = {c.at(x(kGateFloor), y(kGateFloor)), c.at(x(0.0), y(0.0))};
    shape.wave = {c.at(x(kGateFloor), y(kGateFloor + range)),
                  c.at(x(threshold), y(threshold + range)), c.at(x(threshold), y(threshold)),
                  c.at(x(0.0), y(0.0))};
    c.line(shape.grid, x(threshold), 0.0, x(threshold), c.height);
    const int place = v.place("threshold");
    if (place >= 0) {
        shape.handle = c.handle(x(threshold), y(threshold), place, -1, place);
    }
}

// ---- Drags ----------------------------------------------------------------------

/// The changes a drag or a nudge asks for, each held to its parameter's range.
struct Changes {
    const Values& v;
    std::vector<core::ParameterValue> out;
    /// By steps: one too small for the rounding still moves by one of it.
    bool stepping = false;

    /// `value` for parameter `name`, rounded to a `step`th.
    void set(std::string_view name, double value, double step = 10.0) {
        const std::optional<std::size_t> at = core::parameterIndex(v.kind, name);
        if (!at || *at >= v.values.size() || std::isnan(value)) {
            return;
        }
        const core::EffectParameter& spec = core::effectParameters(v.kind)[*at];
        const double from = v.values[*at];
        double to = std::round(value * step) / step;
        if (stepping && value != from && std::abs(to - from) < 0.5 / step) {
            to = (std::round(from * step) + (value > from ? 1.0 : -1.0)) / step;
        }
        const double kept = std::clamp(to, spec.min, spec.max);
        if (kept != from) {
            out.push_back({.parameter = *at, .value = kept});
        }
    }
};

} // namespace

bool effectHasShape(EffectKind kind) noexcept {
    return familyOf(kind) != Family::None;
}

EffectShape effectShape(EffectKind kind, std::span<const double> values, double width,
                        double height, double secondsPerWhole) {
    EffectShape shape;
    if (!(width > 0.0) || !(height > 0.0) || values.size() < core::effectParameters(kind).size()) {
        return shape;
    }
    const Values v{.kind = kind, .values = values};
    const Canvas c{.width = width, .height = height};
    switch (familyOf(kind)) {
    case Family::Drive:
        drive(shape, v, c);
        break;
    case Family::Modulation:
        modulation(shape, v, c, secondsPerWhole);
        break;
    case Family::Wah:
        wah(shape, v, c);
        break;
    case Family::Travel:
        travel(shape, v, c);
        break;
    case Family::Octaver:
        octaver(shape, v, c);
        break;
    case Family::Gate:
        gate(shape, v, c);
        break;
    case Family::None:
        break;
    }
    return shape;
}

EffectShape effectSketch(EffectKind kind, std::span<const double> values, double width,
                         double height) {
    if (effectHasShape(kind)) {
        EffectShape shape = effectShape(kind, values, width, height);
        shape.handle.reset();
        return shape;
    }
    EffectShape shape;
    if (!(width > 0.0) || !(height > 0.0) || values.size() < core::effectParameters(kind).size()) {
        return shape;
    }
    constexpr int kPoints = 48;
    const Values v{.kind = kind, .values = values};
    const Canvas c{.width = width, .height = height};
    // `line` at each share of the width, as a share of the height from the bottom.
    const auto trace = [&](std::vector<ShapePoint>& out, auto&& line) {
        for (int i = 0; i <= kPoints; ++i) {
            const double at = static_cast<double>(i) / kPoints;
            out.push_back(c.at(at * width, (1.0 - line(at)) * height));
        }
    };
    constexpr double kFloor = -48.0; // dB, the lowest level of a picture
    const auto level = [](double decibels) {
        return std::pow(10.0, decibels / 20.0);
    };
    switch (kind) {
    case EffectKind::Equalizer: {
        std::vector<double> frequencies;
        for (int i = 0; i <= kPoints; ++i) {
            frequencies.push_back(20.0 * std::pow(1000.0, static_cast<double>(i) / kPoints));
        }
        core::EqCurve curve{48000.0, frequencies};
        curve.take(values);
        constexpr double kRange = 15.0;
        trace(shape.wave, [&](double at) {
            const auto i = static_cast<std::size_t>(std::lround(at * kPoints));
            return 0.5 + (static_cast<double>(curve.bands()[i]) / kRange / 2.0);
        });
        shape.floor = 0.5F;
        break;
    }
    case EffectKind::Compressor:
    case EffectKind::Limiter: {
        const auto out = [&](double in) {
            return kind == EffectKind::Limiter ? std::min(in + v("gain"), v("ceiling"))
                                               : core::compressorOutput(values, in);
        };
        const auto share = [](double decibels) {
            return 0.9 * (1.0 - (decibels / kFloor));
        };
        trace(shape.faint, [&](double at) { return share(kFloor * (1.0 - at)); });
        trace(shape.wave, [&](double at) { return share(out(kFloor * (1.0 - at))); });
        shape.floor = 1.0F;
        break;
    }
    case EffectKind::Saturation: {
        const core::SaturationShape bent = core::saturationShape(values);
        const auto swing = [](double at) {
            return 0.8 * std::sin(at * 3.0 * std::numbers::pi);
        };
        const double top = std::max(std::abs(bent.at(0.8)), 0.001);
        trace(shape.faint, [&](double at) { return 0.5 + (0.5 * swing(at)); });
        trace(shape.wave, [&](double at) { return 0.5 + (0.4 * bent.at(swing(at)) / top); });
        shape.floor = 0.5F;
        break;
    }
    case EffectKind::Delay: {
        // The sound, then its echoes, each a step lower.
        double high = 0.9;
        for (int echo = 0; echo < 6; ++echo) {
            const double x = (0.08 + (echo * 0.16)) * width;
            shape.bars.push_back(c.bar(x, (1.0 - high) * height, x + (0.05 * width), height));
            high *= echo == 0 ? 0.8 : std::max(v("feedback") / 100.0, 0.05);
        }
        break;
    }
    case EffectKind::Reverb: {
        // A second of its tail, 60 dB down at its decay.
        const double decay = std::max(v("decay"), 0.1);
        trace(shape.wave, [&](double at) { return 0.9 * std::exp(-6.9 * at / decay); });
        shape.floor = 1.0F;
        break;
    }
    case EffectKind::TransientShaper: {
        // A struck sound: its start and its tail, before and after.
        const double start = level(v("attack") / 2.0);
        const double tail = level(v("sustain") / 2.0);
        const auto struck = [](double at, double hit, double rest) {
            const double rise = std::min(at / 0.08, 1.0);
            return rise *
                   ((0.35 * hit * std::exp(-at * 14.0)) + (0.3 * rest * std::exp(-at * 2.2)));
        };
        trace(shape.faint, [&](double at) { return struck(at, 1.0, 1.0); });
        trace(shape.wave, [&](double at) { return struck(at, start, tail); });
        shape.floor = 1.0F;
        break;
    }
    case EffectKind::Multiband: {
        // Each band as wide as its part of the range, as high as it is left.
        const int bands = v("bands") < 0.5 ? 2 : 3;
        const auto across = [&](std::string_view name) {
            return std::log(v(name) / 20.0) / std::log(1000.0) * width;
        };
        const double low = across("low-crossover");
        const double high = bands == 2 ? width : across("high-crossover");
        const auto band = [&](double left, double right, std::string_view threshold) {
            const double top = 0.9 * (1.0 + (v(threshold) / 60.0));
            shape.bars.push_back(
                c.bar(left + 1.0, (1.0 - std::max(top, 0.1)) * height, right - 1.0, height));
        };
        band(0.0, low, "low-threshold");
        band(low, high, "mid-threshold");
        if (bands == 3) {
            band(high, width, "high-threshold");
        }
        break;
    }
    case EffectKind::Utility: {
        // The sides as far apart as its width leaves them.
        const double open = 0.42 * std::min(v("width") / 100.0, 1.15) * width;
        shape.wave = {c.at((width / 2.0) - open, height * 0.2), c.at(width / 2.0, height * 0.88),
                      c.at((width / 2.0) + open, height * 0.2)};
        break;
    }
    default:
        break;
    }
    return shape;
}

std::vector<core::ParameterValue> dragShape(EffectKind kind, std::span<const double> start,
                                            double dx, double dy, double width, double height,
                                            double secondsPerWhole, bool fine) {
    if (!(width > 0.0) || !(height > 0.0) || start.size() < core::effectParameters(kind).size()) {
        return {};
    }
    const Values v{.kind = kind, .values = start};
    Changes changes{.v = v, .out = {}};
    const double scale = fine ? 0.1 : 1.0;
    // What a sideways drag counts past its slack.
    const auto past = [dx](double slack) {
        return std::abs(dx) > slack ? dx - std::copysign(slack, dx) : 0.0;
    };
    const double up = -dy * scale;
    switch (familyOf(kind)) {
    case Family::Drive: {
        const double most = kind == EffectKind::Amp ? 100.0 : 48.0;
        if (up != 0.0) {
            changes.set(driveName(kind), v(driveName(kind)) + (up / height * most));
        }
        if (const double across = past(kToneSlack) * scale; across != 0.0) {
            changes.set("tone", v("tone") + (across / width * 200.0));
        }
        break;
    }
    case Family::Modulation: {
        if (up != 0.0) {
            changes.set("depth", v("depth") + (up / (height / 2.0) * 100.0));
        }
        if (const double across = past(kRateSlack) * scale; across != 0.0) {
            // To the left is faster: the crests close up.
            const double rate = rateOf(v, secondsPerWhole) * std::pow(2.0, -across / width * 6.0);
            changes.set(rateName(v), rate, 100.0);
            changes.set("rate-note", 0.0);
        }
        break;
    }
    case Family::Wah: {
        const double span = frequencyShare(v("high", 2200.0)) - frequencyShare(v("low", 350.0));
        if (dx != 0.0 && span > 0.0) {
            changes.set("position", v("position") + (dx * scale / width * 100.0 / span));
        }
        if (up != 0.0) {
            changes.set("resonance", v("resonance") * std::pow(2.0, up / 90.0));
        }
        break;
    }
    case Family::Travel: {
        // Along the travel or up it, whichever the hand went further.
        const double across = dx / width;
        const double rise = -dy / height;
        const double moved = (std::abs(across) >= std::abs(rise) ? across : rise) * scale;
        if (moved != 0.0) {
            changes.set("position", v("position") + (moved * 100.0));
        }
        break;
    }
    case Family::Gate:
        if (dx != 0.0) {
            changes.set("threshold", v("threshold") - (dx * scale / width * kGateFloor));
        }
        break;
    case Family::Octaver:
    case Family::None:
        break;
    }
    return changes.out;
}

std::vector<core::ParameterValue> nudgeShape(EffectKind kind, std::span<const double> values,
                                             double stepsX, double stepsY, bool fine,
                                             double secondsPerWhole) {
    if (values.size() < core::effectParameters(kind).size()) {
        return {};
    }
    const Values v{.kind = kind, .values = values};
    Changes changes{.v = v, .out = {}, .stepping = true};
    const double scale = fine ? 0.1 : 1.0;
    const double x = stepsX * scale;
    const double y = stepsY * scale;
    switch (familyOf(kind)) {
    case Family::Drive:
        if (y != 0.0) {
            const double step = kind == EffectKind::Amp ? 2.0 : 1.0;
            changes.set(driveName(kind), v(driveName(kind)) + (y * step));
        }
        if (x != 0.0) {
            changes.set("tone", v("tone") + (x * 5.0));
        }
        break;
    case Family::Modulation:
        if (y != 0.0) {
            changes.set("depth", v("depth") + (y * 2.0));
        }
        if (x != 0.0) {
            changes.set(rateName(v), rateOf(v, secondsPerWhole) * std::pow(2.0, x / 12.0), 100.0);
            changes.set("rate-note", 0.0);
        }
        break;
    case Family::Wah:
        if (x != 0.0) {
            changes.set("position", v("position") + (x * 2.0));
        }
        if (y != 0.0) {
            changes.set("resonance", v("resonance") * std::pow(2.0, y / 8.0));
        }
        break;
    case Family::Travel:
        if (x + y != 0.0) {
            changes.set("position", v("position") + ((x + y) * 2.0));
        }
        break;
    case Family::Gate:
        if (x + y != 0.0) {
            changes.set("threshold", v("threshold") + x + y);
        }
        break;
    case Family::Octaver:
    case Family::None:
        break;
    }
    return changes.out;
}

} // namespace ghostnote::app
