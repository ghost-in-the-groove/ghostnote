// SPDX-License-Identifier: AGPL-3.0-or-later
// The delay (ADR-0346), measured through the chain: its echoes exact to the
// sample in ms and in note values at several tempi, moving to a new tempo or
// a new time without a click, falling by the feedback each repeat and losing
// what the cuts take, bouncing between the sides in ping-pong, its room
// bounded, no denormal numbers and no NaN, silence after its tail, and its
// output whatever the blocks; its warm or tape character keeping the echoes
// on time and never raising a repeat, the wow's wobble and a glide's slide
// (ADR-0412, section 7); and its echoes ducked while the input plays, the
// loop and the tail left as they are (section 8).
#include <ghostnote/audio/effect_chain.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tempo.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <initializer_list>
#include <limits>
#include <numbers>
#include <optional>
#include <span>
#include <utility>
#include <vector>

using ghostnote::audio::EffectChain;
using ghostnote::audio::EffectLane;
using ghostnote::audio::Sequence;
using ghostnote::audio::TempoPoint;
using ghostnote::core::DelayMode;
using ghostnote::core::Effect;
using ghostnote::core::EffectKind;
using ghostnote::core::TempoSync;
using P = ghostnote::core::DelayParameter;

namespace {

constexpr double kRate = 48000.0;

// A delay with `values` set by their places, the rest at their defaults but
// the time in ms, no feedback and no cuts: one clean echo.
Effect delay(std::initializer_list<std::pair<std::size_t, double>> values) {
    Effect effect = Effect::of(EffectKind::Delay);
    effect.values[P::kTimeNote] = static_cast<double>(TempoSync::Off);
    effect.values[P::kFeedback] = 0.0;
    effect.values[P::kLowCut] = 0.0;
    effect.values[P::kHighCut] = 20000.0;
    for (const auto& [p, value] : values) {
        effect.values[p] = value;
    }
    return effect;
}

double noteOf(TempoSync sync) {
    return static_cast<double>(sync);
}

// Stereo frames.
struct Frames {
    std::vector<float> left;
    std::vector<float> right;
};

Frames silence(std::size_t frames) {
    return {.left = std::vector<float>(frames, 0.0f), .right = std::vector<float>(frames, 0.0f)};
}

// Runs `chain` over `frames` in blocks of `block`, as the song's frames from
// 0 on.
void run(EffectChain& chain, Frames& frames, std::size_t block = 512) {
    for (std::size_t at = 0; at < frames.left.size(); at += block) {
        const std::size_t n = std::min(block, frames.left.size() - at);
        chain.process(std::span(frames.left).subspan(at, n), std::span(frames.right).subspan(at, n),
                      static_cast<std::int64_t>(at), false);
    }
}

// The first frame from `from` on that is not silent on either side.
std::optional<std::size_t> firstSound(const Frames& frames, std::size_t from = 0) {
    for (std::size_t i = from; i < frames.left.size(); ++i) {
        if (frames.left[i] != 0.0f || frames.right[i] != 0.0f) {
            return i;
        }
    }
    return std::nullopt;
}

// The frames of a song of `measures` measures of 4/4 at `quarters` quarter
// notes a minute, then, from measure `change` on, `then`.
std::vector<TempoPoint> tempi(double quarters, std::size_t measures = 8, std::size_t change = 0,
                              double then = 0.0) {
    ghostnote::core::Song song;
    song.appendMeasures(measures);
    song.setStartTempo(ghostnote::core::Tempo(quarters));
    if (change > 0) {
        song.measureHeader(change).tempoChanges.push_back(
            ghostnote::core::TempoChange{.tempo = ghostnote::core::Tempo(then)});
    }
    const Sequence sequence(song);
    return {sequence.tempi().begin(), sequence.tempi().end()};
}

// The most the second difference of `x` moves over [from, to): what a click
// or a step stands out by, against a sine's amplitude times its frequency
// squared.
double roughness(std::span<const float> x, std::size_t from, std::size_t to) {
    double most = 0.0;
    for (std::size_t i = std::max<std::size_t>(from, 1); i + 1 < to; ++i) {
        const double d = static_cast<double>(x[i + 1]) - (2.0 * static_cast<double>(x[i])) +
                         static_cast<double>(x[i - 1]);
        most = std::max(most, std::abs(d));
    }
    return most;
}

// A sine of `amplitude` at `frequency` on both sides.
Frames sine(std::size_t frames, double frequency, float amplitude) {
    Frames out = silence(frames);
    for (std::size_t i = 0; i < frames; ++i) {
        const auto x = amplitude * static_cast<float>(std::sin(2.0 * std::numbers::pi * frequency *
                                                               static_cast<double>(i) / kRate));
        out.left[i] = x;
        out.right[i] = x;
    }
    return out;
}

} // namespace

TEST_CASE("Delay: its echo comes at the time in ms, exact to the sample",
          "[audio][effects][delay]") {
    const double rate = GENERATE(44100.0, 48000.0);
    for (const double ms : {1.0, 7.0, 23.5, 250.0, 1000.0, 2000.0}) {
        EffectChain chain(std::vector{delay({{P::kTime, ms}})}, rate);
        const auto at = static_cast<std::size_t>(std::llround(ms * rate / 1000.0));
        Frames out = silence(at + 1000);
        out.left[100] = 1.0f;
        out.right[100] = 0.5f;
        for (std::size_t from = 0; from < out.left.size(); from += 512) {
            const std::size_t n = std::min<std::size_t>(512, out.left.size() - from);
            chain.process(std::span(out.left).subspan(from, n),
                          std::span(out.right).subspan(from, n));
        }
        INFO(std::format("{} ms at {} Hz", ms, rate));
        // One echo, all wet: the impulse itself, moved.
        CHECK(firstSound(out) == 100 + at);
        CHECK(out.left[100 + at] == 1.0f);
        CHECK(out.right[100 + at] == 0.5f);
        CHECK_FALSE(firstSound(out, 101 + at).has_value());
    }
}

