// SPDX-License-Identifier: AGPL-3.0-or-later
// The modulation effects (ADR-0426), measured through the chain: the delay of
// a chorus and a flanger, the notch of a phaser and the level of a tremolo
// moving at the rate that was set, in Hz and in note values at several tempi;
// the chorus's delay exact to the sample; silence in giving silence out;
// the same samples however the frames are split, mono and stereo alike; and
// everything finite at the most feedback.
#include <ghostnote/audio/effect_chain.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tempo.hpp>

#include <catch2/catch_approx.hpp>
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
using ghostnote::core::Effect;
using ghostnote::core::EffectKind;
using ghostnote::core::TempoSync;
using Cho = ghostnote::core::ChorusParameter;
using Fla = ghostnote::core::FlangerParameter;
using Pha = ghostnote::core::PhaserParameter;
using Tre = ghostnote::core::TremoloParameter;

namespace {

constexpr double kRate = 48000.0;

Effect make(EffectKind kind, std::initializer_list<std::pair<std::size_t, double>> values) {
    Effect effect = Effect::of(kind);
    for (const auto& [place, value] : values) {
        effect.values[place] = value;
    }
    return effect;
}

double note(TempoSync sync) {
    return static_cast<double>(sync);
}

struct Frames {
    std::vector<float> left;
    std::vector<float> right;
};

Frames silence(std::size_t frames) {
    return {.left = std::vector<float>(frames, 0.0f), .right = std::vector<float>(frames, 0.0f)};
}

// Runs `chain` over `frames` in blocks of `block`, as the song's frames from 0.
void run(EffectChain& chain, Frames& frames, std::size_t block = 512) {
    for (std::size_t at = 0; at < frames.left.size(); at += block) {
        const std::size_t n = std::min(block, frames.left.size() - at);
        chain.process(std::span(frames.left).subspan(at, n), std::span(frames.right).subspan(at, n),
                      static_cast<std::int64_t>(at), false);
    }
}

std::vector<TempoPoint> tempi(double quarters) {
    ghostnote::core::Song song;
    song.appendMeasures(16);
    song.setStartTempo(ghostnote::core::Tempo(quarters));
    const Sequence sequence(song);
    return {sequence.tempi().begin(), sequence.tempi().end()};
}

// The turns a second of the wave `series` (one value each `spacing` seconds)
// swings by: its upward crossings of its mean, from the first to the last.
double hertzOf(const std::vector<double>& series, double spacing) {
    double mean = 0.0;
    for (const double x : series) {
        mean += x;
    }
    mean /= static_cast<double>(series.size());
    std::vector<double> crossings;
    for (std::size_t i = 1; i < series.size(); ++i) {
        if (series[i - 1] < mean && series[i] >= mean) {
            const double share = (mean - series[i - 1]) / (series[i] - series[i - 1]);
            crossings.push_back((static_cast<double>(i - 1) + share) * spacing);
        }
    }
    if (crossings.size() < 3) {
        return 0.0;
    }
    return static_cast<double>(crossings.size() - 1) / (crossings.back() - crossings.front());
}

// The rate at which the delay of a chorus or a flanger swings: a click every
// 20 ms through it, all wet, where each comes out.
double delayRate(const Effect& effect, double seconds, std::span<const TempoPoint> song = {}) {
    constexpr std::size_t kSpacing = 960;
    EffectChain chain(std::vector{effect}, kRate, {}, song);
    Frames out = silence(static_cast<std::size_t>(seconds * kRate));
    // A trickle of level under the clicks, so that the chain never finds
    // the sound ended and resets the wave between two of them.
    std::ranges::fill(out.left, 0.001f);
    std::ranges::fill(out.right, 0.001f);
    const std::size_t clicks = out.left.size() / kSpacing - 1;
    for (std::size_t k = 1; k <= clicks; ++k) {
        out.left[k * kSpacing] = 1.0f;
        out.right[k * kSpacing] = 1.0f;
    }
    run(chain, out);
    std::vector<double> delays;
    for (std::size_t k = 1; k <= clicks; ++k) {
        std::size_t best = 0;
        for (std::size_t i = 0; i < kSpacing; ++i) {
            if (std::abs(out.left[(k * kSpacing) + i]) >
                std::abs(out.left[(k * kSpacing) + best])) {
                best = i;
            }
        }
        delays.push_back(static_cast<double>(best));
    }
    return hertzOf(delays, static_cast<double>(kSpacing) / kRate);
}

// The rate at which the level of a sine at `frequency` through a phaser or a
// tremolo swings: its level over each 10 ms.
double levelRate(const Effect& effect, double frequency, double seconds,
                 std::span<const TempoPoint> song = {}) {
    EffectChain chain(std::vector{effect}, kRate, {}, song);
    const auto frames = static_cast<std::size_t>(seconds * kRate);
    Frames out = silence(frames);
    for (std::size_t i = 0; i < frames; ++i) {
        const auto x = 0.5f * static_cast<float>(std::sin(2.0 * std::numbers::pi * frequency *
                                                          static_cast<double>(i) / kRate));
        out.left[i] = x;
        out.right[i] = x;
    }
    run(chain, out);
    constexpr std::size_t kWindow = 480;
    std::vector<double> levels;
    for (std::size_t from = 0; from + kWindow <= frames; from += kWindow) {
        double sum = 0.0;
        for (std::size_t i = from; i < from + kWindow; ++i) {
            sum += static_cast<double>(out.left[i]) * static_cast<double>(out.left[i]);
        }
        levels.push_back(std::sqrt(sum / static_cast<double>(kWindow)));
    }
    return hertzOf(levels, static_cast<double>(kWindow) / kRate);
}

// A deterministic noise.
Frames noise(std::size_t frames) {
    Frames out = silence(frames);
    std::uint32_t state = 12345;
    for (std::size_t i = 0; i < frames; ++i) {
        state = (state * 1664525u) + 1013904223u;
        out.left[i] = (static_cast<float>(state >> 8) / 8388608.0f) - 1.0f;
        state = (state * 1664525u) + 1013904223u;
        out.right[i] = (static_cast<float>(state >> 8) / 8388608.0f) - 1.0f;
    }
    return out;
}

std::vector<Effect> all() {
    return {
        make(EffectKind::Chorus, {{Cho::kMix, 100.0}}),
        make(EffectKind::Flanger, {{Fla::kMix, 100.0}}),
        make(EffectKind::Phaser, {{Pha::kMix, 100.0}}),
        make(EffectKind::Phaser, {{Pha::kMix, 100.0}, {Pha::kVibe, 1.0}}),
        make(EffectKind::Phaser, {{Pha::kMix, 100.0}, {Pha::kStages, 2.0}}),
        make(EffectKind::Tremolo, {{Tre::kDepth, 100.0}}),
        make(EffectKind::Tremolo, {{Tre::kDepth, 100.0}, {Tre::kShape, 2.0}, {Tre::kWidth, 100.0}}),
    };
}

} // namespace

