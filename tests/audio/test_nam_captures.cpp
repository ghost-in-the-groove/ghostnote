// SPDX-License-Identifier: AGPL-3.0-or-later
// Captures NeuralAmpModelerCore plays (ADR-0212, ADR-0410 section 9), with
// small generated WaveNets (nam_models.hpp): read from memory, resampled
// around at another rate, silence kept silent, the same samples however the
// frames come.
#include <ghostnote/audio/nam_captures.hpp>
#include <ghostnote/audio/rig.hpp>
#include <ghostnote/core/rig.hpp>

#include "nam_models.hpp"
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace audio = ghostnote::audio;
namespace core = ghostnote::core;
using ghostnote::testing::captureFile;
using ghostnote::testing::smallCapture;

namespace {

std::unique_ptr<audio::Capture> prepared(const std::string& text, double rate,
                                         audio::CaptureSize size = audio::CaptureSize::Light) {
    auto capture =
        audio::namCaptures()->prepare(*captureFile(text), size, rate, audio::kCaptureFrames);
    REQUIRE(capture.has_value());
    return std::move(*capture);
}

std::vector<float> guitar(std::size_t n, double rate) {
    std::vector<float> out(n, 0.0f);
    for (std::size_t i = 0; i < n; ++i) {
        const double t = static_cast<double>(i) / rate;
        out[i] =
            static_cast<float>(0.3 * std::sin(2.0 * 3.14159265 * 110.0 * t) * std::exp(-2.0 * t));
    }
    return out;
}

std::vector<float> inBlocks(audio::Capture& capture, std::vector<float> frames, std::size_t block) {
    for (std::size_t at = 0; at < frames.size(); at += block) {
        capture.process(std::span(frames).subspan(at, std::min(block, frames.size() - at)));
    }
    return frames;
}

} // namespace

TEST_CASE("NAM captures: a capture read from the bytes a rig carries plays its sound",
          "[audio][capture][nam]") {
    const auto capture = prepared(smallCapture(7, -9.5), 48000.0);
    // Its network runs in steps of 64 frames, whatever the blocks.
    CHECK(capture->latencyFrames() == 63);
    CHECK(capture->about().architecture == "WaveNet");
    CHECK(capture->about().name == "Test amp");
    CHECK(capture->about().modeledBy == "Tests");
    CHECK(capture->about().rate == 48000.0);
    REQUIRE(capture->loudness().has_value());
    CHECK(*capture->loudness() == -9.5);
    CHECK_FALSE(prepared(smallCapture(), 48000.0)->loudness().has_value());
    const std::vector<float> input = guitar(4800, 48000.0);
    const std::vector<float> output = inBlocks(*capture, input, 256);
    CHECK(output != input);
    CHECK(std::ranges::any_of(output, [](float x) { return std::abs(x) > 1e-4f; }));
}

TEST_CASE("NAM captures: what cannot be played is refused, saying why", "[audio][capture][nam]") {
    const auto source = audio::namCaptures();
    const auto refused = [&](const std::string& text) {
        auto capture = source->prepare(*captureFile(text, "Odd"), audio::CaptureSize::Light,
                                       48000.0, audio::kCaptureFrames);
        REQUIRE_FALSE(capture.has_value());
        return capture.error();
    };
    CHECK(refused("not a capture").starts_with("Odd is not a capture that can be played: "));
    CHECK(refused(R"({"version":"0.5.0","architecture":"Nothing","config":{},"weights":[]})")
              .starts_with("Odd is not a capture that can be played: "));
    // A SlimmableWavenet frees its old network inside process() (ADR-0212).
    std::string slimmable = smallCapture();
    slimmable.replace(slimmable.find(R"("gated":false)"), 13,
                      R"("gated":false,"slimmable":{"method":"channels"})");
    CHECK(refused(slimmable) == "Odd is a slimmable WaveNet, which is not played yet");
    const auto response = core::Asset::make({1, 2, 3}, {.kind = core::AssetKind::ImpulseResponse,
                                                        .extension = "wav",
                                                        .name = "Room",
                                                        .author = {},
                                                        .licence = {}});
    CHECK(source->prepare(*response, audio::CaptureSize::Light, 48000.0, 256).error() ==
          "Room is not a capture");
}

TEST_CASE("NAM captures: a file of two sizes plays the one asked for", "[audio][capture][nam]") {
    const std::vector<float> input = guitar(2400, 48000.0);
    const auto played = [&](audio::CaptureSize size) {
        return inBlocks(*prepared(ghostnote::testing::twoSizeCapture(), 48000.0, size), input, 256);
    };
    const std::vector<float> light = played(audio::CaptureSize::Light);
    CHECK(light != played(audio::CaptureSize::Full));
    CHECK(light == played(audio::CaptureSize::Light));
}

