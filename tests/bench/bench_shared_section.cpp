// SPDX-License-Identifier: AGPL-3.0-or-later
// What saturating blocks in a row cost apart, each on its own oversampled
// section, and sharing one (ADR-0410, section 4, task 8).
#include <ghostnote/core/mix_effects.hpp>

#include "../audio/stages_in_a_row.hpp"
#include "oversampler.hpp"
#include "saturation_core.hpp"
#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <format>
#include <span>
#include <vector>

namespace {

using ghostnote::core::EffectKind;
using ghostnote::test::InARow;

constexpr double kRate = 48000.0;

// `n` frames of a sine at -12 dBFS, a period every 126 frames at the base
// rate, `factor` times slower.
std::vector<float> sine(std::size_t n, std::size_t factor) {
    std::vector<float> out(n);
    for (std::size_t i = 0; i < n; ++i) {
        out[i] = 0.25f * std::sin(static_cast<float>(i) * 0.05f / static_cast<float>(factor));
    }
    return out;
}

// 1 s of a sounding mono sine through `chain`, in blocks of 512.
float second(InARow& chain, std::vector<float>& block) {
    static const std::vector<float> kSine = sine(512, 1);
    for (int b = 0; b < 94; ++b) {
        std::ranges::copy(kSine, block.begin());
        chain.process(block);
    }
    return block[0];
}

} // namespace

TEST_CASE("shared section benchmarks", "[benchmark][audio][effects][rig]") {
    std::vector<float> block(512);
    const std::vector<EffectKind> one{EffectKind::Overdrive};
    const std::vector<EffectKind> two{EffectKind::Overdrive, EffectKind::Distortion};
    InARow oneApart(kRate, one, 12.0, 50.0, false, false);
    InARow oneShared(kRate, one, 12.0, 50.0, true, false);
    InARow twoApart(kRate, two, 12.0, 50.0, false, false);
    InARow twoShared(kRate, two, 12.0, 50.0, true, false);
    const std::vector<EffectKind> saturation{EffectKind::Saturation};
    InARow saturationApart(kRate, saturation, 12.0, 50.0, false, false);
    InARow saturationShared(kRate, saturation, 12.0, 50.0, true, false);
    InARow oneApartExport(kRate, one, 12.0, 50.0, false, true);
    InARow oneSharedExport(kRate, one, 12.0, 50.0, true, true);
    BENCHMARK("1 s of an overdrive into the amp, each on its own section (2x, 4x)") {
        return second(oneApart, block);
    };
    BENCHMARK("1 s of an overdrive into the amp, one section at 4x") {
        return second(oneShared, block);
    };
    BENCHMARK("1 s of two drives into the amp, each on its own section (2x, 2x, 4x)") {
        return second(twoApart, block);
    };
    BENCHMARK("1 s of two drives into the amp, one section at 4x") {
        return second(twoShared, block);
    };
    BENCHMARK("1 s of a saturation at 4x into the amp, each on its own section (4x, 4x)") {
        return second(saturationApart, block);
    };
    BENCHMARK("1 s of a saturation at 4x into the amp, one section at 4x") {
        return second(saturationShared, block);
    };
    BENCHMARK("1 s of an overdrive into the amp exported, each on its own section (4x, 8x)") {
        return second(oneApartExport, block);
    };
    BENCHMARK("1 s of an overdrive into the amp exported, one section at 8x") {
        return second(oneSharedExport, block);
    };

    // The two terms that decide it, free of what the shared runs above also
    // raise (the amp's tone stack, a drive's cut before its curve): what
    // sharing saves for each drive, its own section's filters up and down,
    // and what it adds, the drive's stages at the section's rate rather than
    // its own.
    namespace detail = ghostnote::audio::detail;
    for (const std::size_t factor : {std::size_t{2}, std::size_t{4}}) {
        detail::Oversampler over(kRate, factor, factor);
        BENCHMARK(std::format("1 s of filters up to {}x and down, nothing between", factor)) {
            for (int b = 0; b < 94; ++b) {
                over.process(block, {}, [](std::span<float>, std::span<float>) {});
            }
            return block[0];
        };
    }
    for (const std::size_t factor : {std::size_t{2}, std::size_t{4}, std::size_t{8}}) {
        ghostnote::core::Effect overdrive = ghostnote::core::Effect::of(EffectKind::Overdrive);
        detail::SaturationSettings settings =
            detail::drivePedalSettings(EffectKind::Overdrive, overdrive.values, false);
        settings.factor = 1;
        detail::SaturationCore core(kRate * static_cast<double>(factor), 2);
        core.set(settings, 0);
        const std::vector<float> input = sine(512 * factor, factor);
        std::vector<float> raised(512 * factor);
        BENCHMARK(std::format("1 s of an overdrive's stages at {}x, already raised", factor)) {
            for (int b = 0; b < 94; ++b) {
                std::ranges::copy(input, raised.begin());
                core.process(raised, {});
            }
            return raised[0];
        };
    }
}