TEST_CASE("Delay: in note values its echo follows the tempo, at several tempi",
          "[audio][effects][delay]") {
    const double quarters = GENERATE(45.0, 60.0, 97.0, 120.0, 180.0);
    const auto note =
        GENERATE(TempoSync::SixtyFourth, TempoSync::SixteenthTriplet, TempoSync::DottedEighth,
                 TempoSync::Quarter, TempoSync::DottedHalf, TempoSync::Whole);
    const std::vector<TempoPoint> song = tempi(quarters);
    const double perWhole = 240.0 / quarters;
    const double wholes = ghostnote::core::tempoSyncLength(note)->toDouble();
    EffectChain chain(std::vector{delay({{P::kTimeNote, noteOf(note)}})}, kRate, {}, song);
    REQUIRE(chain.moves());
    // A whole note stops at 4 s: at 45 quarter notes a minute it is 5.33 s.
    const auto at =
        static_cast<std::size_t>(std::llround(std::min(wholes * perWhole, 4.0) * kRate));
    Frames out = silence(at + 3000);
    out.left[1000] = 1.0f;
    run(chain, out, 333);
    INFO(std::format("{} at quarter = {}", ghostnote::core::nameOf(note), quarters));
    CHECK(firstSound(out) == 1000 + at);
    CHECK(out.left[1000 + at] == 1.0f);
}

TEST_CASE("Delay: a tempo change moves its echoes to the new tempo, without a click",
          "[audio][effects][delay]") {
    // Two measures of 4/4 at quarter = 120 (4 s), then quarter = 80.
    const std::vector<TempoPoint> song = tempi(120.0, 8, 2, 80.0);
    const auto note = GENERATE(TempoSync::Sixteenth, TempoSync::DottedEighth, TempoSync::Quarter);
    const double wholes = ghostnote::core::tempoSyncLength(note)->toDouble();
    const auto frames = [&](double perWhole) {
        return static_cast<std::size_t>(std::llround(wholes * perWhole * kRate));
    };
    const auto change = static_cast<std::size_t>(4.0 * kRate);
    INFO(ghostnote::core::nameOf(note));
    // An impulse on each side of the change: each echo at its own tempo.
    {
        EffectChain chain(std::vector{delay({{P::kTimeNote, noteOf(note)}})}, kRate, {}, song);
        Frames out = silence(static_cast<std::size_t>(9.0 * kRate));
        const auto before = static_cast<std::size_t>(1.0 * kRate);
        const auto after = static_cast<std::size_t>(6.0 * kRate);
        out.left[before] = 1.0f;
        out.left[after] = 1.0f;
        run(chain, out, 333);
        CHECK(firstSound(out) == before + frames(2.0));
        CHECK(firstSound(out, before + frames(2.0) + 1) == after + frames(3.0));
    }
    // A sine through the change: the echoes cross from one time to the other
    // as smoothly as the sine itself moves.
    {
        EffectChain chain(std::vector{delay({{P::kTimeNote, noteOf(note)}})}, kRate, {}, song);
        constexpr double kFrequency = 220.0;
        constexpr float kAmplitude = 0.5f;
        Frames out = sine(static_cast<std::size_t>(5.0 * kRate), kFrequency, kAmplitude);
        run(chain, out, 333);
        const double w = 2.0 * std::numbers::pi * kFrequency / kRate;
        const double smooth = static_cast<double>(kAmplitude) * w * w;
        const double rough = roughness(out.left, change - 4800, change + 4800);
        INFO(std::format("{:.6f} against a sine's {:.6f}", rough, smooth));
        CHECK(rough < 1.5 * smooth);
        CHECK(roughness(out.right, change - 4800, change + 4800) < 1.5 * smooth);
    }
}

TEST_CASE("Delay: a time in ms that changes during the song makes no click",
          "[audio][effects][delay]") {
    // From 120 ms gliding to 400 ms over half a second, then at once to 90 ms.
    Effect effect = delay({{P::kTime, 120.0}, {P::kFeedback, 40.0}});
    effect.changes.push_back({.parameter = P::kTime, .value = 120.0});
    const std::vector<EffectLane> lanes{{.effect = 0,
                                         .parameter = P::kTime,
                                         .points = {{.time = 1.0, .value = 120.0, .gradual = true},
                                                    {.time = 1.5, .value = 400.0},
                                                    {.time = 2.5, .value = 90.0}}}};
    EffectChain chain(std::vector{effect}, kRate, lanes);
    REQUIRE(chain.moves());
    constexpr double kFrequency = 330.0;
    constexpr float kAmplitude = 0.25f;
    Frames out = sine(static_cast<std::size_t>(3.5 * kRate), kFrequency, kAmplitude);
    run(chain, out, 441);
    // The feedback adds echoes at up to 1 / (1 - 0.4) of the sine.
    const double w = 2.0 * std::numbers::pi * kFrequency / kRate;
    const double smooth = static_cast<double>(kAmplitude) / 0.6 * w * w;
    const auto from = static_cast<std::size_t>(0.9 * kRate);
    const double rough = roughness(out.left, from, out.left.size());
    INFO(std::format("{:.6f} against a sine's {:.6f}", rough, smooth));
    CHECK(rough < 1.5 * smooth);
}

