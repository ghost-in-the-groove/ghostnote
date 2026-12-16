// SPDX-License-Identifier: AGPL-3.0-or-later
// The delay's repeats as the window draws them (ADR-0446): core's list
// (core::DelayRepeats) held to what a sound comes out of the delay as, the
// times to the sample and the levels to a millionth, in ms and in note values
// at several tempi, both modes; and the cuts' loss per repeat held to what a
// steady sine through the loop loses, to a fifth of a dB.
#include <ghostnote/audio/effect_chain.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/delay_repeats.hpp>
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
#include <numbers>
#include <span>
#include <utility>
#include <vector>

using ghostnote::audio::EffectChain;
using ghostnote::audio::Sequence;
using ghostnote::audio::TempoPoint;
using ghostnote::core::DelayMode;
using ghostnote::core::DelayRepeats;
using ghostnote::core::Effect;
using ghostnote::core::EffectKind;
using ghostnote::core::TempoSync;
using P = ghostnote::core::DelayParameter;

namespace {

constexpr double kRate = 48000.0;

// A delay with `values` set by their places, the rest at their defaults but the
// time in ms, the mix all echoes, no cuts and a clean loop.
Effect delay(std::initializer_list<std::pair<std::size_t, double>> values) {
    Effect effect = Effect::of(EffectKind::Delay);
    effect.values[P::kTimeNote] = static_cast<double>(TempoSync::Off);
    effect.values[P::kLowCut] = 0.0;
    effect.values[P::kHighCut] = 20000.0;
    effect.values[P::kMix] = 100.0;
    for (const auto& [p, value] : values) {
        effect.values[p] = value;
    }
    return effect;
}

struct Frames {
    std::vector<float> left;
    std::vector<float> right;
};

Frames silence(std::size_t frames) {
    return {.left = std::vector<float>(frames, 0.0f), .right = std::vector<float>(frames, 0.0f)};
}

void run(EffectChain& chain, Frames& frames, std::size_t block = 512) {
    for (std::size_t at = 0; at < frames.left.size(); at += block) {
        const std::size_t n = std::min(block, frames.left.size() - at);
        chain.process(std::span(frames.left).subspan(at, n), std::span(frames.right).subspan(at, n),
                      static_cast<std::int64_t>(at), false);
    }
}

std::vector<TempoPoint> tempi(double quarters) {
    ghostnote::core::Song song;
    song.appendMeasures(8);
    song.setStartTempo(ghostnote::core::Tempo(quarters));
    const Sequence sequence(song);
    return {sequence.tempi().begin(), sequence.tempi().end()};
}

} // namespace

TEST_CASE("Delay repeats: core's list is where and how loud the repeats come out",
          "[audio][effects][delay]") {
    const double feedback = GENERATE(0.0, 35.0, 80.0);
    const double mix = GENERATE(100.0, 40.0);
    const auto mode = GENERATE(DelayMode::Stereo, DelayMode::PingPong);
    const Effect effect = delay({{P::kTime, 40.0},
                                 {P::kFeedback, feedback},
                                 {P::kMix, mix},
                                 {P::kMode, static_cast<double>(mode)}});
    DelayRepeats repeats;
    repeats.take(effect.values, 2.0, kRate);
    EffectChain chain(std::vector{effect}, kRate);
    // A sound in the middle of the field.
    const std::size_t start = 50;
    Frames out = silence(static_cast<std::size_t>(0.04 * kRate * 14));
    out.left[start] = 1.0f;
    out.right[start] = 1.0f;
    run(chain, out);
    INFO(std::format("{} %, mix {} %, {}", feedback, mix, ghostnote::core::nameOf(mode)));
    std::size_t checked = 0;
    for (const auto& repeat : repeats.repeats()) {
        const auto at = start + static_cast<std::size_t>(std::llround(repeat.seconds * kRate));
        if (at >= out.left.size() || checked >= 12) {
            break;
        }
        const double expected = std::pow(10.0, repeat.levelDb / 20.0);
        const std::vector<float>& side = repeat.right ? out.right : out.left;
        const std::vector<float>& other = repeat.right ? out.left : out.right;
        CHECK(std::abs(static_cast<double>(side[at]) - expected) <= 1e-5 * expected);
        // In ping-pong the other side is silent at that frame.
        if (mode == DelayMode::PingPong) {
            CHECK(other[at] == 0.0f);
        }
        ++checked;
    }
    CHECK(checked >= 1);
}

