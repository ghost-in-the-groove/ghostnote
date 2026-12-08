// SPDX-License-Identifier: AGPL-3.0-or-later
// The reverb as the audio thread runs it (ADR-0345): the input filtered, a
// pre-delay in ms or in note values from the tempo map, early reflections
// read off a line, diffusion by allpasses, and the late tail: a feedback
// delay network of 16 lines in SIMD lanes (room, hall), mixed by a Hadamard
// matrix, their lengths moved slowly at random against metallic ringing,
// each line's absorbent filter giving it the decay set at the low, middle and
// high frequencies (Jot); or Dattorro's plate with the same filters.
#include <ghostnote/core/fraction.hpp>

#include "effect_processor.hpp"
#include "lanes4.hpp"
#include "reverb_design.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <numbers>
#include <optional>
#include <span>
#include <vector>

namespace ghostnote::audio::detail {

namespace {

using RevP = core::ReverbParameter;
using core::ReverbType;
using f4::F4;

constexpr std::size_t kVectors = kReverbLines / 4;
// A state below this is silence (ADR-0340): flushed as it is written.
constexpr float kTiny = 1e-20f;
// The longest pre-delay, in seconds, also in note values.
constexpr double kMostPreDelay = 0.5;
// The modulation: a new random target for each line's length every
// kSegment seconds, reached along a smooth step, up to kMostDepth seconds
// either way at 100 %.
constexpr double kSegment = 0.29;
constexpr double kMostDepth = 0.0006;
// The tail runs until the slowest band has fallen this far.
constexpr double kTailDb = 100.0;
// The largest size a space gives (reverbSize(100)).
constexpr double kMostSize = 1.5;

// What each type is besides its tank: the span of its early reflections and
// where its tail's input is read after the pre-delay (ms at size 1), its
// diffusers' coefficients and the levels of its two parts.
struct Shape {
    double early = 0.0;
    double lateStart = 0.0;
    std::array<float, 4> diffusion{};
    float earlyLevel = 1.0f;
    float lateLevel = 1.0f;
};
constexpr std::array<Shape, 3> kShapes{{
    {.early = 24.0,
     .lateStart = 5.0,
     .diffusion = {0.6f, 0.6f, 0.5f, 0.5f},
     .earlyLevel = 0.55f,
     .lateLevel = 0.5f},
    {.early = 72.0,
     .lateStart = 14.0,
     .diffusion = {0.75f, 0.75f, 0.625f, 0.625f},
     .earlyLevel = 0.6f,
     .lateLevel = 0.635f},
    {.early = 6.0,
     .lateStart = 0.0,
     .diffusion = {0.75f, 0.75f, 0.625f, 0.625f},
     .earlyLevel = 0.38f,
     .lateLevel = 0.755f},
}};
constexpr double kLongestEarly = 72.0 + 14.0;

// The input diffusers' lengths in ms, each side's (Dattorro's 142, 107,
// 379 and 277 samples at 29761 Hz on the left).
constexpr std::array<double, 4> kDiffuseLeft{4.771, 3.595, 12.735, 9.307};
constexpr std::array<double, 4> kDiffuseRight{4.967, 3.371, 12.211, 9.833};
constexpr double kLongestDiffuser = 12.735;

// An early reflection: when, as a share of its type's span, how loud, and
// from which side of the input.
struct Reflection {
    float at = 0.0f;
    float gain = 0.0f;
    bool other = false;
};
constexpr std::size_t kReflections = 10;
// The first of each side comes at the pre-delay exactly, so that the
// pre-delay is where the reverb starts.
constexpr std::array<Reflection, kReflections> kLeftReflections{{
    {.at = 0.0f, .gain = 0.8f},
    {.at = 0.093f, .gain = -0.62f, .other = true},
    {.at = 0.161f, .gain = 0.55f},
    {.at = 0.247f, .gain = -0.47f},
    {.at = 0.318f, .gain = 0.43f, .other = true},
    {.at = 0.442f, .gain = -0.36f},
    {.at = 0.531f, .gain = 0.31f, .other = true},
    {.at = 0.667f, .gain = -0.25f},
    {.at = 0.789f, .gain = 0.21f, .other = true},
    {.at = 0.941f, .gain = -0.16f},
}};
constexpr std::array<Reflection, kReflections> kRightReflections{{
    {.at = 0.0f, .gain = 0.8f},
    {.at = 0.071f, .gain = -0.6f, .other = true},
    {.at = 0.188f, .gain = 0.53f},
    {.at = 0.229f, .gain = -0.49f},
    {.at = 0.351f, .gain = 0.41f, .other = true},
    {.at = 0.413f, .gain = -0.37f},
    {.at = 0.574f, .gain = 0.3f, .other = true},
    {.at = 0.622f, .gain = -0.27f},
    {.at = 0.823f, .gain = 0.2f, .other = true},
    {.at = 0.907f, .gain = -0.17f},
}};

// The network's input and output: the left side goes into the first eight
// lines, the right into the last eight, and each side of the output hears
// all sixteen with its own signs (two orthogonal rows of a Hadamard matrix),
// so that the sides are decorrelated.
constexpr float kIn = 0.35f;
alignas(16) constexpr std::array<float, kReverbLines> kInLeft{
    kIn, -kIn, kIn, kIn, -kIn, kIn, -kIn, -kIn, 0, 0, 0, 0, 0, 0, 0, 0};
alignas(16) constexpr std::array<float, kReverbLines> kInRight{
    0, 0, 0, 0, 0, 0, 0, 0, kIn, kIn, -kIn, kIn, -kIn, -kIn, kIn, -kIn};
alignas(16) constexpr std::array<float, kReverbLines> kOutLeft{1, -1, 1, -1, 1, -1, 1, -1,
                                                               1, -1, 1, -1, 1, -1, 1, -1};
alignas(16) constexpr std::array<float, kReverbLines> kOutRight{1, 1, -1, -1, 1, 1, -1, -1,
                                                                1, 1, -1, -1, 1, 1, -1, -1};

// Dattorro's plate: its taps, in samples at kPlateRate on the lines named,
// each side seven, and the allpasses' coefficients in the tank.
enum class PlateLine : std::uint8_t { FirstA, AllpassA, SecondA, FirstB, AllpassB, SecondB };
struct PlateTap {
    PlateLine line = PlateLine::FirstA;
    float at = 0.0f;
    float sign = 1.0f;
};
constexpr std::array<PlateTap, 7> kPlateLeft{{
    {.line = PlateLine::FirstB, .at = 266.0f, .sign = 1.0f},
    {.line = PlateLine::FirstB, .at = 2974.0f, .sign = 1.0f},
    {.line = PlateLine::AllpassB, .at = 1913.0f, .sign = -1.0f},
    {.line = PlateLine::SecondB, .at = 1996.0f, .sign = 1.0f},
    {.line = PlateLine::FirstA, .at = 1990.0f, .sign = -1.0f},
    {.line = PlateLine::AllpassA, .at = 187.0f, .sign = -1.0f},
    {.line = PlateLine::SecondA, .at = 1066.0f, .sign = -1.0f},
}};
constexpr std::array<PlateTap, 7> kPlateRight{{
    {.line = PlateLine::FirstA, .at = 353.0f, .sign = 1.0f},
    {.line = PlateLine::FirstA, .at = 3627.0f, .sign = 1.0f},
    {.line = PlateLine::AllpassA, .at = 1228.0f, .sign = -1.0f},
    {.line = PlateLine::SecondA, .at = 2673.0f, .sign = 1.0f},
    {.line = PlateLine::FirstB, .at = 2111.0f, .sign = -1.0f},
    {.line = PlateLine::AllpassB, .at = 335.0f, .sign = -1.0f},
    {.line = PlateLine::SecondB, .at = 121.0f, .sign = -1.0f},
}};
constexpr float kPlateModulated = -0.7f; // Dattorro's decay diffusion 1, its sign turned
constexpr float kPlateSecond = 0.5f;     // decay diffusion 2
constexpr float kPlateOut = 0.6f;

// Pre-delays in note values: the whole notes of each TempoSync but the first.
[[nodiscard]] double syncWholes(double choice) noexcept {
    const auto sync = static_cast<core::TempoSync>(choice);
    const std::optional<core::Fraction> length = core::tempoSyncLength(sync);
    return length ? length->toDouble() : 0.0;
}

// Flushed: 0 below kTiny, so that nothing turns denormal (ADR-0340).
[[nodiscard]] inline float flush(float x) noexcept {
    return std::abs(x) < kTiny ? 0.0f : x;
}

// The smallest power of 2 at or above `n`.
[[nodiscard]] std::uint32_t roundUp(double n) noexcept {
    return std::bit_ceil(static_cast<std::uint32_t>(std::ceil(n)) + 2U);
}

// A value moving to where it goes over kGlideFrames frames, a step a frame.
struct Glide {
    float now = 0.0f;
    float to = 0.0f;
    float step = 0.0f;
    int left = 0;