TEST_CASE("Delay: each echo is the feedback's share of the last", "[audio][effects][delay]") {
    const double feedback = GENERATE(10.0, 50.0, 95.0);
    const auto mode = GENERATE(DelayMode::Stereo, DelayMode::PingPong);
    constexpr double kMs = 50.0;
    const auto step = static_cast<std::size_t>(kMs * kRate / 1000.0);
    EffectChain chain(
        std::vector{delay(
            {{P::kTime, kMs}, {P::kFeedback, feedback}, {P::kMode, static_cast<double>(mode)}})},
        kRate);
    Frames out = silence(12 * step);
    out.left[0] = 1.0f;
    out.right[0] = 1.0f;
    run(chain, out);
    INFO(std::format("{} % {}", feedback, ghostnote::core::nameOf(mode)));
    const auto g = static_cast<float>(feedback / 100.0);
    // Down to 100 dB below the first, where its tail ends.
    float level = 1.0f;
    for (std::size_t k = 1; k < 12 && level >= 1e-5f; ++k) {
        const std::size_t at = k * step;
        if (mode == DelayMode::PingPong) {
            // From the left, then from one side to the other.
            const bool onLeft = k % 2 == 1;
            CHECK(std::abs((onLeft ? out.left : out.right)[at] - level) <= 1e-6f * level);
            CHECK((onLeft ? out.right : out.left)[at] == 0.0f);
        } else {
            CHECK(std::abs(out.left[at] - level) <= 1e-6f * level);
            CHECK(std::abs(out.right[at] - level) <= 1e-6f * level);
        }
        // Nothing between the echoes.
        CHECK_FALSE(firstSound(out, at + 1).value_or(out.left.size()) < at + step);
        level *= g;
    }
}

TEST_CASE("Delay: the cuts take the lows and the highs from each repeat",
          "[audio][effects][delay]") {
    constexpr double kMs = 100.0;
    const auto step = static_cast<std::size_t>(kMs * kRate / 1000.0);
    EffectChain chain(
        std::vector{delay(
            {{P::kTime, kMs}, {P::kFeedback, 90.0}, {P::kLowCut, 300.0}, {P::kHighCut, 5000.0}})},
        kRate);
    Frames out = silence(6 * step);
    out.left[0] = 1.0f;
    run(chain, out);
    // Each echo's energy: each repeat loses more than the feedback takes,
    // but not much more once the first passes have taken the ends.
    const auto energy = [&](std::size_t k) {
        double sum = 0.0;
        for (std::size_t i = k * step; i < (k + 1) * step; ++i) {
            sum += static_cast<double>(out.left[i]) * static_cast<double>(out.left[i]);
        }
        return sum;
    };
    double last = energy(1);
    REQUIRE(last > 0.0);
    for (std::size_t k = 2; k < 6; ++k) {
        const double now = energy(k);
        INFO(std::format("echo {}: {:.2f} dB of the last", k, 10.0 * std::log10(now / last)));
        CHECK(now < last * 0.81);
        CHECK(now > last * 0.81 * 0.5);
        last = now;
    }
}

TEST_CASE("Delay: no denormal numbers, no NaN, and silence once its tail has run",
          "[audio][effects][delay]") {
    const auto mode = GENERATE(DelayMode::Stereo, DelayMode::PingPong);
    EffectChain chain(std::vector{delay({{P::kTime, 20.0},
                                         {P::kFeedback, 95.0},
                                         {P::kMode, static_cast<double>(mode)},
                                         {P::kLowCut, 2000.0},
                                         {P::kHighCut, 1000.0}})},
                      kRate);
    // Silence in, silence out.
    Frames quiet = silence(4096);
    run(chain, quiet);
    CHECK(std::ranges::all_of(quiet.left, [](float x) { return x == 0.0f; }));
    CHECK_FALSE(chain.awake());
    // A loud burst, then a long silence: the feedback and the cuts take it
    // down through the smallest floats without reaching a denormal one.
    const auto frames = static_cast<std::size_t>(12.0 * kRate);
    Frames out = silence(frames);
    for (std::size_t i = 0; i < 2000; ++i) {
        out.left[i] = (i % 7 < 3) ? 8.0f : -8.0f;
        out.right[i] = 1e-30f;
    }
    run(chain, out, 256);
    std::size_t last = 0;
    bool finite = true;
    bool denormal = false;
    for (std::size_t i = 0; i < frames; ++i) {
        for (const float x : {out.left[i], out.right[i]}) {
            finite = finite && std::isfinite(x);
            denormal = denormal || (x != 0.0f && std::abs(x) < std::numeric_limits<float>::min());
            if (x != 0.0f) {
                last = i;
            }
        }
    }
    CHECK(finite);
    CHECK_FALSE(denormal);
    // It ran out its tail (about 226 echoes of 20 ms) and fell asleep.
    INFO(std::format("ran {:.2f} s", static_cast<double>(last) / kRate));
    CHECK(last + 1 < frames);
    CHECK_FALSE(chain.awake());
}

TEST_CASE("Delay: every echo down to 100 dB below the first is heard before it sleeps",
          "[audio][effects][delay]") {
    const double feedback = GENERATE(0.0, 30.0, 80.0);
    constexpr double kMs = 30.0;
    const auto step = static_cast<std::size_t>(kMs * kRate / 1000.0);
    EffectChain chain(std::vector{delay({{P::kTime, kMs}, {P::kFeedback, feedback}})}, kRate);
    const auto frames = static_cast<std::size_t>(4.0 * kRate);
    Frames out = silence(frames);
    out.left[0] = 1.0f;
    run(chain, out, 256);
    CHECK_FALSE(chain.awake());
    const double g = feedback / 100.0;
    std::size_t heard = 0;
    for (double level = 1.0; level >= 1e-5; level *= g) {
        const std::size_t at = (heard + 1) * step;
        INFO(std::format("{} %: echo {} of {:.1f} dB", feedback, heard + 1,
                         20.0 * std::log10(level)));
        REQUIRE(at < frames);
        CHECK(std::abs(static_cast<double>(out.left[at]) - level) <= 1e-4 * level);
        ++heard;
        if (g == 0.0) {
            break;
        }
    }
    CHECK(heard > 0);
}

