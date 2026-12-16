// SPDX-License-Identifier: AGPL-3.0-or-later
// The reverb's decay curve as the window draws it (ADR-0446): the curve at
// many frequencies one for one what reverbDecay() gives at each (the filters
// designed once for them all), and the pre-delay it names the very frame the
// tail begins at, in ms and in note values. The measured tail's decay per
// band is held to reverbDecay() by test_reverb.cpp.
#include <ghostnote/audio/effect_chain.hpp>
#include <ghostnote/audio/reverb.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tempo.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <span>
#include <vector>

using ghostnote::audio::EffectChain;
using ghostnote::audio::reverbDecay;
using ghostnote::audio::reverbDecayCurve;
using ghostnote::audio::reverbPreDelay;
using ghostnote::audio::Sequence;
using ghostnote::audio::TempoPoint;
using ghostnote::core::Effect;
using ghostnote::core::EffectKind;
using ghostnote::core::ReverbType;
using ghostnote::core::TempoSync;
using P = ghostnote::core::ReverbParameter;

namespace {

constexpr double kRate = 48000.0;

} // namespace

TEST_CASE("Reverb curve: a curve of many frequencies is reverbDecay() at each",
          "[audio][effects][reverb]") {
    const auto type = GENERATE(ReverbType::Room, ReverbType::Hall, ReverbType::Plate);
    Effect effect = Effect::of(EffectKind::Reverb);
    effect.values[P::kType] = static_cast<double>(type);
    effect.values[P::kSpace] = 70.0;
    effect.values[P::kDecay] = 2.4;
    effect.values[P::kLowDecay] = 160.0;
    effect.values[P::kHighDecay] = 40.0;
    effect.values[P::kLowCrossover] = 300.0;
    effect.values[P::kHighCrossover] = 5000.0;
    std::array<double, 24> frequencies{};
    for (std::size_t i = 0; i < frequencies.size(); ++i) {
        frequencies[i] = 20.0 * std::pow(1000.0, static_cast<double>(i) / 23.0);
    }
    std::array<double, 24> seconds{};
    reverbDecayCurve(effect, kRate, frequencies, seconds);
    for (std::size_t i = 0; i < frequencies.size(); ++i) {
        INFO(std::format("{} at {:.0f} Hz", ghostnote::core::nameOf(type), frequencies[i]));
        CHECK(seconds[i] == reverbDecay(effect, kRate, frequencies[i]));
        CHECK(seconds[i] > 0.0);
    }
    // The lows decay longer than the middle, the highs shorter, as set.
    CHECK(seconds[2] > seconds[12]);
    CHECK(seconds[22] < seconds[12]);
    // Fewer seconds than frequencies: the shorter of the two is written.
    std::array<double, 3> few{};
    reverbDecayCurve(effect, kRate, frequencies, few);
    CHECK(few[2] == seconds[2]);
}

TEST_CASE("Reverb curve: the pre-delay named is the frame the tail begins at",
          "[audio][effects][reverb]") {
    const auto type = GENERATE(ReverbType::Room, ReverbType::Plate);
    Effect effect = Effect::of(EffectKind::Reverb);
    effect.values[P::kType] = static_cast<double>(type);
    effect.values[P::kPreDelayNote] = static_cast<double>(TempoSync::Off);
    effect.values[P::kMix] = 100.0;
    for (const double ms : {0.0, 23.5, 250.0, 700.0}) {
        effect.values[P::kPreDelay] = ms;
        const double wanted = std::min(ms / 1000.0, ghostnote::audio::kMostReverbPreDelay);
        CHECK(reverbPreDelay(effect, 2.0) == wanted);
        EffectChain chain(std::vector{effect}, kRate);
        std::vector<float> left(static_cast<std::size_t>(0.6 * kRate), 0.0f);
        std::vector<float> right(left.size(), 0.0f);
        left[100] = 1.0f;
        right[100] = 1.0f;
        chain.process(left, right);
        const auto first = std::ranges::find_if(left, [](float x) { return x != 0.0f; });
        INFO(std::format("{} ms", ms));
        CHECK(static_cast<std::size_t>(first - left.begin()) ==
              100 + static_cast<std::size_t>(std::llround(wanted * kRate)));
    }
}

TEST_CASE("Reverb curve: a pre-delay in note values follows the tempo",
          "[audio][effects][reverb]") {
    const double quarters = GENERATE(60.0, 120.0);
    Effect effect = Effect::of(EffectKind::Reverb);
    effect.values[P::kPreDelayNote] = static_cast<double>(TempoSync::Eighth);
    const double perWhole = 240.0 / quarters;
    CHECK(reverbPreDelay(effect, perWhole) == perWhole / 8.0);
    // Held to what the line holds.
    effect.values[P::kPreDelayNote] = static_cast<double>(TempoSync::Whole);
    CHECK(reverbPreDelay(effect, 8.0) == ghostnote::audio::kMostReverbPreDelay);
    // The tail begins where the song's tempo puts it.
    effect.values[P::kPreDelayNote] = static_cast<double>(TempoSync::Sixteenth);
    effect.values[P::kMix] = 100.0;
    ghostnote::core::Song song;
    song.appendMeasures(4);
    song.setStartTempo(ghostnote::core::Tempo(quarters));
    const Sequence sequence(song);
    const std::vector<TempoPoint> tempo{sequence.tempi().begin(), sequence.tempi().end()};
    EffectChain chain(std::vector{effect}, kRate, {}, tempo);
    std::vector<float> left(static_cast<std::size_t>(0.6 * kRate), 0.0f);
    std::vector<float> right(left.size(), 0.0f);
    left[100] = 1.0f;
    right[100] = 1.0f;
    chain.process(left, right, 0, false);
    const auto first = std::ranges::find_if(left, [](float x) { return x != 0.0f; });
    CHECK(static_cast<std::size_t>(first - left.begin()) ==
          100 + static_cast<std::size_t>(std::llround(perWhole / 16.0 * kRate)));
}