    void retune(double target, bool snap) noexcept {
        const auto value = static_cast<float>(target);
        if (snap) {
            now = value;
            to = value;
            left = 0;
            return;
        }
        if (value == to) {
            return;
        }
        to = value;
        step = (to - now) / static_cast<float>(kGlideFrames);
        left = kGlideFrames;
    }

    [[nodiscard]] bool gliding() const noexcept { return left > 0; }

    float next() noexcept {
        if (left > 0) {
            if (--left == 0) {
                now = to;
            } else {
                now += step;
            }
        }
        return now;
    }
};

// A delay line in the reverb's memory, its length a power of 2.
struct Line {
    float* data = nullptr;
    std::uint32_t mask = 0;
    std::uint32_t at = 0; // where the next sample goes

    void write(float x) noexcept {
        data[at] = x;
        at = (at + 1U) & mask;
    }
    // The sample written `delay` samples before the last one.
    [[nodiscard]] float tap(std::uint32_t delay) const noexcept {
        return data[(at - 1U - delay) & mask];
    }
    // Between samples, by a straight line: `delay` from 0 on.
    [[nodiscard]] float tap(float delay) const noexcept {
        const auto whole = static_cast<std::uint32_t>(delay);
        const float part = delay - static_cast<float>(whole);
        const float newer = data[(at - 1U - whole) & mask];
        const float older = data[(at - 2U - whole) & mask];
        return newer + (part * (older - newer));
    }
};

// A second-order section in float, transposed direct form II.
struct Biquad {
    float b0 = 1.0f;
    float b1 = 0.0f;
    float b2 = 0.0f;
    float a1 = 0.0f;
    float a2 = 0.0f;
    float s1 = 0.0f;
    float s2 = 0.0f;

    void take(const Section& s) noexcept {
        b0 = static_cast<float>(s.b0);
        b1 = static_cast<float>(s.b1);
        b2 = static_cast<float>(s.b2);
        a1 = static_cast<float>(s.a1);
        a2 = static_cast<float>(s.a2);
    }
    [[nodiscard]] float run(float x) noexcept {
        const float y = (b0 * x) + s1;
        s1 = flush((b1 * x) - (a1 * y) + s2);
        s2 = flush((b2 * x) - (a2 * y));
        return y;
    }
};

// A read between samples inside a loop, by a first-order allpass (Laakso et
// al., 1996): a straight line would damp the highs on every pass and shorten
// their decay; this keeps every frequency's level. Its delay is a whole
// sample and 1 + its part, so that its coefficient stays between -1/3 and 0.
struct Between {
    float last = 0.0f;