TEST_CASE("Delay: its output does not depend on how the frames are split into blocks",
          "[audio][effects][delay]") {
    const auto mode = GENERATE(DelayMode::Stereo, DelayMode::PingPong);
    // A tempo change, a feedback and a mix gliding, the mode changing.
    Effect effect = delay({{P::kTimeNote, noteOf(TempoSync::EighthTriplet)},
                           {P::kFeedback, 60.0},
                           {P::kMode, static_cast<double>(mode)},
                           {P::kLowCut, 150.0},
                           {P::kHighCut, 7000.0},
                           {P::kWidth, 70.0},
                           {P::kMix, 50.0}});
    effect.changes.push_back({.parameter = P::kFeedback, .value = 60.0});
    effect.changes.push_back({.parameter = P::kMix, .value = 50.0});
    const std::vector<EffectLane> lanes{
        {.effect = 0,
         .parameter = P::kFeedback,
         .points = {{.time = 0.5, .value = 10.0, .gradual = true}, {.time = 1.5, .value = 80.0}}},
        {.effect = 0, .parameter = P::kMix, .points = {{.time = 2.1, .value = 90.0}}}};
    const std::vector<TempoPoint> song = tempi(150.0, 8, 1, 70.0);
    const auto frames = static_cast<std::size_t>(3.0 * kRate);
    Frames in = silence(frames);
    std::uint32_t state = 12345;
    for (const std::size_t start : {std::size_t{1000}, static_cast<std::size_t>(1.7 * kRate)}) {
        for (std::size_t i = start; i < start + 4000; ++i) {
            state = (state * 1664525U) + 1013904223U;
            in.left[i] = (static_cast<float>(state >> 8U) / 16777216.0f) - 0.5f;
            in.right[i] = 0.5f * in.left[i];
        }
    }
    const auto through = [&](std::size_t block) {
        Frames out = in;
        EffectChain chain(std::vector{effect}, kRate, lanes, song);
        run(chain, out, block);
        return out;
    };
    const Frames whole = through(frames);
    for (const std::size_t block :
         {std::size_t{7}, std::size_t{37}, std::size_t{512}, std::size_t{2048}}) {
        INFO("blocks of " << block);
        const Frames split = through(block);
        CHECK(split.left == whole.left);
        CHECK(split.right == whole.right);
    }
}

TEST_CASE("Delay: on a mono chain it echoes the one side", "[audio][effects][delay]") {
    const auto mode = GENERATE(DelayMode::Stereo, DelayMode::PingPong);
    const Effect effect = delay({{P::kTime, 40.0},
                                 {P::kFeedback, 60.0},
                                 {P::kMode, static_cast<double>(mode)},
                                 {P::kLowCut, 200.0},
                                 {P::kHighCut, 6000.0},
                                 {P::kMix, 70.0}});
    EffectChain mono(std::vector{effect}, kRate);
    EffectChain stereo(std::vector{delay({{P::kTime, 40.0},
                                          {P::kFeedback, 60.0},
                                          {P::kLowCut, 200.0},
                                          {P::kHighCut, 6000.0},
                                          {P::kMix, 70.0}})},
                       kRate);
    Frames in = sine(24000, 440.0, 0.3f);
    std::vector<float> left = in.left;
    mono.process(left, {});
    stereo.process(in.left, in.right);
    // As a stereo delay's left side, for any mode.
    double most = 0.0;
    for (std::size_t i = 0; i < left.size(); ++i) {
        most = std::max(most,
                        std::abs(static_cast<double>(left[i]) - static_cast<double>(in.left[i])));
    }
    CHECK(most < 1e-6);
}

TEST_CASE("Delay: its width narrows the echoes to their middle", "[audio][effects][delay]") {
    // Ping-pong echoes alternate sides; at width 0 both sides hold their
    // middle, at 50 % the far side half of what the near side loses.
    constexpr double kMs = 25.0;
    const auto step = static_cast<std::size_t>(kMs * kRate / 1000.0);
    for (const double width : {0.0, 50.0}) {
        EffectChain chain(std::vector{delay({{P::kTime, kMs},
                                             {P::kMode, static_cast<double>(DelayMode::PingPong)},
                                             {P::kFeedback, 50.0},
                                             {P::kWidth, width}})},
                          kRate);
        Frames out = silence(4 * step);
        out.left[0] = 1.0f;
        out.right[0] = 1.0f;
        run(chain, out);
        const float w = static_cast<float>(width / 100.0);
        CHECK(std::abs(out.left[step] - (0.5f * (1.0f + w))) < 1e-6f);
        CHECK(std::abs(out.right[step] - (0.5f * (1.0f - w))) < 1e-6f);
    }
}

// ADR-0412, section 7: a warm or tape character in the loop, wow, a time that
// glides.

namespace {

using ghostnote::core::DelayCharacter;

double characterOf(DelayCharacter character) {
    return static_cast<double>(character);
}

// The RMS of `x` over [from, to).
double rms(std::span<const float> x, std::size_t from, std::size_t to) {
    double sum = 0.0;
    for (std::size_t i = from; i < to; ++i) {
        sum += static_cast<double>(x[i]) * static_cast<double>(x[i]);
    }
    return std::sqrt(sum / static_cast<double>(to - from));
}

// The frame of the largest sample of `x` over [from, to).
std::size_t loudest(std::span<const float> x, std::size_t from, std::size_t to) {
    std::size_t at = from;
    for (std::size_t i = from; i < to; ++i) {
        if (std::abs(x[i]) > std::abs(x[at])) {
            at = i;
        }
    }
    return at;
}

// The most a period of `x`, from one upward zero crossing to the next
// (between the samples), strays from `period` over [from, to), as a share.
double periodSpread(std::span<const float> x, std::size_t from, std::size_t to, double period) {
    double last = -1.0;
    double most = 0.0;
    for (std::size_t i = from + 1; i < to; ++i) {
        if (x[i - 1] < 0.0f && x[i] >= 0.0f) {
            const double a = static_cast<double>(x[i - 1]);
            const double b = static_cast<double>(x[i]);
            const double crossing = static_cast<double>(i - 1) + (a / (a - b));
            if (last >= 0.0) {
                most = std::max(most, std::abs((crossing - last) / period - 1.0));
            }
            last = crossing;
        }
    }
    return most;
}

} // namespace