TEST_CASE("Delay repeats: in note values the repeats follow the tempo, as core's list says",
          "[audio][effects][delay]") {
    const double quarters = GENERATE(60.0, 97.0, 140.0);
    const auto note = GENERATE(TempoSync::Sixteenth, TempoSync::DottedEighth, TempoSync::Quarter);
    const std::vector<TempoPoint> song = tempi(quarters);
    const double perWhole = 240.0 / quarters;
    const Effect effect = delay({{P::kTimeNote, static_cast<double>(note)}, {P::kFeedback, 50.0}});
    DelayRepeats repeats;
    repeats.take(effect.values, perWhole, kRate);
    EffectChain chain(std::vector{effect}, kRate, {}, song);
    const std::size_t start = 500;
    Frames out = silence(static_cast<std::size_t>(repeats.seconds() * kRate * 6) + 1000);
    out.left[start] = 1.0f;
    run(chain, out, 333);
    INFO(std::format("{} at quarter = {}", ghostnote::core::nameOf(note), quarters));
    // A time that is not a whole number of samples (at 97 quarter notes a minute
    // most are not) is read between two samples, so that an impulse is spread
    // over a few neighbours, one more at each pass; what the interpolation
    // keeps is their sum, which is the repeat's level.
    for (std::size_t n = 0; n < 4; ++n) {
        const auto& repeat = repeats.repeats()[n];
        const auto at = start + static_cast<std::size_t>(std::llround(repeat.seconds * kRate));
        const std::size_t reach = n + 3;
        double sum = 0.0;
        for (std::size_t i = at - reach; i <= at + reach; ++i) {
            sum += static_cast<double>(out.left[i]);
        }
        const double expected = std::pow(10.0, repeat.levelDb / 20.0);
        CHECK(std::abs(sum - expected) <= 1e-4 * expected);
    }
}

TEST_CASE("Delay repeats: the cuts' loss in each repeat is what a sine loses in the loop",
          "[audio][effects][delay]") {
    // A sine of `frequency` through the loop, as long as one repeat so that
    // each repeat holds it whole: its amplitude in the middle of each repeat.
    constexpr double kMs = 200.0;
    const auto step = static_cast<std::size_t>(kMs * kRate / 1000.0);
    const double frequency = GENERATE(100.0, 1000.0, 8000.0);
    const Effect effect =
        delay({{P::kTime, kMs}, {P::kFeedback, 70.0}, {P::kLowCut, 300.0}, {P::kHighCut, 5000.0}});
    DelayRepeats repeats;
    repeats.take(effect.values, 2.0, kRate);
    EffectChain chain(std::vector{effect}, kRate);
    Frames out = silence(5 * step);
    for (std::size_t i = 0; i < step; ++i) {
        const auto x = static_cast<float>(
            std::sin(2.0 * std::numbers::pi * frequency * static_cast<double>(i) / kRate));
        out.left[i] = x;
        out.right[i] = x;
    }
    run(chain, out);
    INFO(std::format("{} Hz", frequency));
    for (std::size_t k = 1; k < 4; ++k) {
        // The repeat's amplitude from its middle half: RMS times root 2.
        double sum = 0.0;
        const std::size_t from = (k * step) + (step / 4);
        const std::size_t to = (k * step) + (3 * step / 4);
        for (std::size_t i = from; i < to; ++i) {
            sum += static_cast<double>(out.left[i]) * static_cast<double>(out.left[i]);
        }
        const double measured =
            20.0 * std::log10(std::sqrt(2.0 * sum / static_cast<double>(to - from)));
        // Core's level at that frequency: the mix and the feedback, then the
        // cuts' loss k times.
        const double loss = ghostnote::core::delayCutsDb(effect.values, kRate, frequency);
        const double feedbackDb = 20.0 * std::log10(0.7);
        const double expected =
            (static_cast<double>(k - 1) * feedbackDb) + (static_cast<double>(k) * loss);
        INFO(std::format("repeat {}: {:.2f} dB, core {:.2f} dB", k, measured, expected));
        CHECK(std::abs(measured - expected) < 0.2);
    }
    // And the list's own three frequencies are those sums.
    const auto& first = repeats.repeats().front();
    CHECK(first.levelDb ==
          ghostnote::core::delayCutsDb(effect.values, kRate, DelayRepeats::kMiddleHz));
}