    // The sample `delay` (at least 1) before the last one written to `line`.
    [[nodiscard]] float read(const Line& line, float delay) noexcept {
        const auto whole = static_cast<std::uint32_t>(delay);
        const float part = delay - static_cast<float>(whole);
        const float eta = -part / (2.0f + part);
        last = flush((eta * (line.tap(whole - 1U) - last)) + line.tap(whole));
        return last;
    }
};

// A Schroeder allpass of `delay` samples (at least 1) and coefficient `g`:
// (g + z^-d) / (1 + g z^-d).
[[nodiscard]] inline float allpass(Line& line, std::uint32_t delay, float g, float x) noexcept {
    const float delayed = line.tap(delay - 1U);
    const float v = flush(x - (g * delayed));
    line.write(v);
    return delayed + (g * v);
}
// An allpass of the plate's tank, whose own loop keeps what `keep` lets
// through, at a delay between samples (at least 2) read through `between`;
// or a whole one.
[[nodiscard]] inline float allpass(Line& line, Between& between, float delay, float g, Biquad& keep,
                                   float x) noexcept {
    const float delayed = keep.run(between.read(line, delay - 1.0f));
    const float v = flush(x - (g * delayed));
    line.write(v);
    return delayed + (g * v);
}
[[nodiscard]] inline float allpass(Line& line, std::uint32_t delay, float g, Biquad& keep,
                                   float x) noexcept {
    const float delayed = keep.run(line.tap(delay - 1U));
    const float v = flush(x - (g * delayed));
    line.write(v);
    return delayed + (g * v);
}

// A second-order Butterworth high-pass or low-pass (a trapezoidal state
// variable filter, Simper), for the low and the high cut.
struct Cut {
    float a1 = 0.0f;
    float a2 = 0.0f;
    float a3 = 0.0f;

    void tune(double frequency, double rate) noexcept {
        const double g = std::tan(std::numbers::pi * std::min(frequency, 0.45 * rate) / rate);
        const double k = std::numbers::sqrt2;
        const double b1 = 1.0 / (1.0 + (g * (g + k)));
        a1 = static_cast<float>(b1);
        a2 = static_cast<float>(g * b1);
        a3 = static_cast<float>(g * g * b1);
    }
};
struct CutState {
    float ic1 = 0.0f;
    float ic2 = 0.0f;

    // The band below and the band above, from `x`.
    [[nodiscard]] float low(const Cut& c, float x) noexcept {
        const float v3 = x - ic2;
        const float v1 = (c.a1 * ic1) + (c.a2 * v3);
        const float v2 = ic2 + (c.a2 * ic1) + (c.a3 * v3);
        ic1 = flush((2.0f * v1) - ic1);
        ic2 = flush((2.0f * v2) - ic2);
        return v2;
    }
    [[nodiscard]] float high(const Cut& c, float x) noexcept {
        const float v3 = x - ic2;
        const float v1 = (c.a1 * ic1) + (c.a2 * v3);
        const float v2 = ic2 + (c.a2 * ic1) + (c.a3 * v3);
        ic1 = flush((2.0f * v1) - ic1);
        ic2 = flush((2.0f * v2) - ic2);
        return x - (std::numbers::sqrt2_v<float> * v1) - v2;
    }
};

// A small random generator (xorshift), the same on every system: the
// modulation's targets, from -1 to 1.
struct Random {
    std::uint32_t state = 0x9e3779b9U;

    float next() noexcept {
        state ^= state << 13U;
        state ^= state >> 17U;
        state ^= state << 5U;
        return (static_cast<float>(state >> 8U) * (2.0f / 16777216.0f)) - 1.0f;
    }
};

class Reverb final : public EffectProcessor {
public:
    Reverb(const core::Effect& effect, double sampleRate)
        : EffectProcessor(effect), rate_(sampleRate),
          segment_(static_cast<int>(std::lround(kSegment * sampleRate))) {
        layOut();
        takeFirst();
        primed_ = true;
    }

    [[nodiscard]] bool followsTempo() const noexcept override { return true; }