TEST_CASE("Delay: clean, with no wow and no glide, the drive changes nothing",
          "[audio][effects][delay][character]") {
    const auto through = [](double drive) {
        EffectChain chain(std::vector{delay({{P::kTime, 30.0},
                                             {P::kFeedback, 70.0},
                                             {P::kLowCut, 150.0},
                                             {P::kHighCut, 7000.0},
                                             {P::kDrive, drive}})},
                          kRate);
        Frames out = sine(24000, 440.0, 0.5f);
        run(chain, out, 300);
        return out;
    };
    const Frames base = through(6.0);
    const Frames driven = through(24.0);
    CHECK(base.left == driven.left);
    CHECK(base.right == driven.right);
}

TEST_CASE("Delay: a warm or tape character's echo still comes at the time",
          "[audio][effects][delay][character]") {
    const auto character = GENERATE(DelayCharacter::Warm, DelayCharacter::Tape);
    const double ms = GENERATE(1.0, 23.5, 375.0);
    EffectChain chain(std::vector{delay({{P::kTime, ms}, {P::kCharacter, characterOf(character)}})},
                      kRate);
    CHECK(chain.latency() == 0);
    const auto at = static_cast<std::size_t>(std::llround(ms * kRate / 1000.0));
    // Warmed on silence first, then a click: its echo's peak where a clean
    // delay puts it, within a frame of the core's filters.
    constexpr std::size_t kWarm = 4096;
    Frames out = silence(kWarm + at + 600);
    out.left[kWarm] = 0.5f;
    out.right[kWarm] = 0.5f;
    run(chain, out);
    INFO(std::format("{} at {} ms", ghostnote::core::nameOf(character), ms));
    const std::size_t peak = loudest(out.left, kWarm + 1, out.left.size());
    CHECK(peak + 1 >= kWarm + at);
    CHECK(peak <= kWarm + at + 1);
}

TEST_CASE("Delay: in the loop the character never raises a repeat, and holds loud ones down",
          "[audio][effects][delay][character]") {
    const auto character = GENERATE(DelayCharacter::Warm, DelayCharacter::Tape);
    constexpr double kMs = 100.0;
    const auto step = static_cast<std::size_t>(kMs * kRate / 1000.0);
    // 90 % feedback, no cuts, the most drive.
    const auto echoes = [&](float amplitude) {
        EffectChain chain(std::vector{delay({{P::kTime, kMs},
                                             {P::kFeedback, 90.0},
                                             {P::kCharacter, characterOf(character)},
                                             {P::kDrive, 24.0}})},
                          kRate);
        // A burst of 1 kHz, 40 ms long.
        Frames out = silence(8 * step);
        for (std::size_t i = 0; i < 1920; ++i) {
            const auto x = amplitude * static_cast<float>(std::sin(2.0 * std::numbers::pi * 1000.0 *
                                                                   static_cast<double>(i) / kRate));
            out.left[i] = x;
            out.right[i] = x;
        }
        run(chain, out);
        std::vector<double> levels;
        for (std::size_t k = 1; k < 8; ++k) {
            levels.push_back(rms(out.left, k * step, (k * step) + 2400));
        }
        return levels;
    };
    INFO(ghostnote::core::nameOf(character));
    // Quiet, each repeat is about the feedback's share of the last, never
    // more.
    const std::vector<double> quiet = echoes(0.002f);
    for (std::size_t k = 1; k < quiet.size(); ++k) {
        const double share = quiet[k] / quiet[k - 1];
        INFO(std::format("quiet, echo {}: {:.4f} of the last", k + 1, share));
        CHECK(share <= 0.9 * 1.001);
        CHECK(share > 0.9 * 0.9);
    }
    // Loud, each is held below the feedback's share until it is quiet.
    const std::vector<double> loud = echoes(1.0f);
    const double first = loud[1] / loud[0];
    INFO(std::format("loud: {:.4f} of the first", first));
    CHECK(first < 0.9 * 0.9);
    for (std::size_t k = 1; k < loud.size(); ++k) {
        CHECK(loud[k] <= loud[k - 1] * 0.9 * 1.001);
    }
}

TEST_CASE("Delay: driven hardest with no cuts, wow and a slide, its tail ends",
          "[audio][effects][delay][character]") {
    const auto character = GENERATE(DelayCharacter::Warm, DelayCharacter::Tape);
    const auto mode = GENERATE(DelayMode::Stereo, DelayMode::PingPong);
    Effect effect = delay({{P::kTime, 20.0},
                           {P::kFeedback, 95.0},
                           {P::kMode, static_cast<double>(mode)},
                           {P::kCharacter, characterOf(character)},
                           {P::kDrive, 24.0},
                           {P::kWow, 100.0},
                           {P::kGlide, 300.0}});
    effect.changes.push_back({.parameter = P::kTime, .value = 20.0});
    const std::vector<EffectLane> lanes{
        {.effect = 0, .parameter = P::kTime, .points = {{.time = 0.02, .value = 45.0}}}};
    EffectChain chain(std::vector{effect}, kRate, lanes);
    const auto frames = static_cast<std::size_t>(14.0 * kRate);
    Frames out = silence(frames);
    for (std::size_t i = 0; i < 2000; ++i) {
        out.left[i] = (i % 7 < 3) ? 8.0f : -8.0f;
        out.right[i] = 1e-30f;
    }
    run(chain, out, 256);
    std::size_t last = 0;
    bool finite = true;
    bool denormal = false;
    for (std::size_t i = 0; i < frames; ++i) {
        for (const float x : {out.left[i], out.right[i]}) {
            finite = finite && std::isfinite(x);
            denormal = denormal || (x != 0.0f && std::abs(x) < std::numeric_limits<float>::min());
            if (x != 0.0f) {
                last = i;
            }
        }
    }
    INFO(std::format("{} {}: ran {:.2f} s", ghostnote::core::nameOf(character),
                     ghostnote::core::nameOf(mode), static_cast<double>(last) / kRate));
    CHECK(finite);
    CHECK_FALSE(denormal);
    CHECK(last + 1 < frames);
    CHECK_FALSE(chain.awake());
}

