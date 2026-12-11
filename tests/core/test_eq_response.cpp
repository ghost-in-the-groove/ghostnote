// SPDX-License-Identifier: AGPL-3.0-or-later
// An equaliser's response (ADR-0424): what each band does to each frequency,
// worked out from the sections the audio thread runs, kept band by band, and
// the auto gain's estimate.
#include <ghostnote/core/eq_response.hpp>
#include <ghostnote/core/mix_effects.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <span>
#include <vector>

using Catch::Approx;
using ghostnote::core::Effect;
using ghostnote::core::EffectKind;
using ghostnote::core::EqBand;
using ghostnote::core::EqCurve;
using ghostnote::core::EqShape;
using ghostnote::core::EqSlope;
using EqP = ghostnote::core::EqParameter;

namespace {

constexpr double kRate = 48000.0;

// What `band` does at `frequency`, in dB.
double at(const EqBand& band, double frequency) {
    const std::array<double, 1> frequencies{frequency};
    std::array<float, 1> decibels{};
    ghostnote::core::eqBandResponse(band, kRate, frequencies, decibels);
    return static_cast<double>(decibels[0]);
}

} // namespace

TEST_CASE("eq response: frequencies evenly spaced on a log scale", "[core][eq]") {
    std::array<double, 4> f{};
    ghostnote::core::logFrequencies(10.0, 10000.0, f);
    CHECK(f[0] == 10.0);
    CHECK(f[1] == Approx(100.0));
    CHECK(f[2] == Approx(1000.0));
    CHECK(f[3] == 10000.0);
    const auto& grid = ghostnote::core::eqEstimateFrequencies();
    CHECK(grid.front() == ghostnote::core::kEqLowest);
    CHECK(grid.back() == ghostnote::core::kEqHighest);
    // Six an octave: 2^(1/6) between neighbours, near enough.
    CHECK(grid[1] / grid[0] == Approx(std::pow(1000.0, 1.0 / 60.0)));
}

TEST_CASE("eq response: each shape where it acts", "[core][eq]") {
    const EqBand bell{.shape = EqShape::Bell, .frequency = 1000.0, .gain = 6.0, .q = 1.0};
    CHECK(at(bell, 1000.0) == Approx(6.0).margin(0.01));
    CHECK(std::abs(at(bell, 50.0)) < 0.1);
    CHECK(std::abs(at(bell, 15000.0)) < 0.1);
    EqBand cutBell = bell;
    cutBell.gain = -9.0;
    CHECK(at(cutBell, 1000.0) == Approx(-9.0).margin(0.01));
    // Matched to the analog prototype near the top too (Vicanek).
    EqBand high = bell;
    high.frequency = 16000.0;
    CHECK(at(high, 16000.0) == Approx(6.0).margin(0.05));

    // A cut of 12 dB an octave, Butterworth at Q 0.707: 3 dB down at its
    // frequency, 12 dB an octave below it far enough down.
    const EqBand lowCut{.shape = EqShape::LowCut, .frequency = 200.0, .q = 0.707};
    CHECK(at(lowCut, 200.0) == Approx(-3.01).margin(0.05));
    CHECK(at(lowCut, 25.0) - at(lowCut, 50.0) == Approx(-12.0).margin(0.3));
    CHECK(std::abs(at(lowCut, 5000.0)) < 0.05);
    EqBand steep = lowCut;
    steep.slope = EqSlope::FortyEight;
    CHECK(at(steep, 200.0) == Approx(-3.01).margin(0.1));
    CHECK(at(steep, 25.0) - at(steep, 50.0) == Approx(-48.0).margin(1.0));
    const EqBand highCut{.shape = EqShape::HighCut, .frequency = 2000.0, .q = 0.707};
    CHECK(at(highCut, 2000.0) == Approx(-3.01).margin(0.05));
    CHECK(std::abs(at(highCut, 50.0)) < 0.05);

    const EqBand lowShelf{.shape = EqShape::LowShelf, .frequency = 200.0, .gain = 8.0};
    CHECK(at(lowShelf, 20.0) == Approx(8.0).margin(0.1));
    CHECK(at(lowShelf, 200.0) == Approx(4.0).margin(0.2)); // half way at its frequency
    CHECK(std::abs(at(lowShelf, 10000.0)) < 0.05);
    const EqBand highShelf{.shape = EqShape::HighShelf, .frequency = 5000.0, .gain = -6.0};
    CHECK(at(highShelf, 19000.0) == Approx(-6.0).margin(0.2));
    CHECK(std::abs(at(highShelf, 100.0)) < 0.05);

    const EqBand notch{.shape = EqShape::Notch, .frequency = 3000.0, .q = 4.0};
    CHECK(at(notch, 3000.0) < -60.0);
    CHECK(std::abs(at(notch, 300.0)) < 0.05);

    // What changes nothing draws flat.
    EqBand off = bell;
    off.bypassed = true;
    CHECK(at(off, 1000.0) == 0.0);
    CHECK(at(EqBand{}, 1000.0) == 0.0);
    EqBand flat = bell;
    flat.gain = 0.0;
    CHECK(at(flat, 1000.0) == 0.0);
}