TEST_CASE("Modulation: the chorus's delay is exact to the sample", "[audio][effects][modulation]") {
    for (const double ms : {5.0, 15.0, 30.0}) {
        EffectChain chain(
            std::vector{make(EffectKind::Chorus,
                             {{Cho::kDepth, 0.0}, {Cho::kDelay, ms}, {Cho::kMix, 100.0}})},
            kRate);
        Frames out = silence(5000);
        out.left[10] = 1.0f;
        out.right[10] = 1.0f;
        run(chain, out);
        const auto at = static_cast<std::size_t>(std::llround(ms * kRate / 1000.0));
        INFO(ms);
        CHECK(out.left[10 + at] == Catch::Approx(1.0).margin(1e-4));
        CHECK(out.left[11 + at] == Catch::Approx(0.0).margin(1e-4));
        CHECK(out.left[9 + at] == Catch::Approx(0.0).margin(1e-4));
    }
}

TEST_CASE("Modulation: the delay of a chorus and a flanger swings at the set rate in Hz",
          "[audio][effects][modulation]") {
    const double chorus = delayRate(
        make(EffectKind::Chorus, {{Cho::kRate, 1.0}, {Cho::kDepth, 30.0}, {Cho::kMix, 100.0}}),
        8.0);
    CHECK(chorus == Catch::Approx(1.0).epsilon(0.03));
    const double flanger = delayRate(
        make(EffectKind::Flanger, {{Fla::kRate, 0.5}, {Fla::kFeedback, 0.0}, {Fla::kMix, 100.0}}),
        12.0);
    CHECK(flanger == Catch::Approx(0.5).epsilon(0.03));
}

TEST_CASE("Modulation: the level of a phaser and a tremolo swings at the set rate in Hz",
          "[audio][effects][modulation]") {
    // A phaser's notch moves past a sine off its middle: its level swings.
    const double phaser = levelRate(
        make(EffectKind::Phaser,
             {{Pha::kRate, 1.0}, {Pha::kDepth, 20.0}, {Pha::kFeedback, 0.0}, {Pha::kMix, 50.0}}),
        400.0, 8.0);
    CHECK(phaser == Catch::Approx(1.0).epsilon(0.03));
    for (const double shape : {0.0, 1.0, 2.0}) {
        const double tremolo =
            levelRate(make(EffectKind::Tremolo,
                           {{Tre::kRate, 4.0}, {Tre::kDepth, 80.0}, {Tre::kShape, shape}}),
                      1000.0, 4.0);
        INFO(shape);
        CHECK(tremolo == Catch::Approx(4.0).epsilon(0.03));
    }
}

