// SPDX-License-Identifier: AGPL-3.0-or-later
// What each kind of block costs a rig (ADR-0410, section 12): the probe
// timing every kind a rig has, with the variants that change its cost, at
// 48 kHz in blocks of 128. The figures decide which kinds have a cost worth
// keeping (costKey()) and are recorded in docs/performance.md.
#include <ghostnote/audio/input_level.hpp>
#include <ghostnote/audio/rig_cost.hpp>
#include <ghostnote/audio/sfz.hpp>
#include <ghostnote/audio/sfz_bank.hpp>
#include <ghostnote/audio/sound_font.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/names.hpp>
#include <ghostnote/core/rig.hpp>

#include "../audio/test_soundfont.hpp"
#include "../temporary_path.hpp"
#include "source_layers.hpp"
#include <catch2/catch_test_macros.hpp>

#ifdef _WIN32
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
// windows.h first
#include <psapi.h>
#endif

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <expected>
#include <filesystem>
#include <format>
#include <iostream>
#include <memory>
#include <string>
#include <string_view>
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

namespace {

// The bytes this process holds privately, where the system says (Windows);
// 0 elsewhere.
std::size_t privateBytes() {
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS_EX counters{};
    if (GetProcessMemoryInfo(GetCurrentProcess(),
                             reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters),
                             sizeof(counters)) != 0) {
        return counters.PrivateUsage;
    }
#endif
    return 0;
}

// The layers of an octaver and a whammy pedal with the levels given, the
// whammy by hand.
audio::detail::SourceLayers layersOf(int count) {
    core::Rig rig{.id = 1, .name = "Layers"};
    if (count >= 2) {
        core::Effect octaver = core::Effect::of(core::EffectKind::Octaver);
        octaver.values[core::OctaverParameter::kSecondLevel] = count >= 3 ? 100.0 : 0.0;
        rig.blocks.push_back({.id = 1, .effect = octaver});
    }
    if (count >= 6) {
        core::Effect whammy = core::Effect::of(core::EffectKind::Whammy);
        whammy.values[core::WhammyParameter::kDry] = 100.0;
        whammy.values[core::WhammyParameter::kPosition] = 50.0;
        rig.blocks.push_back({.id = 2, .effect = whammy});
    }
    rig.nextBlock = 3;
    return audio::detail::sourceLayersOf(&rig, std::nullopt);
}

void timeLayers(const std::string& name, const audio::SoundBank& bank) {
    const core::Instrument guitar{.kind = core::InstrumentKind::Fretted, .midiProgram = 25};
    const std::vector<int> programs{25};
    constexpr double kRate = 48000.0;
    double plainMs = 0.0;
    for (const int count : {1, 2, 3, 6}) {
        const audio::detail::SourceLayers layers = layersOf(count);
        REQUIRE((count == 1) == layers.plain());
        double best = 1.0e9;
        std::size_t voices = 0;
        std::size_t bytes = 0;
        for (int run = 0; run < 3; ++run) {
            const std::size_t before = privateBytes();
            std::unique_ptr<audio::TrackSound> sound =
                audio::detail::layeredSoundFor(bank, guitar, programs, kRate, true, layers);
            bytes = privateBytes() - std::min(privateBytes(), before);
            // A six-string chord, held over a second in blocks of 128.
            for (const int key : {40, 47, 52, 56, 59, 64}) {
                sound->noteOn(key, 100, {});
            }
            std::vector<float> left(128);
            std::vector<float> right(128);
            const auto start = std::chrono::steady_clock::now();
            for (int block = 0; block < 375; ++block) {
                if (sound->stereo()) {
                    sound->renderStereo(left, right);
                } else {
                    sound->render(left);
                }
            }
            best = std::min(best, std::chrono::duration<double, std::milli>(
                                      std::chrono::steady_clock::now() - start)
                                      .count());
            voices = sound->activeVoices();
        }
        if (count == 1) {
            plainMs = best;
        }
        std::cerr << std::format("source layers, {:<10} {} layer{}: {:>3} voices, {:>6.2f} ms a "
                                 "second ({:.2f} x), {:>7} bytes made\n",
                                 name, count, count == 1 ? " " : "s", voices, best, best / plainMs,
                                 bytes);
    }
}

} // namespace

// What a layer of an octaver or a whammy pedal costs (ADR-0410, section 7):
// the voices of its notes and the time they take, one sound of the bank for
// each layer, the samples shared. A six-string chord held a second.
TEST_CASE("source layers", "[benchmark][rigcost][pitch]") {
    timeLayers("built-in", *audio::builtinBank());
    auto program = audio::parseSfz("<region> sample=*sine ampeg_release=0.01\n",
                                   [](std::string_view) -> std::expected<std::string, std::string> {
                                       return std::unexpected(std::string("no includes here"));
                                   });
    REQUIRE(program.has_value());
    auto sfz = audio::SfzBank::load(*std::move(program), {}, "sine");
    REQUIRE(sfz.has_value());
    timeLayers("SFZ", **sfz);
    const std::filesystem::path path =
        ghostnote::testing::temporaryPath("ghostnote-bench-layers.sf2");
    audio::test::writeTestSoundFont(path, audio::test::defaultTestPresets());
    {
        const auto font = audio::SoundFont::open(path);
        REQUIRE(font.has_value());
        timeLayers("SoundFont", **font);
    }
    std::error_code ignored;
    std::filesystem::remove(path, ignored);
}