    void tempo(double secondsPerWhole, bool snap) noexcept override {
        perWhole_ = secondsPerWhole;
        if (syncWholes_ > 0.0) {
            retunePreDelay(snap);
        }
    }

protected:
    void take(std::span<const double> values, bool snapping) noexcept override {
        const bool snap = snapping || !primed_;
        const auto type = static_cast<ReverbType>(
            std::min(static_cast<std::size_t>(values[RevP::kType]), kShapes.size() - 1));
        if (primed_ && type != type_) {
            type_ = type;
            clearState(); // another tank: from silence
        }
        type_ = type;
        const Shape& shape = kShapes[static_cast<std::size_t>(type)];
        const double size = reverbSize(values[RevP::kSpace]);
        size_.retune(size, snap);
        // Each loop's absorbent filter, for its length at the size it goes to.
        const ReverbDecays decays = reverbDecays(values);
        const ReverbLoops loops = reverbLoops(type, size, rate_);
        if (type == ReverbType::Plate) {
            for (std::size_t h = 0; h < 2; ++h) {
                const PlateLoop loop = plateLoop(h, size, rate_);
                const Shelves shelves = plateFilter(loop, decays, rate_);
                absorb_[2 * h].take(shelves.low);
                absorb_[(2 * h) + 1].take(shelves.high);
                // Each allpass in the tank loses what its delay does, inside
                // its own loop.
                keep_[2 * h].take(absorbentFilter(loop.modulated, decays, rate_, 1.0));
                keep_[(2 * h) + 1].take(absorbentFilter(loop.allpass, decays, rate_, 1.0));
            }
        } else {
            // The Hadamard matrix's 1/4 folded in.
            for (std::size_t l = 0; l < kReverbLines; ++l) {
                const Section s = absorbentFilter(loops.samples[l], decays, rate_, 0.25);
                b0_[l] = static_cast<float>(s.b0);
                b1_[l] = static_cast<float>(s.b1);
                b2_[l] = static_cast<float>(s.b2);
                a1_[l] = static_cast<float>(s.a1);
                a2_[l] = static_cast<float>(s.a2);
            }
        }
        // The pre-delay, in ms or in note values.
        preDelayMs_ = values[RevP::kPreDelay];
        syncWholes_ = syncWholes(values[RevP::kPreDelayNote]);
        retunePreDelay(snap);
        // The input's tone and cuts.
        const double brightness = values[RevP::kBrightness];
        bright_ =
            brightness >= 100.0
                ? 1.0f
                : static_cast<float>(1.0 - std::exp(-2.0 * std::numbers::pi * 1000.0 *
                                                    std::pow(20.0, brightness / 100.0) / rate_));
        lowCutOn_ = values[RevP::kLowCut] > 0.0;
        if (lowCutOn_) {
            lowCut_.tune(values[RevP::kLowCut], rate_);
        }
        highCutOn_ = values[RevP::kHighCut] < kNoHighCut;
        if (highCutOn_) {
            highCut_.tune(values[RevP::kHighCut], rate_);
        }
        // Near, the early reflections stand out; far, the tail.
        const double distance = values[RevP::kDistance] / 100.0;
        early_.retune(static_cast<double>(shape.earlyLevel) * (1.0 - (0.7 * distance)), snap);
        late_.retune(static_cast<double>(shape.lateLevel) * (0.75 + (0.25 * distance)), snap);
        width_.retune(values[RevP::kWidth] / 100.0, snap);
        mix_.retune(values[RevP::kMix] / 100.0, snap);
        depth_.retune(values[RevP::kModulation] / 100.0 * kMostDepth * rate_, snap);
        // The tail: the pre-delay, the early part, the diffusers, the
        // longest loop and the slowest band falling kTailDb.
        const double longest = std::max({decays.low, decays.mid, decays.high});
        const double most = std::max(static_cast<double>(size_.now), static_cast<double>(size_.to));
        const double loop =
            *std::max_element(loops.samples.begin(),
                              loops.samples.begin() + static_cast<std::ptrdiff_t>(loops.count)) *
            most / size;
        const double frames =
            static_cast<double>(std::max(preFrom_, preTo_)) +
            ((shape.early + shape.lateStart + 4.0 * kLongestDiffuser) * most * rate_ / 1000.0) +
            loop + (longest * kTailDb / 60.0 * rate_);
        tail_ = static_cast<std::int64_t>(std::ceil(frames)) + 1;
    }

    [[nodiscard]] bool changes() const noexcept override {
        return mix_.left > 0 || mix_.now > 0.0f;
    }

    [[nodiscard]] std::int64_t tailFrames() const noexcept override { return tail_; }

    void process(std::span<float> left, std::span<float> right) noexcept override {
        if (type_ == ReverbType::Plate) {
            runPlate(left, right);
        } else {
            runNetwork(left, right);
        }
    }

    void clear() noexcept override { clearState(); }

private:
    // The top of the high cut: there, none.
    static constexpr double kNoHighCut = 20000.0;

    // Carves the memory into its lines for the longest of everything at
    // this rate, once: the network's rows or the plate's tank (one or the
    // other), the pre-delay, the early line and the diffusers.
    void layOut() {
        const double ms = rate_ / 1000.0;
        rows_ = roundUp((kHallLongest * kMostSize * ms) + (kMostDepth * rate_) + 4.0);
        const std::size_t network = static_cast<std::size_t>(rows_) * kReverbLines;
        const double plate = rate_ / kPlateRate;
        std::array<std::uint32_t, kPlateLines> plateSizes{};
        std::size_t tank = 0;
        for (std::size_t h = 0; h < 2; ++h) {
            const PlateHalf& half = kPlateHalves[h];
            plateSizes[(4 * h) + 0] = roundUp((half.modulated * plate) + (kMostDepth * rate_));
            plateSizes[(4 * h) + 1] = roundUp(half.first * plate * kMostSize);
            plateSizes[(4 * h) + 2] = roundUp(half.allpass * plate);
            plateSizes[(4 * h) + 3] = roundUp(half.second * plate * kMostSize);
        }
        for (const std::uint32_t s : plateSizes) {
            tank += s;
        }
        tank = std::max(tank, network);
        const std::uint32_t pre = roundUp(kMostPreDelay * rate_);
        const std::uint32_t early = roundUp(kLongestEarly * kMostSize * ms);
        std::array<std::uint32_t, 8> diffusers{};
        for (std::size_t d = 0; d < 4; ++d) {
            diffusers[d] = roundUp(kDiffuseLeft[d] * ms);
            diffusers[4 + d] = roundUp(kDiffuseRight[d] * ms);
        }
        std::size_t total = tank + (2 * static_cast<std::size_t>(pre)) + (2 * early);
        for (const std::uint32_t s : diffusers) {
            total += s;
        }
        // Four floats more, to start the network's rows on 16 bytes.
        memory_.assign(total + 4, 0.0f);
        float* at = memory_.data();
        at += (16U - (reinterpret_cast<std::uintptr_t>(at) % 16U)) % 16U / sizeof(float);
        tank_ = at;
        std::size_t used = 0;
        for (std::size_t p = 0; p < kPlateLines; ++p) {
            plate_[p] = {.data = tank_ + used, .mask = plateSizes[p] - 1U};
            used += plateSizes[p];
        }
        at += tank;
        const auto carve = [&](std::uint32_t size) {
            const Line line{.data = at, .mask = size - 1U};
            at += size;
            return line;
        };
        pre_[0] = carve(pre);
        pre_[1] = carve(pre);
        earlyLine_[0] = carve(early);
        earlyLine_[1] = carve(early);
        for (std::size_t d = 0; d < 8; ++d) {
            diffuser_[d] = carve(diffusers[d]);
            diffuserDelay_[d] = static_cast<std::uint32_t>(
                std::lround((d < 4 ? kDiffuseLeft[d] : kDiffuseRight[d - 4]) * ms));
        }
        // The network's lines and the plate's lengths at size 1.
        for (std::size_t l = 0; l < kReverbLines; ++l) {
            roomLines_[l] = static_cast<float>(reverbLineMs(ReverbType::Room, l) * ms);
            hallLines_[l] = static_cast<float>(reverbLineMs(ReverbType::Hall, l) * ms);
        }
        for (std::size_t h = 0; h < 2; ++h) {
            const PlateHalf& half = kPlateHalves[h];
            plateLength_[(4 * h) + 0] = static_cast<float>(half.modulated * plate);
            plateLength_[(4 * h) + 1] = static_cast<float>(half.first * plate);
            plateLength_[(4 * h) + 2] = static_cast<float>(half.allpass * plate);
            plateLength_[(4 * h) + 3] = static_cast<float>(half.second * plate);
        }
        for (std::size_t r = 0; r < kReflections; ++r) {
            reflectionAt_[0][r] = kLeftReflections[r].at;
            reflectionAt_[1][r] = kRightReflections[r].at;
        }
    }

