// SPDX-License-Identifier: AGPL-3.0-or-later
// Shared audio DSP primitives in effect_parts.hpp: denormal flushing, dB/gain
// conversion, linear gliding laws, crossover clamping, and phase-aligned
// three-band Linkwitz-Riley splitting (ADR-0386, ADR-0389).
#include "dynamics.hpp"
#include "effect_parts.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <limits>
#include <numbers>
#include <span>
#include <vector>

using Catch::Matchers::WithinAbs;
using ghostnote::audio::detail::BlockRamp;
using ghostnote::audio::detail::crossoverTan;
using ghostnote::audio::detail::Cut;
using ghostnote::audio::detail::CutState;
using ghostnote::audio::detail::dbToGain;
using ghostnote::audio::detail::flush;
using ghostnote::audio::detail::flushDenormal;
using ghostnote::audio::detail::gainToDb;
using ghostnote::audio::detail::Glide;
using ghostnote::audio::detail::kHighestCrossoverShare;
using ghostnote::audio::detail::kLowestCrossover;
using ghostnote::audio::detail::kTiny;
using ghostnote::audio::detail::kTinyState;
using ghostnote::audio::detail::LinearGlide;
using ghostnote::audio::detail::Moving;
using ghostnote::audio::detail::ThreeBandSplit;

namespace {

constexpr double kRate = 48000.0;

double rms(std::span<const float> frames) {
    double sum = 0.0;
    for (const float x : frames) {
        sum += static_cast<double>(x) * static_cast<double>(x);
    }
    return std::sqrt(sum / static_cast<double>(frames.size()));
}

std::vector<float> sine(double frequency, std::size_t count) {
    std::vector<float> out(count);
    const double step = 2.0 * std::numbers::pi * frequency / kRate;
    for (std::size_t i = 0; i < count; ++i) {
        out[i] = static_cast<float>(0.5 * std::sin(step * static_cast<double>(i)));
    }
    return out;
}

} // namespace

TEST_CASE("effect_parts: flushDenormal and flush match silence thresholds",
          "[audio][effects][effect_parts]") {
    CHECK(flushDenormal(0.0f) == 0.0f);
    CHECK(flushDenormal(1e-25f) == 0.0f);
    CHECK(flushDenormal(-1e-25f) == 0.0f);
    CHECK(flushDenormal(std::numeric_limits<float>::denorm_min()) == 0.0f);
    CHECK(flushDenormal(kTiny) == kTiny);
    CHECK(flushDenormal(-kTiny) == -kTiny);
    CHECK(flush(1e-25f) == 0.0f);
    CHECK(flush(kTiny) == kTiny);

    CHECK(flushDenormal(0.0) == 0.0);
    CHECK(flushDenormal(1e-25) == 0.0);
    CHECK(flushDenormal(-1e-25) == 0.0);
    CHECK(flushDenormal(std::numeric_limits<double>::denorm_min()) == 0.0);
    CHECK(flushDenormal(kTinyState) == kTinyState);
    CHECK(flushDenormal(-kTinyState) == -kTinyState);

    CHECK(std::isnan(flushDenormal(std::numeric_limits<float>::quiet_NaN())));
    CHECK(std::isnan(flushDenormal(std::numeric_limits<double>::quiet_NaN())));
}

TEST_CASE("effect_parts: dbToGain and gainToDb round-trip accurately",
          "[audio][effects][effect_parts]") {
    CHECK(dbToGain(0.0) == 1.0);
    CHECK_THAT(gainToDb(1.0), WithinAbs(0.0, 1e-12));
    CHECK_THAT(dbToGain(20.0), WithinAbs(10.0, 1e-12));
    CHECK_THAT(dbToGain(-20.0), WithinAbs(0.1, 1e-12));
    CHECK_THAT(gainToDb(2.0), WithinAbs(6.020599913279624, 1e-12));

    for (const double db : {-120.0, -60.0, -24.0, -6.0, -0.5, 0.0, 3.0, 12.0, 24.0}) {
        INFO(db << " dB");
        CHECK_THAT(gainToDb(dbToGain(db)), WithinAbs(db, 1e-10));
    }
}

TEST_CASE("effect_parts: LinearGlide snaps, converges, and preserves target-deduping",
          "[audio][effects][effect_parts]") {
    Glide glide{.now = 1.0f, .to = 1.0f};
    glide.retune(0.25, 4, false);
    REQUIRE(glide.gliding());
    CHECK_THAT(glide.next(), WithinAbs(0.8125, 1e-6));
    // Retuning to the same target keeps the remaining step count intact.
    glide.retune(0.25, 4, false);
    CHECK(glide.left == 3);
    CHECK_THAT(glide.next(), WithinAbs(0.625, 1e-6));
    CHECK_THAT(glide.next(), WithinAbs(0.4375, 1e-6));
    CHECK(glide.next() == 0.25f);
    CHECK_FALSE(glide.gliding());
    CHECK(glide.next() == 0.25f);

    // Zero frames snaps immediately.
    glide.retune(0.75, 0, false);
    CHECK_FALSE(glide.gliding());
    CHECK(glide.now == 0.75f);
    CHECK(glide.to == 0.75f);

    // Explicit snap resets an active glide.
    glide.retune(2.0, 16, false);
    REQUIRE(glide.gliding());
    glide.retune(0.5, 16, true);
    CHECK_FALSE(glide.gliding());
    CHECK(glide.now == 0.5f);
    CHECK(glide.to == 0.5f);

    // Moving is LinearGlide<double> with exact final landing.
    Moving moving{};
    moving.retune(1.0, 5, false);
    for (int i = 0; i < 4; ++i) {
        moving.advance();
        CHECK(moving.left == 4 - i);
        CHECK_THAT(moving.now, WithinAbs(0.2 * static_cast<double>(i + 1), 1e-12));
    }
    moving.advance();
    CHECK(moving.left == 0);
    CHECK(moving.now == 1.0);
    static_assert(std::same_as<Moving, LinearGlide<double>>);
}