TEST_CASE("Delay: with a character and wow, it sleeps only once its echoes have died away",
          "[audio][effects][delay][character]") {
    const auto character = GENERATE(DelayCharacter::Warm, DelayCharacter::Tape);
    constexpr double kMs = 30.0;
    const auto step = static_cast<std::size_t>(kMs * kRate / 1000.0);
    EffectChain chain(std::vector{delay({{P::kTime, kMs},
                                         {P::kFeedback, 80.0},
                                         {P::kCharacter, characterOf(character)},
                                         {P::kWow, 60.0}})},
                      kRate);
    const auto frames = static_cast<std::size_t>(5.0 * kRate);
    Frames out = silence(frames);
    out.left[0] = 1.0f;
    std::optional<std::size_t> slept;
    for (std::size_t at = 0; at < frames; at += 256) {
        const std::size_t n = std::min<std::size_t>(256, frames - at);
        chain.process(std::span(out.left).subspan(at, n), std::span(out.right).subspan(at, n),
                      static_cast<std::int64_t>(at), false);
        if (!slept && !chain.awake()) {
            slept = at + n;
        }
    }
    REQUIRE(slept.has_value());
    const double first =
        std::abs(static_cast<double>(out.left[loudest(out.left, step - 8, step + 64)]));
    REQUIRE(first > 0.1);
    double tail = 0.0;
    for (std::size_t i = *slept - std::min(*slept, 3 * step); i < *slept; ++i) {
        tail = std::max(tail, std::abs(static_cast<double>(out.left[i])));
    }
    INFO(std::format("{}: slept at {:.2f} s, {:.1f} dB before", ghostnote::core::nameOf(character),
                     static_cast<double>(*slept) / kRate, 20.0 * std::log10(tail / first)));
    // Nothing within 80 dB of the first echo is cut off: the colour in the
    // loop only ever takes from the repeats, so the feedback's count of
    // echoes holds.
    CHECK(tail < first * 1e-4);
}

TEST_CASE("Delay: the wow wobbles the echoes' pitch by its share, the same on every run",
          "[audio][effects][delay][character]") {
    constexpr double kFrequency = 1000.0;
    const auto spread = [&](double wow) {
        EffectChain chain(std::vector{delay({{P::kTime, 300.0}, {P::kWow, wow}})}, kRate);
        Frames out = sine(static_cast<std::size_t>(3.5 * kRate), kFrequency, 0.25f);
        run(chain, out, 333);
        return periodSpread(out.left, static_cast<std::size_t>(0.4 * kRate), out.left.size(),
                            kRate / kFrequency);
    };
    const double none = spread(0.0);
    const double half = spread(50.0);
    const double full = spread(100.0);
    INFO(std::format("period spread: {:.5f}, {:.5f}, {:.5f}", none, half, full));
    CHECK(none < 1e-4);
    CHECK(full > 0.004);
    CHECK(full < 0.015);
    CHECK(std::abs((half / full) - 0.5) < 0.1);
    // Its wobble comes from the frames run, not the clock.
    CHECK(spread(100.0) == full);
}

TEST_CASE("Delay: with a glide, a new time is slid to, its pitch bending, without a click",
          "[audio][effects][delay][character]") {
    // From 120 ms at once to 400 ms, then at once to 90 ms, 40 % feedback.
    Effect effect = delay({{P::kTime, 120.0}, {P::kFeedback, 40.0}, {P::kGlide, 200.0}});
    effect.changes.push_back({.parameter = P::kTime, .value = 120.0});
    const std::vector<EffectLane> lanes{
        {.effect = 0,
         .parameter = P::kTime,
         .points = {{.time = 1.0, .value = 400.0}, {.time = 2.5, .value = 90.0}}}};
    EffectChain chain(std::vector{effect}, kRate, lanes);
    constexpr double kFrequency = 330.0;
    constexpr float kAmplitude = 0.25f;
    Frames out = sine(static_cast<std::size_t>(4.0 * kRate), kFrequency, kAmplitude);
    run(chain, out, 441);
    // Sliding to a longer time lowers the pitch: nothing moves faster than
    // the sine itself. Sliding to a shorter one raises it by up to a fifth,
    // and each repeat read again while the head still slides is raised once
    // more (a tape's swoop): its second difference grows by the square of
    // the pitch, a few times the sine's, where a jump of the read moves by
    // its whole amplitude, hundreds of times the sine's.
    const double w = 2.0 * std::numbers::pi * kFrequency / kRate;
    const double smooth = static_cast<double>(kAmplitude) / 0.6 * w * w;
    const auto change = static_cast<std::size_t>(2.5 * kRate);
    const double longer = roughness(out.left, static_cast<std::size_t>(0.9 * kRate), change);
    const double shorter = roughness(out.left, change, out.left.size());
    INFO(std::format("{:.6f} and {:.6f} against a sine's {:.6f}", longer, shorter, smooth));
    CHECK(longer < 1.5 * smooth);
    CHECK(shorter > 2.0 * smooth); // the pitch did rise
    CHECK(shorter < 10.0 * smooth);
}