    void clearState() noexcept {
        std::ranges::fill(memory_, 0.0f);
        for (Line& line : plate_) {
            line.at = 0;
        }
        for (Line& line : pre_) {
            line.at = 0;
        }
        for (Line& line : earlyLine_) {
            line.at = 0;
        }
        for (Line& line : diffuser_) {
            line.at = 0;
        }
        row_ = 0;
        s1_ = {};
        s2_ = {};
        last_ = {};
        between_ = {};
        for (Biquad& b : absorb_) {
            b.s1 = 0.0f;
            b.s2 = 0.0f;
        }
        for (Biquad& b : keep_) {
            b.s1 = 0.0f;
            b.s2 = 0.0f;
        }
        cuts_ = {};
        brightState_ = {};
        random_ = {};
        from_ = {};
        to_ = {};
        segmentLeft_ = 0;
        // The pre-delay where it goes.
        preFrom_ = preTo_;
        fade_ = 0;
    }

    // The pre-delay in frames from its values and the tempo, gliding to it
    // or, with `snap`, at once.
    void retunePreDelay(bool snap) noexcept {
        const double seconds = std::min(
            syncWholes_ > 0.0 ? syncWholes_ * perWhole_ : preDelayMs_ / 1000.0, kMostPreDelay);
        const auto frames = static_cast<std::uint32_t>(std::llround(seconds * rate_));
        if (snap) {
            preFrom_ = frames;
            preTo_ = frames;
            fade_ = 0;
            return;
        }
        if (frames == preTo_) {
            return;
        }
        // Crossfaded from where it is heard to where it goes.
        preFrom_ = preTo_;
        preTo_ = frames;
        fade_ = kGlideFrames;
    }

    // A frame's input through the cuts and the brightness, into the
    // pre-delay and out of it into the early line.
    void front(float inLeft, float inRight) noexcept {
        const std::array<float, 2> in{inLeft, inRight};
        for (std::size_t side = 0; side < 2; ++side) {
            float x = in[side];
            if (lowCutOn_) {
                x = cuts_[side].high(lowCut_, x);
            }
            if (highCutOn_) {
                x = cuts_[2 + side].low(highCut_, x);
            }
            brightState_[side] = flush(brightState_[side] + (bright_ * (x - brightState_[side])));
            pre_[side].write(brightState_[side]);
            float out = pre_[side].tap(preTo_);
            if (fade_ > 0) {
                const float t = static_cast<float>(fade_) / static_cast<float>(kGlideFrames);
                out += t * (pre_[side].tap(preFrom_) - out);
            }
            earlyLine_[side].write(out);
        }
        if (fade_ > 0) {
            --fade_;
        }
    }

    // The early reflections at `size`, each side's.
    void reflections(float size, float early, float& outLeft, float& outRight) const noexcept {
        const float span = earlySpan_ * size;
        std::array<float, 2> sides{};
        for (std::size_t side = 0; side < 2; ++side) {
            const std::array<Reflection, kReflections>& taps =
                side == 0 ? kLeftReflections : kRightReflections;
            float sum = 0.0f;
            for (std::size_t r = 0; r < kReflections; ++r) {
                const Line& line = earlyLine_[taps[r].other ? 1 - side : side];
                sum += taps[r].gain * line.tap(reflectionAt_[side][r] * span);
            }
            sides[side] = sum * early;
        }
        outLeft = sides[0];
        outRight = sides[1];
    }

    // The same with the taps settle() worked out, while the size stands.
    void reflections(float early, float& outLeft, float& outRight) const noexcept {
        std::array<float, 2> sides{};
        for (std::size_t side = 0; side < 2; ++side) {
            const std::array<Reflection, kReflections>& taps =
                side == 0 ? kLeftReflections : kRightReflections;
            float sum = 0.0f;
            for (std::size_t r = 0; r < kReflections; ++r) {
                const Line& line = earlyLine_[taps[r].other ? 1 - side : side];
                sum += taps[r].gain * line.tap(reflectionTap_[side][r]);
            }
            sides[side] = sum * early;
        }
        outLeft = sides[0];
        outRight = sides[1];
    }

