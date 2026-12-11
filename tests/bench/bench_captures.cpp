// SPDX-License-Identifier: AGPL-3.0-or-later
// What a capture costs inside a rig (ADR-0212, ADR-0410 section 9): each
// size the trainer makes, played through a rig's capture block over a second
// of frames in blocks of 128, at 48 kHz and resampled from 44.1 kHz, and a
// capture prepared on the worker.
#include <ghostnote/audio/nam_captures.hpp>
#include <ghostnote/audio/rig.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/rig.hpp>

#include "../audio/nam_models.hpp"
#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <format>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace {

namespace audio = ghostnote::audio;
namespace core = ghostnote::core;
namespace testing = ghostnote::testing;

const std::vector<int> kA1Dilations = {1, 2, 4, 8, 16, 32, 64, 128, 256, 512};
const std::vector<int> kShortFirst = {1, 2, 4, 8, 16, 32, 64};
const std::vector<int> kLongSecond = {128, 256, 512, 1, 2, 4, 8, 16, 32, 64, 128, 256, 512};

core::Rig rigOf(const std::string& capture) {
    core::Rig rig{.id = 1, .name = "Amp"};
    rig.blocks.push_back({.id = 1,
                          .effect = core::Effect::of(core::EffectKind::Capture),
                          .files = {testing::captureFile(capture)}});
    rig.nextBlock = 2;
    return rig;
}

// A guitar's second, decaying notes and a little silence between them.
std::vector<float> guitar(double rate) {
    std::vector<float> out(static_cast<std::size_t>(rate));
    for (std::size_t i = 0; i < out.size(); ++i) {
        const double t = std::fmod(static_cast<double>(i) / rate, 0.25);
        out[i] =
            static_cast<float>(0.3 * std::sin(2.0 * 3.14159265 * 110.0 * t) * std::exp(-8.0 * t));
    }
    return out;
}

float play(audio::Rig& rig, std::vector<float>& frames, const std::vector<float>& input) {
    frames = input;
    for (std::size_t at = 0; at < frames.size(); at += 128) {
        rig.process(std::span(frames).subspan(at, std::min<std::size_t>(128, frames.size() - at)),
                    {});
    }
    return frames.back();
}

} // namespace

TEST_CASE("capture benchmarks", "[benchmark][capture]") {
    const std::vector<std::pair<std::string, std::string>> sizes = {
        {"A1 Nano", testing::waveNetCapture(4, kShortFirst, kLongSecond, 1)},
        {"A1 Feather", testing::waveNetCapture(8, kShortFirst, kLongSecond, 2)},
        {"A1 Lite", testing::waveNetCapture(12, kShortFirst, kLongSecond, 3)},
        {"A1 Standard", testing::waveNetCapture(16, kA1Dilations, kA1Dilations, 4)},
        {"A2-Lite", testing::a2Capture(3, 5)},
        {"A2-Full", testing::a2Capture(8, 6)},
    };
    const auto captures = audio::namCaptures();
    for (const double rate : {48000.0, 44100.0}) {
        const std::vector<float> input = guitar(rate);
        std::vector<float> frames;
        for (const auto& [name, text] : sizes) {
            audio::Rig rig(rigOf(text), rate, false, {}, audio::kindWidth, false, captures.get());
            REQUIRE(rig.problems().empty());
            BENCHMARK(std::format("{} over a second at {} Hz, in blocks of 128", name, rate)) {
                return play(rig, frames, input);
            };
        }
    }
    const core::Rig standard = rigOf(sizes[3].second);
    BENCHMARK("prepare an A1 Standard for 44.1 kHz: read, warm, measure its rest") {
        return audio::Rig(standard, 44100.0, false, {}, audio::kindWidth, false, captures.get())
            .latency();
    };
}