TEST_CASE("Delay: a slide lands on the new time exactly", "[audio][effects][delay][character]") {
    const auto character = GENERATE(DelayCharacter::Clean, DelayCharacter::Tape);
    Effect effect =
        delay({{P::kTime, 100.0}, {P::kGlide, 100.0}, {P::kCharacter, characterOf(character)}});
    effect.changes.push_back({.parameter = P::kTime, .value = 100.0});
    const std::vector<EffectLane> lanes{
        {.effect = 0, .parameter = P::kTime, .points = {{.time = 0.5, .value = 210.0}}}};
    EffectChain chain(std::vector{effect}, kRate, lanes);
    const auto click = static_cast<std::size_t>(2.0 * kRate);
    const auto at = static_cast<std::size_t>(0.21 * kRate);
    Frames out = silence(click + at + 2000);
    // A sine through the slide, which keeps it awake, then once the slide
    // has landed and its echoes have passed, a click.
    const Frames sound = sine(static_cast<std::size_t>(1.7 * kRate), 440.0, 0.1f);
    std::ranges::copy(sound.left, out.left.begin());
    out.left[click] = 0.5f;
    run(chain, out);
    INFO(ghostnote::core::nameOf(character));
    if (character == DelayCharacter::Clean) {
        CHECK(std::abs(out.left[click + at] - 0.5f) < 1e-6f);
        CHECK_FALSE(firstSound(out, click + 1).value_or(click + at) < click + at);
    } else {
        const std::size_t peak = loudest(out.left, click + 1, out.left.size());
        CHECK(peak + 1 >= click + at);
        CHECK(peak <= click + at + 1);
    }
}

TEST_CASE("Delay: the character turned on and off while a sine plays makes no click",
          "[audio][effects][delay][character]") {
    const auto character = GENERATE(DelayCharacter::Warm, DelayCharacter::Tape);
    Effect effect = delay({{P::kTime, 150.0}, {P::kFeedback, 40.0}});
    effect.changes.push_back({.parameter = P::kCharacter, .value = 0.0});
    const std::vector<EffectLane> lanes{
        {.effect = 0,
         .parameter = P::kCharacter,
         .points = {{.time = 0.7, .value = characterOf(character)},
                    {.time = 1.6, .value = characterOf(DelayCharacter::Clean)}}}};
    EffectChain chain(std::vector{effect}, kRate, lanes);
    constexpr double kFrequency = 330.0;
    constexpr float kAmplitude = 0.25f;
    Frames out = sine(static_cast<std::size_t>(2.5 * kRate), kFrequency, kAmplitude);
    run(chain, out, 441);
    const double w = 2.0 * std::numbers::pi * kFrequency / kRate;
    const double smooth = static_cast<double>(kAmplitude) / 0.6 * w * w;
    const double rough =
        roughness(out.left, static_cast<std::size_t>(0.5 * kRate), out.left.size());
    INFO(std::format("{}: {:.6f} against a sine's {:.6f}", ghostnote::core::nameOf(character),
                     rough, smooth));
    CHECK(rough < 1.5 * smooth);
}

TEST_CASE("Delay: with a character, wow and a glide, its output does not depend on the blocks",
          "[audio][effects][delay][character]") {
    const auto mode = GENERATE(DelayMode::Stereo, DelayMode::PingPong);
    // A tempo change slid to, the character turned on, the wow and the
    // feedback gliding.
    Effect effect = delay({{P::kTimeNote, noteOf(TempoSync::EighthTriplet)},
                           {P::kFeedback, 70.0},
                           {P::kMode, static_cast<double>(mode)},
                           {P::kLowCut, 150.0},
                           {P::kHighCut, 7000.0},
                           {P::kMix, 60.0},
                           {P::kDrive, 12.0},
                           {P::kWow, 30.0},
                           {P::kGlide, 150.0},
                           {P::kDuck, 9.0},
                           {P::kRelease, 120.0}});
    effect.changes.push_back({.parameter = P::kCharacter, .value = 0.0});
    effect.changes.push_back({.parameter = P::kDuck, .value = 9.0});
    effect.changes.push_back({.parameter = P::kWow, .value = 30.0});
    effect.changes.push_back({.parameter = P::kGlide, .value = 150.0});
    const std::vector<EffectLane> lanes{
        {.effect = 0,
         .parameter = P::kCharacter,
         .points = {{.time = 0.3, .value = characterOf(DelayCharacter::Tape)},
                    {.time = 2.2, .value = characterOf(DelayCharacter::Warm)}}},
        {.effect = 0,
         .parameter = P::kWow,
         .points = {{.time = 0.9, .value = 30.0, .gradual = true}, {.time = 1.4, .value = 90.0}}},
        {.effect = 0, .parameter = P::kGlide, .points = {{.time = 2.0, .value = 0.0}}},
        {.effect = 0,
         .parameter = P::kDuck,
         .points = {{.time = 1.1, .value = 0.0}, {.time = 1.8, .value = 18.0}}}};
    const std::vector<TempoPoint> song = tempi(150.0, 8, 1, 70.0);
    const auto frames = static_cast<std::size_t>(3.0 * kRate);
    Frames in = silence(frames);
    std::uint32_t state = 54321;
    for (const std::size_t start : {std::size_t{1000}, static_cast<std::size_t>(1.7 * kRate)}) {
        for (std::size_t i = start; i < start + 4000; ++i) {
            state = (state * 1664525U) + 1013904223U;
            in.left[i] = (static_cast<float>(state >> 8U) / 16777216.0f) - 0.5f;
            in.right[i] = 0.5f * in.left[i];
        }
    }
    const auto through = [&](std::size_t block, bool mono) {
        Frames out = in;
        EffectChain chain(std::vector{effect}, kRate, lanes, song);
        if (mono) {
            for (std::size_t at = 0; at < frames; at += block) {
                const std::size_t n = std::min(block, frames - at);
                chain.process(std::span(out.left).subspan(at, n), {}, static_cast<std::int64_t>(at),
                              false);
            }
        } else {
            run(chain, out, block);
        }
        return out;
    };
    for (const bool mono : {false, true}) {
        const Frames whole = through(frames, mono);
        for (const std::size_t block :
             {std::size_t{7}, std::size_t{37}, std::size_t{512}, std::size_t{2048}}) {
            INFO((mono ? "mono, blocks of " : "blocks of ") << block);
            const Frames split = through(block, mono);
            CHECK(split.left == whole.left);
            CHECK(split.right == whole.right);
        }
    }
}