TEST_CASE("effect_parts: BlockRamp queries offsets, clamps advance, and cancels on current value",
          "[audio][effects][effect_parts]") {
    BlockRamp ramp{};
    ramp.go(4.0, 4);
    REQUIRE(ramp.moving());
    CHECK_THAT(ramp.at(0), WithinAbs(1.0, 1e-12));
    CHECK_THAT(ramp.at(1), WithinAbs(2.0, 1e-12));
    CHECK_THAT(ramp.at(3), WithinAbs(4.0, 1e-12));
    CHECK_THAT(ramp.at(10), WithinAbs(4.0, 1e-12));

    ramp.advance(2);
    CHECK(ramp.left == 2);
    CHECK_THAT(ramp.now, WithinAbs(2.0, 1e-12));

    // Retuning to the current value snaps immediately and stops the glide.
    ramp.go(2.0, 8);
    CHECK_FALSE(ramp.moving());
    CHECK(ramp.now == 2.0);
    CHECK(ramp.to == 2.0);

    // Zero frames snaps immediately.
    ramp.go(5.0, 0);
    CHECK_FALSE(ramp.moving());
    CHECK(ramp.now == 5.0);

    // Advancing past the end lands cleanly at the target.
    ramp.go(1.0, 3);
    ramp.advance(10);
    CHECK_FALSE(ramp.moving());
    CHECK(ramp.now == 1.0);
    CHECK(ramp.step == 0.0);
}

TEST_CASE("effect_parts: ThreeBandSplit sums flat and matches phase-aligned allpasses",
          "[audio][effects][effect_parts]") {
    // Clamping bounds of crossoverTan.
    CHECK_THAT(crossoverTan(0.5, kRate),
               WithinAbs(std::tan(std::numbers::pi * kLowestCrossover / kRate), 1e-12));
    CHECK_THAT(crossoverTan(kRate, kRate),
               WithinAbs(std::tan(std::numbers::pi * kHighestCrossoverShare), 1e-12));

    struct SplitPair {
        double low;
        double high;
    };
    const std::array<SplitPair, 4> pairs{
        {{80.0, 1200.0}, {150.0, 2500.0}, {400.0, 6000.0}, {1000.0, 10000.0}}};
    constexpr std::size_t kTotal = 24000;
    constexpr std::size_t kTail = 12000;

    for (const SplitPair& pair : pairs) {
        const Cut lowCut = Cut::at(crossoverTan(pair.low, kRate));
        const Cut highCut = Cut::at(crossoverTan(pair.high, kRate));

        for (const double freq :
             {20.0, 60.0, 150.0, 400.0, 1000.0, 2500.0, 6000.0, 12000.0, 19000.0}) {
            INFO(pair.low << "/" << pair.high << " Hz split at " << freq << " Hz");
            const std::vector<float> input = sine(freq, kTotal);
            std::vector<float> summed(kTotal);
            std::vector<float> reference(kTotal);
            ThreeBandSplit split{};
            CutState refLow{};
            CutState refHigh{};
            float maxDiff = 0.0f;

            for (std::size_t i = 0; i < kTotal; ++i) {
                std::array<float, 3> bands{};
                split.run(lowCut, highCut, input[i], bands);
                summed[i] = bands[0] + bands[1] + bands[2];
                reference[i] = refHigh.allpass(highCut, refLow.allpass(lowCut, input[i]));
                maxDiff = std::max(maxDiff, std::abs(summed[i] - reference[i]));
            }

            const double db = 20.0 * std::log10(rms(std::span<const float>(summed).last(kTail)) /
                                                rms(std::span<const float>(input).last(kTail)));
            CHECK_THAT(db, WithinAbs(0.0, 0.01));
            CHECK(maxDiff < 1e-4f);
        }
    }
}

TEST_CASE("effect_parts: ThreeBandSplit two-band mode zeroes high band and resetHigh clears state",
          "[audio][effects][effect_parts]") {
    const Cut lowCut = Cut::at(crossoverTan(200.0, kRate));
    const Cut highCut = Cut::at(crossoverTan(3000.0, kRate));
    const std::vector<float> input = sine(1000.0, 4096);

    ThreeBandSplit split{};
    CutState refLow{};
    float maxDiff = 0.0f;
    for (const float x : input) {
        std::array<float, 3> bands{1.0f, 1.0f, 1.0f};
        split.run(lowCut, highCut, false, x, bands);
        CHECK(bands[2] == 0.0f);
        maxDiff = std::max(maxDiff, std::abs((bands[0] + bands[1]) - refLow.allpass(lowCut, x)));
    }
    CHECK(maxDiff < 1e-4f);

    // Priming three-band mode populates high and lowsAllpass; resetHigh clears both.
    std::array<float, 3> bands{};
    split.run(lowCut, highCut, true, 0.5f, bands);
    CHECK((split.high.split.ic1 != 0.0f || split.lowsAllpass.ic1 != 0.0f));
    split.resetHigh();
    CHECK(split.high.split.ic1 == 0.0f);
    CHECK(split.high.split.ic2 == 0.0f);
    CHECK(split.lowsAllpass.ic1 == 0.0f);
    CHECK(split.lowsAllpass.ic2 == 0.0f);
}