TEST_CASE("Modulation: in note values the rate follows the tempo", "[audio][effects][modulation]") {
    const double quarters = GENERATE(60.0, 90.0, 120.0, 150.0);
    const std::vector<TempoPoint> song = tempi(quarters);
    // One turn a quarter note: quarters / 60 turns a second.
    const double expected = quarters / 60.0;
    INFO(quarters);
    CHECK(delayRate(make(EffectKind::Chorus, {{Cho::kRateNote, note(TempoSync::Quarter)},
                                              {Cho::kDepth, 30.0},
                                              {Cho::kMix, 100.0}}),
                    8.0, song) == Catch::Approx(expected).epsilon(0.03));
    CHECK(levelRate(make(EffectKind::Tremolo,
                         {{Tre::kRateNote, note(TempoSync::Quarter)}, {Tre::kDepth, 80.0}}),
                    1000.0, 4.0, song) == Catch::Approx(expected).epsilon(0.03));
    CHECK(levelRate(make(EffectKind::Phaser, {{Pha::kRateNote, note(TempoSync::Quarter)},
                                              {Pha::kDepth, 20.0},
                                              {Pha::kFeedback, 0.0},
                                              {Pha::kMix, 50.0}}),
                    400.0, 6.0, song) == Catch::Approx(expected).epsilon(0.03));
}

TEST_CASE("Modulation: silence in gives silence out", "[audio][effects][modulation]") {
    for (const Effect& effect : all()) {
        EffectChain chain(std::vector{effect}, kRate);
        Frames out = silence(6000);
        run(chain, out);
        INFO(std::format("{}", static_cast<int>(effect.kind)));
        CHECK(std::ranges::all_of(out.left, [](float x) { return x == 0.0f; }));
        CHECK(std::ranges::all_of(out.right, [](float x) { return x == 0.0f; }));
    }
}

TEST_CASE("Modulation: the same samples however the frames are split",
          "[audio][effects][modulation]") {
    std::vector<Effect> effects = all();
    effects.push_back(make(EffectKind::Flanger, {{Fla::kFeedback, 90.0}, {Fla::kMix, 60.0}}));
    effects.push_back(make(EffectKind::Phaser, {{Pha::kFeedback, -70.0}, {Pha::kWidth, 80.0}}));
    effects.push_back(make(EffectKind::Chorus, {{Cho::kRateNote, note(TempoSync::Eighth)}}));
    const std::vector<TempoPoint> song = tempi(100.0);
    for (const Effect& effect : effects) {
        const Frames input = noise(20000);
        Frames whole = input;
        EffectChain a(std::vector{effect}, kRate, {}, song);
        run(a, whole, 512);
        for (const std::size_t block : {1uz, 7uz, 100uz, 4096uz}) {
            Frames split = input;
            EffectChain b(std::vector{effect}, kRate, {}, song);
            run(b, split, block);
            INFO(std::format("kind {} in blocks of {}", static_cast<int>(effect.kind), block));
            CHECK(split.left == whole.left);
            CHECK(split.right == whole.right);
        }
    }
}

TEST_CASE("Modulation: mono is the left side of stereo", "[audio][effects][modulation]") {
    for (const Effect& effect : all()) {
        const Frames input = noise(8000);
        Frames stereo = input;
        EffectChain a(std::vector{effect}, kRate);
        run(a, stereo);
        std::vector<float> mono = input.left;
        EffectChain b(std::vector{effect}, kRate);
        for (std::size_t at = 0; at < mono.size(); at += 512) {
            const std::size_t n = std::min<std::size_t>(512, mono.size() - at);
            b.process(std::span(mono).subspan(at, n), std::span<float>{},
                      static_cast<std::int64_t>(at), false);
        }
        INFO(static_cast<int>(effect.kind));
        CHECK(mono == stereo.left);
    }
}

TEST_CASE("Modulation: the most feedback stays finite and bounded",
          "[audio][effects][modulation]") {
    for (const Effect& effect :
         {make(EffectKind::Flanger, {{Fla::kFeedback, 95.0}, {Fla::kMix, 100.0}}),
          make(EffectKind::Flanger, {{Fla::kFeedback, -95.0}, {Fla::kMix, 100.0}}),
          make(EffectKind::Phaser,
               {{Pha::kFeedback, 95.0}, {Pha::kStages, 2.0}, {Pha::kMix, 100.0}})}) {
        EffectChain chain(std::vector{effect}, kRate);
        Frames out = noise(96000);
        run(chain, out);
        INFO(static_cast<int>(effect.kind));
        for (const float x : out.left) {
            REQUIRE(std::isfinite(x));
            REQUIRE(std::abs(x) < 1000.0f);
        }
    }
}