TEST_CASE("Delay: on a mono chain its character, wow and slide are a stereo delay's left",
          "[audio][effects][delay][character]") {
    const auto values = std::initializer_list<std::pair<std::size_t, double>>{
        {P::kTime, 40.0},  {P::kFeedback, 60.0}, {P::kCharacter, characterOf(DelayCharacter::Tape)},
        {P::kDrive, 18.0}, {P::kWow, 70.0},      {P::kGlide, 80.0},
        {P::kMix, 70.0}};
    EffectChain mono(std::vector{delay(values)}, kRate);
    EffectChain stereo(std::vector{delay(values)}, kRate);
    Frames in = sine(24000, 440.0, 0.6f);
    std::vector<float> left = in.left;
    mono.process(left, {});
    stereo.process(in.left, in.right);
    double most = 0.0;
    for (std::size_t i = 0; i < left.size(); ++i) {
        most = std::max(most,
                        std::abs(static_cast<double>(left[i]) - static_cast<double>(in.left[i])));
    }
    CHECK(most < 1e-6);
}

// ADR-0412, section 8: ducking.

TEST_CASE("Delay: ducked, its echoes are lowered while the input plays, then come back",
          "[audio][effects][delay][duck]") {
    const auto mode = GENERATE(DelayMode::Stereo, DelayMode::PingPong);
    constexpr double kMs = 100.0;
    const auto through = [&](double duck) {
        EffectChain chain(std::vector{delay({{P::kTime, kMs},
                                             {P::kFeedback, 60.0},
                                             {P::kMode, static_cast<double>(mode)},
                                             {P::kDuck, duck},
                                             {P::kRelease, 100.0}})},
                          kRate);
        // A sine for half a second, then silence: all echoes out (mix 100 %).
        Frames out = sine(static_cast<std::size_t>(1.6 * kRate), 1000.0, 0.25f);
        const auto stop = static_cast<std::size_t>(0.5 * kRate);
        std::fill(out.left.begin() + static_cast<std::ptrdiff_t>(stop), out.left.end(), 0.0f);
        std::fill(out.right.begin() + static_cast<std::ptrdiff_t>(stop), out.right.end(), 0.0f);
        run(chain, out, 300);
        return out;
    };
    const Frames plain = through(0.0);
    const Frames ducked = through(12.0);
    const auto at = [](double seconds) {
        return static_cast<std::size_t>(seconds * kRate);
    };
    const auto share = [&](double from, double to) {
        const double a = rms(ducked.left, at(from), at(to)) + rms(ducked.right, at(from), at(to));
        const double b = rms(plain.left, at(from), at(to)) + rms(plain.right, at(from), at(to));
        return a / b;
    };
    // While the sine plays at -12 dBFS, 12 dB of duck takes about 9.5 dB off
    // (its level well above -30 dBFS); once it stops and five releases have
    // passed, the echoes, which the loop kept, are back.
    const double during = share(0.3, 0.45);
    const double after = share(1.2, 1.5);
    INFO(std::format("{}: during {:.3f}, after {:.4f}", ghostnote::core::nameOf(mode), during,
                     after));
    CHECK(during > 0.3);
    CHECK(during < 0.4);
    CHECK(after > 0.99);
    CHECK(after < 1.0 + 1e-9);
}

TEST_CASE("Delay: ducked, it sleeps on the same frame as without", "[audio][effects][delay][duck]") {
    const auto sleeps = [](double duck) {
        EffectChain chain(std::vector{delay({{P::kTime, 30.0},
                                             {P::kFeedback, 70.0},
                                             {P::kDuck, duck},
                                             {P::kRelease, 2000.0}})},
                          kRate);
        Frames out = silence(static_cast<std::size_t>(3.0 * kRate));
        for (std::size_t i = 0; i < 4800; ++i) {
            out.left[i] = 0.5f;
        }
        for (std::size_t at = 0; at < out.left.size(); at += 256) {
            const std::size_t n = std::min<std::size_t>(256, out.left.size() - at);
            chain.process(std::span(out.left).subspan(at, n), std::span(out.right).subspan(at, n),
                          static_cast<std::int64_t>(at), false);
            if (!chain.awake()) {
                return at + n;
            }
        }
        return out.left.size();
    };
    const std::size_t plain = sleeps(0.0);
    CHECK(plain < static_cast<std::size_t>(3.0 * kRate));
    CHECK(sleeps(24.0) == plain);
}

TEST_CASE("Delay: the duck turned on and off while a sine plays makes no click",
          "[audio][effects][delay][duck]") {
    Effect effect = delay({{P::kTime, 150.0}, {P::kFeedback, 40.0}, {P::kRelease, 50.0}});
    effect.changes.push_back({.parameter = P::kDuck, .value = 0.0});
    const std::vector<EffectLane> lanes{
        {.effect = 0,
         .parameter = P::kDuck,
         .points = {{.time = 0.7, .value = 18.0}, {.time = 1.6, .value = 0.0}}}};
    EffectChain chain(std::vector{effect}, kRate, lanes);
    constexpr double kFrequency = 330.0;
    constexpr float kAmplitude = 0.25f;
    Frames out = sine(static_cast<std::size_t>(2.5 * kRate), kFrequency, kAmplitude);
    run(chain, out, 441);
    const double w = 2.0 * std::numbers::pi * kFrequency / kRate;
    const double smooth = static_cast<double>(kAmplitude) / 0.6 * w * w;
    const double rough =
        roughness(out.left, static_cast<std::size_t>(0.5 * kRate), out.left.size());
    INFO(std::format("{:.6f} against a sine's {:.6f}", rough, smooth));
    CHECK(rough < 1.5 * smooth);
}