TEST_CASE("eq response: a curve kept band by band, worked out again where it changed",
          "[core][eq]") {
    std::vector<double> frequencies(481);
    ghostnote::core::logFrequencies(20.0, 20000.0, frequencies);
    EqCurve curve(kRate, frequencies);
    Effect eq = Effect::of(EffectKind::Equalizer);
    CHECK_FALSE(curve.take(eq.values)); // nothing sounds: flat already
    CHECK(std::ranges::all_of(curve.bands(), [](float db) { return db == 0.0f; }));

    const EqBand bell{.shape = EqShape::Bell, .frequency = 1000.0, .gain = 6.0, .q = 1.0};
    const EqBand shelf{.shape = EqShape::LowShelf, .frequency = 100.0, .gain = -4.0};
    ghostnote::core::setEqBand(eq.values, 4, bell);
    ghostnote::core::setEqBand(eq.values, 7, shelf);
    CHECK(curve.take(eq.values));
    CHECK_FALSE(curve.take(eq.values)); // the same values: nothing to do
    for (std::size_t i = 0; i < frequencies.size(); i += 40) {
        CHECK(curve.bands()[i] ==
              Approx(at(bell, frequencies[i]) + at(shelf, frequencies[i])).margin(1e-4));
        CHECK(curve.band(4)[i] == Approx(at(bell, frequencies[i])).margin(1e-6));
    }
    CHECK(curve.bandValue(4) == bell);
    CHECK(std::ranges::all_of(curve.band(5), [](float db) { return db == 0.0f; }));

    // A band dragged before the song changes.
    EqBand dragged = bell;
    dragged.frequency = 4000.0;
    CHECK(curve.takeBand(4, dragged));
    CHECK_FALSE(curve.takeBand(4, dragged));
    const auto peak = std::ranges::max_element(curve.band(4)) - curve.band(4).begin();
    CHECK(frequencies[static_cast<std::size_t>(peak)] == Approx(4000.0).epsilon(0.02));

    // Removed: flat again, and the other band alone in the sum.
    ghostnote::core::setEqBand(eq.values, 4, EqBand{});
    CHECK(curve.take(eq.values));
    CHECK(curve.bands()[0] == Approx(curve.band(7)[0]));
    CHECK(std::ranges::all_of(curve.band(4), [](float db) { return db == 0.0f; }));
    // A free band's values moving change nothing drawn.
    EqBand freeBand{};
    freeBand.frequency = 300.0;
    ghostnote::core::setEqBand(eq.values, 9, freeBand);
    CHECK_FALSE(curve.take(eq.values));
}

TEST_CASE("eq response: the auto gain's estimate", "[core][eq]") {
    Effect eq = Effect::of(EffectKind::Equalizer);
    CHECK(ghostnote::core::eqAutoGain(eq.values, kRate) == 0.0);
    // A shelf raising everything below 20 kHz by 6 dB: about 6 dB down.
    ghostnote::core::setEqBand(eq.values, 4,
                               {.shape = EqShape::LowShelf, .frequency = 21000.0, .gain = 6.0});
    CHECK(ghostnote::core::eqAutoGain(eq.values, kRate) == Approx(-6.0).margin(0.6));
    // A narrow cut takes little off pink noise; a boost the other way.
    eq = Effect::of(EffectKind::Equalizer);
    ghostnote::core::setEqBand(
        eq.values, 4, {.shape = EqShape::Bell, .frequency = 1000.0, .gain = -12.0, .q = 8});
    const double narrow = ghostnote::core::eqAutoGain(eq.values, kRate);
    CHECK(narrow > 0.0);
    CHECK(narrow < 1.0);
    // Its output gain and the switch itself are not what it estimates.
    eq.values[EqP::kOutput] = 6.0;
    eq.values[EqP::kAutoGain] = 1.0;
    CHECK(ghostnote::core::eqAutoGain(eq.values, kRate) == narrow);
    // Within its range however much the bands do.
    for (std::size_t b = 4; b < 12; ++b) {
        ghostnote::core::setEqBand(
            eq.values, b, {.shape = EqShape::LowShelf, .frequency = 21000.0, .gain = 30.0});
    }
    CHECK(ghostnote::core::eqAutoGain(eq.values, kRate) == -ghostnote::core::kMostAutoGain);
    CHECK(ghostnote::core::eqLevelChange(std::array<float, 2>{0.0f, 0.0f}) == 0.0);
}

TEST_CASE("eq response: what a click adds, and the free band it takes", "[core][eq]") {
    using ghostnote::core::eqShapeAt;
    CHECK(eqShapeAt(22.0) == EqShape::LowCut);
    CHECK(eqShapeAt(1000.0) == EqShape::Bell);
    CHECK(eqShapeAt(18000.0) == EqShape::HighCut);
    CHECK(ghostnote::core::eqShelfOf(EqShape::LowCut) == EqShape::LowShelf);
    CHECK(ghostnote::core::eqShelfOf(EqShape::HighCut) == EqShape::HighShelf);
    CHECK_FALSE(ghostnote::core::eqShelfOf(EqShape::Bell));

    Effect eq = Effect::of(EffectKind::Equalizer);
    CHECK(ghostnote::core::firstFreeEqBand(eq.values) == EqP::kMacroBands);
    for (std::size_t b = EqP::kMacroBands; b < EqP::kBands; ++b) {
        ghostnote::core::setEqBand(eq.values, b, {.shape = EqShape::Bell, .gain = 1.0});
    }
    CHECK(ghostnote::core::firstFreeEqBand(eq.values) == 0);
    ghostnote::core::setEqBand(eq.values, 0, {.shape = EqShape::LowShelf});
    CHECK(ghostnote::core::firstFreeEqBand(eq.values) == 1);
}
