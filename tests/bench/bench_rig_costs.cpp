// SPDX-License-Identifier: AGPL-3.0-or-later
// What each kind of block costs a rig (ADR-0410, section 12): the probe
// timing every kind a rig has, with the variants that change its cost, at
// 48 kHz in blocks of 128. The figures decide which kinds have a cost worth
// keeping (costKey()) and are recorded in docs/performance.md.
#include <ghostnote/audio/input_level.hpp>
#include <ghostnote/audio/rig_cost.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/names.hpp>
#include <ghostnote/core/rig.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <format>
#include <iostream>
#include <string>
#include <vector>

namespace {

namespace audio = ghostnote::audio;
namespace core = ghostnote::core;

void time(const std::string& label, const core::Effect& effect) {
    core::Rig rig{.id = 1, .name = "Cost"};
    rig.blocks.push_back({.id = 1, .effect = effect});
    rig.nextBlock = 2;
    const auto share = audio::measureBlock(rig.blocks.front(), 48000.0);
    const std::string key = audio::costKey(rig.blocks.front(), 48000.0);
    if (share) {
        std::cerr << std::format("{:<26} {:>8.3f} %   {}\n", label, *share * 100.0,
                                 key.empty() ? "(not kept: too small to count)" : key);
    }
}

} // namespace

TEST_CASE("rig block costs", "[benchmark][rigcost]") {
    for (const core::EffectKind kind : core::enumValues<core::EffectKind>()) {
        if (kind == core::EffectKind::Capture || kind == core::EffectKind::Cabinet ||
            kind == core::EffectKind::Split || kind == core::EffectKind::Mix) {
            continue;
        }
        time(std::string(core::nameOf(kind)), core::Effect::of(kind));
    }
    for (const core::AmpVoicing voicing : core::enumValues<core::AmpVoicing>()) {
        core::Effect amp = core::Effect::of(core::EffectKind::Amp);
        amp.values[core::AmpParameter::kVoicing] = static_cast<double>(voicing);
        time(std::format("amp {}", core::nameOf(voicing)), amp);
    }
    for (const core::ReverbType type : core::enumValues<core::ReverbType>()) {
        core::Effect reverb = core::Effect::of(core::EffectKind::Reverb);
        reverb.values[core::ReverbParameter::kType] = static_cast<double>(type);
        time(std::format("reverb {}", core::nameOf(type)), reverb);
    }
    core::Effect compressor = core::Effect::of(core::EffectKind::Compressor);
    compressor.values[core::CompressorParameter::kOversample] = 1.0;
    time("compressor oversampled", compressor);
}

// What the probe of an instrument's level (ADR-0410, section 12) takes when a
// song is prepared: four loud notes of the built-in synthesizer, 0.5 s each.
TEST_CASE("input level probe", "[benchmark][rigcost]") {
    const core::Instrument guitar{.kind = core::InstrumentKind::Fretted, .midiProgram = 25};
    const std::vector<int> programs{25};
    const auto bank = audio::builtinBank();
    double best = 1.0e9;
    for (int run = 0; run < 5; ++run) {
        const auto start = std::chrono::steady_clock::now();
        const audio::InputLevel level = audio::probeInputLevel(*bank, guitar, programs);
        const double ms =
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start)
                .count();
        best = std::min(best, ms);
        REQUIRE(level.gain > 0.0);
    }
    std::cerr << std::format("input level probe, built-in guitar: {:.2f} ms (2 s of sound)\n",
                             best);
}