TEST_CASE("NAM captures: the same samples however the frames are cut into blocks",
          "[audio][capture][nam]") {
    for (const double rate : {48000.0, 44100.0, 96000.0}) {
        INFO("at " << rate << " Hz");
        const std::vector<float> input = guitar(6000, rate);
        const std::vector<float> whole = inBlocks(*prepared(smallCapture(), rate), input, 256);
        for (const std::size_t block :
             {std::size_t{1}, std::size_t{17}, std::size_t{100}, std::size_t{255}}) {
            INFO("blocks of " << block);
            CHECK(inBlocks(*prepared(smallCapture(), rate), input, block) == whole);
        }
    }
}

TEST_CASE("NAM captures: resampled around at another rate, late by less than 256 frames and a step",
          "[audio][capture][nam]") {
    const auto source = audio::namCaptures();
    CHECK(source->latencyAt(48000.0) == 63);
    for (const double rate : {44100.0, 88200.0, 96000.0, 32000.0}) {
        INFO("at " << rate << " Hz");
        const std::int64_t late = source->latencyAt(rate);
        // The resamplers less than 256, and a step of 64 frames at 48 kHz.
        CHECK(late > 63);
        CHECK(late < 256 + static_cast<std::int64_t>(std::ceil(64.0 * rate / 48000.0)) + 1);
        const auto capture = prepared(smallCapture(), rate);
        CHECK(capture->latencyFrames() == late);
        // Nothing comes out before the frames it is late by.
        const std::vector<float> out = inBlocks(*capture, guitar(1000, rate), 128);
        CHECK(std::all_of(out.begin(), out.begin() + late, [](float x) { return x == 0.0f; }));
        CHECK(std::ranges::any_of(out, [](float x) { return x != 0.0f; }));
    }
}

TEST_CASE("NAM captures: silence in stays silence out once it has settled, without a reset",
          "[audio][capture][nam]") {
    for (const double rate : {48000.0, 44100.0}) {
        INFO("at " << rate << " Hz");
        const auto capture = prepared(smallCapture(), rate);
        // Silence from the start: its rest output is taken off.
        const std::vector<float> quiet = inBlocks(*capture, std::vector<float>(2000, 0.0f), 256);
        CHECK(std::ranges::all_of(quiet, [](float x) { return std::abs(x) < 1e-7f; }));
        // After a sound, silence once its settle time has gone by.
        std::vector<float> sound = guitar(3000, rate);
        sound.resize(3000 + static_cast<std::size_t>(capture->settleFrames()) + 500, 0.0f);
        const std::vector<float> out = inBlocks(*capture, sound, 256);
        const std::size_t settled = 3000 + static_cast<std::size_t>(capture->settleFrames());
        CHECK(std::all_of(out.begin() + static_cast<std::ptrdiff_t>(settled), out.end(),
                          [](float x) { return std::abs(x) < 1e-7f; }));
        // Stopped in the middle of a sound, settle() makes it as after silence.
        const auto fresh = prepared(smallCapture(), rate);
        static_cast<void>(inBlocks(*capture, guitar(500, rate), 100));
        capture->settle();
        const std::vector<float> after = inBlocks(*capture, guitar(1500, rate), 100);
        const std::vector<float> wanted = inBlocks(*fresh, guitar(1500, rate), 100);
        float worst = 0.0f;
        for (std::size_t i = 0; i < after.size(); ++i) {
            worst = std::max(worst, std::abs(after[i] - wanted[i]));
        }
        CHECK(worst < 1e-6f);
    }
}

TEST_CASE("NAM captures: a rig plays its capture block's file", "[audio][capture][nam][rig]") {
    core::Rig rig{.id = 1, .name = "Amp"};
    rig.blocks.push_back({.id = 1,
                          .effect = core::Effect::of(core::EffectKind::Capture),
                          .files = {captureFile(smallCapture())}});
    rig.nextBlock = 2;
    const auto source = audio::namCaptures();
    CHECK(audio::Rig::latencyOf(rig, 44100.0, false, source.get()) == source->latencyAt(44100.0));
    audio::Rig engine(rig, 44100.0, false, {}, audio::kindWidth, false, source.get());
    CHECK(engine.problems().empty());
    std::vector<float> frames = guitar(4410, 44100.0);
    const std::vector<float> dry = frames;
    for (std::size_t at = 0; at < frames.size(); at += 512) {
        engine.process(
            std::span(frames).subspan(at, std::min<std::size_t>(512, frames.size() - at)), {});
    }
    CHECK(frames != dry);
    CHECK(engine.latency() == source->latencyAt(44100.0));
}