    // While the size stands, the taps it puts at whole samples: worked out
    // once for a run of frames instead of read between samples each frame.
    // A run never crosses a grid block a size glides over, so where it
    // stands does not depend on how the frames are split.
    void settle(float lateStart) noexcept {
        const float size = size_.now;
        const float span = earlySpan_ * size;
        for (std::size_t side = 0; side < 2; ++side) {
            for (std::size_t r = 0; r < kReflections; ++r) {
                reflectionTap_[side][r] =
                    static_cast<std::uint32_t>(std::lround(reflectionAt_[side][r] * span));
            }
        }
        lateTap_ = static_cast<std::uint32_t>(std::lround(lateStart * size));
        const auto scale = static_cast<float>(rate_ / kPlateRate);
        for (std::size_t side = 0; side < 2; ++side) {
            const std::array<PlateTap, 7>& taps = side == 0 ? kPlateLeft : kPlateRight;
            for (std::size_t t = 0; t < taps.size(); ++t) {
                const bool delay =
                    taps[t].line != PlateLine::AllpassA && taps[t].line != PlateLine::AllpassB;
                plateTap_[side][t] = static_cast<std::uint32_t>(
                    std::lround(taps[t].at * scale * (delay ? size : 1.0f)));
            }
        }
    }

    // The modulation's smooth step this frame, a new segment drawn at its
    // end.
    float modulationStep() noexcept {
        if (segmentLeft_ == 0) {
            from_ = to_;
            for (float& target : to_) {
                target = random_.next();
            }
            segmentLeft_ = segment_;
        }
        const float t = 1.0f - (static_cast<float>(segmentLeft_) / static_cast<float>(segment_));
        --segmentLeft_;
        return t * t * (3.0f - (2.0f * t));
    }

    // Each wet side: the early part and the tail, through the width, and
    // into the frame with the dry sound by the mix.
    void out(std::span<float> left, std::span<float> right, std::size_t i, float wetLeft,
             float wetRight, float dryLeft, float dryRight) noexcept {
        const float width = width_.next();
        const float mix = mix_.next();
        const float mid = 0.5f * (wetLeft + wetRight);
        const float side = 0.5f * (wetLeft - wetRight) * width;
        if (right.empty()) {
            left[i] = dryLeft + (mix * (mid - dryLeft));
            return;
        }
        left[i] = dryLeft + (mix * (mid + side - dryLeft));
        right[i] = dryRight + (mix * (mid - side - dryRight));
    }

