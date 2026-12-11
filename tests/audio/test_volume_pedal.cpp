// SPDX-License-Identifier: AGPL-3.0-or-later
// The volume pedal (ADR-0430): its taper, a pedal swept during the song
// without a zipper (the largest step a frame), a toe-down pedal leaving the
// sound exact, and the same samples however the frames are split, so that a
// render and playback agree.
#include <ghostnote/audio/effect_chain.hpp>
#include <ghostnote/core/mix_effects.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

using ghostnote::audio::EffectChain;
using ghostnote::audio::EffectLane;
using ghostnote::core::Effect;
using ghostnote::core::EffectKind;
using ghostnote::core::VolumeTaper;
using P = ghostnote::core::VolumeParameter;

namespace {

constexpr double kRate = 48000.0;

double at(std::size_t frame) {
    return static_cast<double>(frame) / kRate;
}

Effect volume(double position, VolumeTaper taper = VolumeTaper::Audio, bool moves = false) {
    Effect effect = Effect::of(EffectKind::Volume);
    effect.values[P::kPosition] = position;
    effect.values[P::kTaper] = static_cast<double>(taper);
    if (moves) {
        effect.changes.push_back({.parameter = P::kPosition, .value = position});
    }
    return effect;
}

} // namespace

TEST_CASE("Volume pedal: the taper runs from silence to unity", "[audio][effects][volume]") {
    for (const VolumeTaper taper : {VolumeTaper::Audio, VolumeTaper::Linear}) {
        CHECK(ghostnote::core::volumeGain(0.0, taper) == 0.0);
        CHECK(ghostnote::core::volumeGain(1.0, taper) == Catch::Approx(1.0));
        double last = 0.0;
        for (int step = 1; step <= 100; ++step) {
            const double gain = ghostnote::core::volumeGain(step / 100.0, taper);
            CHECK(gain > last);
            last = gain;
        }
    }
    CHECK(ghostnote::core::volumeGain(0.5, VolumeTaper::Linear) == Catch::Approx(0.5));
    // A log pot: halfway is 30 dB down, and every tenth of travel from the
    // toe is the same 6 dB.
    CHECK(20.0 * std::log10(ghostnote::core::volumeGain(0.5, VolumeTaper::Audio)) ==
          Catch::Approx(-30.0).margin(0.5));
    CHECK(20.0 * std::log10(ghostnote::core::volumeGain(0.9, VolumeTaper::Audio)) ==
          Catch::Approx(-6.0).margin(0.1));
    CHECK(20.0 * std::log10(ghostnote::core::volumeGain(0.8, VolumeTaper::Audio)) ==
          Catch::Approx(-12.0).margin(0.1));
}

TEST_CASE("Volume pedal: its position is the level, on both sides", "[audio][effects][volume]") {
    EffectChain chain(std::vector{volume(50.0, VolumeTaper::Linear)}, kRate);
    std::vector<float> left(2000, 0.8f);
    std::vector<float> right(2000, -0.4f);
    chain.process(left, right);
    CHECK(left.back() == Catch::Approx(0.4f));
    CHECK(right.back() == Catch::Approx(-0.2f));
    // Toe down: the sound exactly as it came.
    EffectChain open(std::vector{volume(100.0)}, kRate);
    std::vector<float> same(1000, 0.3f);
    open.process(same, {});
    CHECK(std::ranges::all_of(same, [](float x) { return x == 0.3f; }));
}

TEST_CASE("Volume pedal: a pedal thrown across its travel does not zip",
          "[audio][effects][volume]") {
    // Heel down for a while, then at once toe down, and back: a constant 1
    // shows the gain; its largest step in a frame stays small.
    const std::vector<Effect> effects{volume(0.0, VolumeTaper::Audio, true)};
    const std::vector<EffectLane> lanes{
        {.effect = 0,
         .parameter = P::kPosition,
         .points = {{.time = at(3000), .value = 100.0}, {.time = at(9000), .value = 0.0}}}};
    EffectChain chain(effects, kRate, lanes);
    std::vector<float> out(14000, 1.0f);
    for (std::size_t done = 0; done < out.size(); done += 100) {
        chain.process(std::span<float>(out).subspan(done, 100), {}, static_cast<std::int64_t>(done),
                      false);
    }
    double largest = 0.0;
    for (std::size_t i = 1; i < out.size(); ++i) {
        largest = std::max(largest, std::abs(static_cast<double>(out[i] - out[i - 1])));
    }
    CHECK(largest > 0.0);
    // The position moves a 256th of the travel a frame: the log taper's
    // steepest step is 3 ln 10 / 256, about 0.027.
    CHECK(largest < 0.03);
    CHECK(out[2800] == 0.0f);
    CHECK(out[2999] > 0.0f);
    CHECK(out[8000] == Catch::Approx(1.0f));
    CHECK(out[13999] == 0.0f);
}

TEST_CASE("Volume pedal: the same samples however the frames are split",
          "[audio][effects][volume]") {
    const std::vector<Effect> effects{volume(30.0, VolumeTaper::Audio, true)};
    const std::vector<EffectLane> lanes{
        {.effect = 0,
         .parameter = P::kPosition,
         .points = {{.time = at(700), .value = 90.0, .gradual = true},
                    {.time = at(5000), .value = 10.0},
                    {.time = at(9100), .value = 100.0}}}};
    const std::size_t frames = 16000;
    const auto run = [&](std::size_t block) {
        EffectChain chain(effects, kRate, lanes);
        std::vector<float> left(frames);
        std::vector<float> right(frames);
        for (std::size_t i = 0; i < frames; ++i) {
            left[i] = 0.4f * std::sin(static_cast<float>(i) * 0.03f);
            right[i] = 0.3f * std::cos(static_cast<float>(i) * 0.011f);
        }
        for (std::size_t done = 0; done < frames; done += block) {
            const std::size_t n = std::min(block, frames - done);
            chain.process(std::span<float>(left).subspan(done, n),
                          std::span<float>(right).subspan(done, n), static_cast<std::int64_t>(done),
                          false);
        }
        left.insert(left.end(), right.begin(), right.end());
        return left;
    };
    const std::vector<float> whole = run(frames);
    for (const std::size_t block : {std::size_t{1}, std::size_t{37}, std::size_t{256}}) {
        INFO("blocks of " << block);
        CHECK(run(block) == whole);
    }
}