    void runNetwork(std::span<float> left, std::span<float> right) noexcept {
        const Shape& shape = kShapes[static_cast<std::size_t>(type_)];
        earlySpan_ = static_cast<float>(shape.early * rate_ / 1000.0);
        const float lateStart = static_cast<float>(shape.lateStart * rate_ / 1000.0);
        const std::array<float, kReverbLines>& lengths =
            type_ == ReverbType::Room ? roomLines_ : hallLines_;
        // The network's state and coefficients in locals while it runs.
        std::array<F4, kVectors> b0{};
        std::array<F4, kVectors> b1{};
        std::array<F4, kVectors> b2{};
        std::array<F4, kVectors> a1{};
        std::array<F4, kVectors> a2{};
        std::array<F4, kVectors> s1{};
        std::array<F4, kVectors> s2{};
        std::array<F4, kVectors> length{};
        std::array<F4, kVectors> inLeft{};
        std::array<F4, kVectors> inRight{};
        std::array<F4, kVectors> outLeft{};
        std::array<F4, kVectors> outRight{};
        for (std::size_t v = 0; v < kVectors; ++v) {
            b0[v] = f4::loadu(&b0_[4 * v]);
            b1[v] = f4::loadu(&b1_[4 * v]);
            b2[v] = f4::loadu(&b2_[4 * v]);
            a1[v] = f4::loadu(&a1_[4 * v]);
            a2[v] = f4::loadu(&a2_[4 * v]);
            s1[v] = f4::loadu(&s1_[4 * v]);
            s2[v] = f4::loadu(&s2_[4 * v]);
            length[v] = f4::loadu(&lengths[4 * v]);
            inLeft[v] = f4::load(&kInLeft[4 * v]);
            inRight[v] = f4::load(&kInRight[4 * v]);
            outLeft[v] = f4::load(&kOutLeft[4 * v]);
            outRight[v] = f4::load(&kOutRight[4 * v]);
        }
        const F4 tiny = f4::all(kTiny);
        float* const tank = tank_;
        const std::uint32_t mask = rows_ - 1U;
        std::uint32_t row = row_;
        const std::array<float, 4> diffusion = shape.diffusion;
        alignas(16) std::array<float, kReverbLines> delays{};
        alignas(16) std::array<float, kReverbLines> read{};
        alignas(16) std::array<float, kReverbLines> newer{};
        alignas(16) std::array<float, kReverbLines> parts{};
        std::array<F4, kVectors> last{};
        for (std::size_t v = 0; v < kVectors; ++v) {
            last[v] = f4::loadu(&last_[4 * v]);
        }
        const F4 zero = f4::all(0.0f);
        const F4 two = f4::all(2.0f);
        const bool stereo = !right.empty();
        const bool steady = !size_.gliding();
        if (steady) {
            settle(lateStart);
        }
        for (std::size_t i = 0; i < left.size(); ++i) {
            const float dryLeft = left[i];
            const float dryRight = stereo ? right[i] : dryLeft;
            front(dryLeft, dryRight);
            const float size = size_.next();
            float earlyLeft = 0.0f;
            float earlyRight = 0.0f;
            // The tail's input, diffused.
            std::array<float, 2> late{};
            if (steady) {
                reflections(early_.next(), earlyLeft, earlyRight);
                late = {earlyLine_[0].tap(lateTap_), earlyLine_[1].tap(lateTap_)};
            } else {
                reflections(size, early_.next(), earlyLeft, earlyRight);
                late = {earlyLine_[0].tap(lateStart * size), earlyLine_[1].tap(lateStart * size)};
            }
            for (std::size_t side = 0; side < 2; ++side) {
                for (std::size_t d = 0; d < 4; ++d) {
                    const std::size_t at = (4 * side) + d;
                    late[side] =
                        allpass(diffuser_[at], diffuserDelay_[at], diffusion[d], late[side]);
                }
            }
            // Each line's delay: its length at the size, moved by the
            // modulation.
            const F4 step = f4::all(modulationStep());
            const F4 sizes = f4::all(size);
            const F4 depth = f4::all(depth_.next());
            for (std::size_t v = 0; v < kVectors; ++v) {
                const F4 from = f4::loadu(&from_[4 * v]);
                const F4 to = f4::loadu(&to_[4 * v]);
                f4::store(&delays[4 * v],
                          (length[v] * sizes) + (depth * (from + ((to - from) * step))));
            }
            // Read between samples, the row `delay` before this one: the
            // rows a whole sample and 1 + its part back, through a
            // first-order allpass (Between).
            for (std::size_t l = 0; l < kReverbLines; ++l) {
                const auto whole = static_cast<std::uint32_t>(delays[l]);
                parts[l] = delays[l] - static_cast<float>(whole);
                newer[l] = tank[(((row - whole + 1U) & mask) * kReverbLines) + l];
                read[l] = tank[(((row - whole) & mask) * kReverbLines) + l];
            }
            for (std::size_t v = 0; v < kVectors; ++v) {
                const F4 part = f4::load(&parts[4 * v]);
                const F4 eta = (zero - part) / (two + part);
                last[v] = f4::flushed(
                    (eta * (f4::load(&newer[4 * v]) - last[v])) + f4::load(&read[4 * v]), tiny);
                f4::store(&read[4 * v], last[v]);
            }
            // Each line's absorbent filter, the output's taps, the
            // Hadamard matrix and the input.
            std::array<F4, kVectors> y{};
            F4 sumLeft = f4::all(0.0f);
            F4 sumRight = f4::all(0.0f);
            for (std::size_t v = 0; v < kVectors; ++v) {
                const F4 x = f4::load(&read[4 * v]);
                const F4 out = (b0[v] * x) + s1[v];
                s1[v] = f4::flushed((b1[v] * x) - (a1[v] * out) + s2[v], tiny);
                s2[v] = f4::flushed((b2[v] * x) - (a2[v] * out), tiny);
                sumLeft = sumLeft + (out * outLeft[v]);
                sumRight = sumRight + (out * outRight[v]);
                y[v] = f4::hadamard(out);
            }
            const F4 lo = y[0] + y[1];
            const F4 lo2 = y[0] - y[1];
            const F4 hi = y[2] + y[3];
            const F4 hi2 = y[2] - y[3];
            const std::array<F4, kVectors> mixed{lo + hi, lo2 + hi2, lo - hi, lo2 - hi2};
            const F4 left4 = f4::all(late[0]);
            const F4 right4 = f4::all(late[1]);
            float* const into = tank + (static_cast<std::size_t>(row) * kReverbLines);
            for (std::size_t v = 0; v < kVectors; ++v) {
                f4::store(
                    into + (4 * v),
                    f4::flushed(mixed[v] + (inLeft[v] * left4) + (inRight[v] * right4), tiny));
            }
            row = (row + 1U) & mask;
            const float lateLevel = late_.next();
            out(left, right, i, earlyLeft + (lateLevel * f4::sum(sumLeft)),
                earlyRight + (lateLevel * f4::sum(sumRight)), dryLeft, dryRight);
        }
        row_ = row;
        for (std::size_t v = 0; v < kVectors; ++v) {
            f4::storeu(&s1_[4 * v], s1[v]);
            f4::storeu(&s2_[4 * v], s2[v]);
            f4::storeu(&last_[4 * v], last[v]);
        }
    }

    void runPlate(std::span<float> left, std::span<float> right) noexcept {
        const Shape& shape = kShapes[static_cast<std::size_t>(ReverbType::Plate)];
        earlySpan_ = static_cast<float>(shape.early * rate_ / 1000.0);
        const bool stereo = !right.empty();
        const auto scale = static_cast<float>(rate_ / kPlateRate);
        const bool steady = !size_.gliding();
        if (steady) {
            settle(0.0f);
        }
        for (std::size_t i = 0; i < left.size(); ++i) {
            const float dryLeft = left[i];
            const float dryRight = stereo ? right[i] : dryLeft;
            front(dryLeft, dryRight);
            const float size = size_.next();
            float earlyLeft = 0.0f;
            float earlyRight = 0.0f;
            if (steady) {
                reflections(early_.next(), earlyLeft, earlyRight);
            } else {
                reflections(size, early_.next(), earlyLeft, earlyRight);
            }
            // Mono into the tank, diffused.
            float x = 0.5f * (earlyLine_[0].tap(0U) + earlyLine_[1].tap(0U));
            for (std::size_t d = 0; d < 4; ++d) {
                x = allpass(diffuser_[d], diffuserDelay_[d], shape.diffusion[d], x);
            }
            const float step = modulationStep();
            const float depth = depth_.next();
            // The tank's ends from before, each fed into the other half.
            const float endA = between_[2].read(plate_[3], (plateLength_[3] * size) - 1.0f);
            const float endB = between_[5].read(plate_[7], (plateLength_[7] * size) - 1.0f);
            const std::array<float, 2> ends{endB, endA};
            for (std::size_t h = 0; h < 2; ++h) {
                const std::size_t at = 4 * h;
                const float moved = depth * (from_[h] + ((to_[h] - from_[h]) * step));
                float y = allpass(plate_[at], between_[3 * h], plateLength_[at] + moved,
                                  kPlateModulated, keep_[2 * h], x + ends[h]);
                plate_[at + 1].write(flush(y));
                y = absorb_[(2 * h) + 1].run(absorb_[2 * h].run(
                    between_[(3 * h) + 1].read(plate_[at + 1], plateLength_[at + 1] * size)));
                y = allpass(plate_[at + 2],
                            static_cast<std::uint32_t>(std::lround(plateLength_[at + 2])),
                            kPlateSecond, keep_[(2 * h) + 1], y);
                plate_[at + 3].write(flush(y));
            }
            std::array<float, 2> wet{};
            for (std::size_t side = 0; side < 2 && steady; ++side) {
                const std::array<PlateTap, 7>& taps = side == 0 ? kPlateLeft : kPlateRight;
                for (std::size_t t = 0; t < taps.size(); ++t) {
                    wet[side] +=
                        taps[t].sign * plate_[plateIndex(taps[t].line)].tap(plateTap_[side][t]);
                }
            }
            for (std::size_t side = 0; side < 2 && !steady; ++side) {
                for (const PlateTap& tap : side == 0 ? kPlateLeft : kPlateRight) {
                    const bool delay =
                        tap.line != PlateLine::AllpassA && tap.line != PlateLine::AllpassB;
                    wet[side] += tap.sign * plate_[plateIndex(tap.line)].tap(tap.at * scale *
                                                                             (delay ? size : 1.0f));
                }
            }
            const float lateLevel = late_.next() * kPlateOut;
            out(left, right, i, earlyLeft + (lateLevel * wet[0]), earlyRight + (lateLevel * wet[1]),
                dryLeft, dryRight);
        }
    }

    [[nodiscard]] static constexpr std::size_t plateIndex(PlateLine which) noexcept {
        switch (which) {
        case PlateLine::FirstA:
            return 1;
        case PlateLine::AllpassA:
            return 2;
        case PlateLine::SecondA:
            return 3;
        case PlateLine::FirstB:
            return 5;
        case PlateLine::AllpassB:
            return 6;
        case PlateLine::SecondB:
            return 7;
        }
        return 1;
    }

    static constexpr std::size_t kPlateLines = 8;
    static constexpr double kHallLongest = 97.0;

    double rate_;
    int segment_;
    bool primed_ = false;
    ReverbType type_ = ReverbType::Hall;
    std::int64_t tail_ = 0;
    // Values as taken.
    double preDelayMs_ = 0.0;
    double syncWholes_ = 0.0;
    double perWhole_ = 2.0; // 120 quarter notes a minute until the song says
    float bright_ = 1.0f;
    bool lowCutOn_ = false;
    bool highCutOn_ = false;
    Cut lowCut_{};
    Cut highCut_{};
    Glide size_{};
    Glide early_{};
    Glide late_{};
    Glide width_{};
    Glide mix_{};
    Glide depth_{};
    std::uint32_t preFrom_ = 0;
    std::uint32_t preTo_ = 0;
    int fade_ = 0;
    // The network's absorbent filters, a line per lane.
    std::array<float, kReverbLines> b0_{};
    std::array<float, kReverbLines> b1_{};
    std::array<float, kReverbLines> b2_{};
    std::array<float, kReverbLines> a1_{};
    std::array<float, kReverbLines> a2_{};
    std::array<float, kReverbLines> s1_{};
    std::array<float, kReverbLines> s2_{};
    std::array<float, kReverbLines> last_{}; // each line's read between samples
    std::array<float, kReverbLines> roomLines_{};
    std::array<float, kReverbLines> hallLines_{};
    // The modulation's segment: from where to where, a line per lane.
    std::array<float, kReverbLines> from_{};
    std::array<float, kReverbLines> to_{};
    int segmentLeft_ = 0;
    Random random_{};
    // The plate's.
    std::array<Biquad, 4> absorb_{}; // each half's low and high shelf
    // What each of the tank's allpasses keeps a pass, inside its loop: each
    // half's two.
    std::array<Biquad, 4> keep_{};
    // Its reads between samples in the tank: each half's modulated allpass,
    // first delay and end.
    std::array<Between, 6> between_{};
    std::array<float, kPlateLines> plateLength_{};
    // The memory every line is carved from, allocated once.
    std::vector<float> memory_;
    float* tank_ = nullptr;
    std::uint32_t rows_ = 0;
    std::uint32_t row_ = 0;
    std::array<Line, kPlateLines> plate_{};
    std::array<Line, 2> pre_{};
    std::array<Line, 2> earlyLine_{};
    std::array<Line, 8> diffuser_{};
    std::array<std::uint32_t, 8> diffuserDelay_{};
    std::array<std::array<float, kReflections>, 2> reflectionAt_{};
    float earlySpan_ = 0.0f;
    // Where the taps stand while the size does (settle()).
    std::array<std::array<std::uint32_t, kReflections>, 2> reflectionTap_{};
    std::uint32_t lateTap_ = 0;
    std::array<std::array<std::uint32_t, 7>, 2> plateTap_{};
    std::array<CutState, 4> cuts_{};
    std::array<float, 2> brightState_{};
};

} // namespace

std::unique_ptr<EffectProcessor> makeReverb(const core::Effect& effect, double sampleRate) {
    return std::make_unique<Reverb>(effect, sampleRate);
}

} // namespace ghostnote::audio::detail
