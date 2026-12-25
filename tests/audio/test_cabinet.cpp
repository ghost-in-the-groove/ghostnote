// SPDX-License-Identifier: AGPL-3.0-or-later
// The guitar cabinet (ADR-0410, section 10): its impulse responses read,
// trimmed, resampled, levelled and blended into one, kept once, and
// convolved with a crossfade when the response changes.
#include <ghostnote/audio/cabinet_curve.hpp>
#include <ghostnote/audio/rig.hpp>
#include <ghostnote/audio/wav_writer.hpp>
#include <ghostnote/core/asset.hpp>
#include <ghostnote/core/builtin_cabinets.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/rig.hpp>

#include "cabinet.hpp"
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace audio = ghostnote::audio;
namespace core = ghostnote::core;
using audio::detail::Cabinet;
using audio::detail::cabinetResponse;
using audio::detail::cabinetSamples;
using audio::detail::ConvolutionResponse;

namespace {

constexpr double kRate = 48000.0;

// A cabinet-like response: `delay` frames of silence, then noise falling
// 60 dB every `decay` frames, `frames` long.
std::vector<float> response(std::size_t frames, std::size_t delay, double decay,
                            std::uint32_t seed = 1) {
    std::vector<float> out(frames, 0.0f);
    for (std::size_t i = delay; i < frames; ++i) {
        seed = (seed * 1664525U) + 1013904223U;
        const double noise = (static_cast<double>(seed >> 8U) / (1U << 24U)) - 0.5;
        out[i] = static_cast<float>(noise *
                                    std::pow(10.0, -3.0 * static_cast<double>(i - delay) / decay));
    }
    return out;
}

core::AssetRef fileOf(std::span<const float> samples, double rate, std::uint16_t channels = 1,
                      std::string name = "Cab") {
    const std::vector<std::byte> wav =
        audio::encodeWav(samples, {.sampleRate = static_cast<std::uint32_t>(rate),
                                   .channels = channels,
                                   .encoding = audio::WavEncoding::Float32});
    std::vector<std::uint8_t> bytes(wav.size());
    std::memcpy(bytes.data(), wav.data(), wav.size());
    return core::Asset::make(std::move(bytes), {.kind = core::AssetKind::ImpulseResponse,
                                                .extension = "wav",
                                                .name = std::move(name),
                                                .author = {},
                                                .licence = {}});
}

core::Effect cabinetAt(double level) {
    core::Effect effect = core::Effect::of(core::EffectKind::Cabinet);
    effect.values[core::CabinetParameter::kLevel] = level;
    return effect;
}

// `in` convolved with `h`, directly: the reference.
std::vector<float> convolved(std::span<const float> in, std::span<const float> h) {
    std::vector<float> out(in.size(), 0.0f);
    for (std::size_t n = 0; n < in.size(); ++n) {
        double sum = 0.0;
        for (std::size_t k = 0; k < h.size() && k <= n; ++k) {
            sum += static_cast<double>(h[k]) * static_cast<double>(in[n - k]);
        }
        out[n] = static_cast<float>(sum);
    }
    return out;
}

std::vector<float> noise(std::size_t frames, std::uint32_t seed = 7) {
    std::vector<float> out(frames);
    for (float& sample : out) {
        seed = (seed * 1664525U) + 1013904223U;
        sample = static_cast<float>((static_cast<double>(seed >> 8U) / (1U << 24U)) - 0.5);
    }
    return out;
}

// Runs `cabinet` over `frames` in blocks of `block`, mono.
void run(Cabinet& cabinet, std::span<float> frames, std::size_t block = 100) {
    for (std::size_t at = 0; at < frames.size(); at += block) {
        cabinet.prepare();
        cabinet.run(frames.subspan(at, std::min(block, frames.size() - at)), {});
    }
}

double largestDifference(std::span<const float> a, std::span<const float> b) {
    double worst = 0.0;
    for (std::size_t i = 0; i < a.size(); ++i) {
        worst = std::max(worst, std::abs(static_cast<double>(a[i]) - static_cast<double>(b[i])));
    }
    return worst;
}

} // namespace

TEST_CASE("Cabinet: where a response is heard", "[audio][cabinet]") {
    std::vector<float> samples(1000, 0.0f);
    CHECK(audio::detail::heardStart(samples) == 1000);
    CHECK(audio::detail::heardEnd(samples) == 0);
    samples[100] = 1.0f;
    samples[101] = 0.0005f; // under -60 dB of the peak: not the first sound
    samples[99] = 0.0005f;
    samples[300] = 0.01f;   // its energy 1e-4 of the whole: heard
    samples[400] = 0.0001f; // 1e-8: not heard
    CHECK(audio::detail::heardStart(samples) == 100);
    CHECK(audio::detail::heardEnd(samples) == 301);
}

TEST_CASE("Cabinet: levelled by its weighted energy", "[audio][cabinet]") {
    std::vector<float> impulse(64, 0.0f);
    impulse[0] = 1.0f;
    CHECK(audio::detail::weightedGain(impulse, kRate) == Catch::Approx(1.0).epsilon(1e-6));
    impulse[0] = 0.25f;
    CHECK(audio::detail::weightedGain(impulse, kRate) == Catch::Approx(4.0).epsilon(1e-6));
    CHECK(audio::detail::weightedGain(std::vector<float>(64, 0.0f), kRate) == 1.0);
}

TEST_CASE("Cabinet: a response trimmed, resampled and levelled", "[audio][cabinet]") {
    // Two seconds at 44.1 kHz: 10 ms of silence, then a slow decay that
    // rings past half a second.
    const std::vector<float> raw = response(88200, 441, 44100.0);
    const auto samples = cabinetSamples(std::vector{fileOf(raw, 44100.0)}, 50.0, kRate);
    REQUIRE(samples.has_value());
    CHECK(samples->size() == 24000); // half a second at 48 kHz
    CHECK(audio::detail::heardStart(*samples) < 4);
    CHECK(audio::detail::weightedGain(*samples, kRate) == Catch::Approx(1.0).epsilon(1e-4));
    CHECK(std::abs(samples->back()) < 1e-4f); // faded out where it was cut

    // A short one keeps its length, but its unheard end; stereo channels
    // are averaged.
    const std::vector<float> shortOne = response(4800, 0, 480.0);
    std::vector<float> stereo(shortOne.size() * 2);
    for (std::size_t i = 0; i < shortOne.size(); ++i) {
        stereo[2 * i] = shortOne[i];
        stereo[(2 * i) + 1] = shortOne[i];
    }
    const auto fromStereo = cabinetSamples(std::vector{fileOf(stereo, kRate, 2)}, 50.0, kRate);
    const auto fromMono = cabinetSamples(std::vector{fileOf(shortOne, kRate)}, 50.0, kRate);
    REQUIRE(fromStereo.has_value());
    REQUIRE(fromMono.has_value());
    CHECK(fromStereo->size() < 4800);
    CHECK(fromStereo->size() > 240);
    CHECK(largestDifference(*fromStereo, *fromMono) < 1e-6);
}

TEST_CASE("Cabinet: two microphones blended into one response", "[audio][cabinet]") {
    // The second microphone 48 frames (1 ms) further from the speaker.
    const core::AssetRef close = fileOf(response(4800, 10, 480.0, 1), kRate);
    const core::AssetRef far = fileOf(response(4800, 58, 480.0, 2), kRate);
    const auto first = cabinetSamples(std::vector{close}, 50.0, kRate);
    const auto onlyFirst = cabinetSamples(std::vector{close, far}, 0.0, kRate);
    const auto onlySecond = cabinetSamples(std::vector{close, far}, 100.0, kRate);
    const auto both = cabinetSamples(std::vector{close, far}, 50.0, kRate);
    REQUIRE(first.has_value());
    REQUIRE(onlyFirst.has_value());
    REQUIRE(onlySecond.has_value());
    REQUIRE(both.has_value());
    CHECK(largestDifference(*first, std::span(*onlyFirst).first(first->size())) < 1e-5);
    // The silence before the first sound of either is trimmed from both, so
    // the second keeps its millisecond.
    CHECK(audio::detail::heardStart(*onlySecond) == 48);
    CHECK(audio::detail::weightedGain(*both, kRate) == Catch::Approx(1.0).epsilon(1e-4));
}

TEST_CASE("Cabinet: a file that holds no response is refused", "[audio][cabinet]") {
    const auto notWav = core::Asset::make(std::vector<std::uint8_t>(64, 7),
                                          {.kind = core::AssetKind::ImpulseResponse,
                                           .extension = "wav",
                                           .name = "Broken",
                                           .author = {},
                                           .licence = {}});
    const auto broken = cabinetSamples(std::vector<core::AssetRef>{notWav}, 50.0, kRate);
    REQUIRE_FALSE(broken.has_value());
    CHECK(broken.error().starts_with("Broken: "));
    const auto silent =
        cabinetSamples(std::vector{fileOf(std::vector<float>(100, 0.0f), kRate)}, 50.0, kRate);
    REQUIRE_FALSE(silent.has_value());
    CHECK(silent.error() == "Cab: it holds no sound");
    CHECK_FALSE(cabinetSamples({}, 50.0, kRate).has_value());
}

TEST_CASE("Cabinet: one response kept for every track that plays it", "[audio][cabinet]") {
    const std::vector files{fileOf(response(2400, 0, 480.0, 11), kRate)};
    const auto a = cabinetResponse(files, 50.0, kRate);
    const auto b = cabinetResponse(files, 70.0, kRate); // one file: the blend is not used
    const auto c = cabinetResponse(files, 50.0, 44100.0);
    REQUIRE(a.has_value());
    REQUIRE(b.has_value());
    REQUIRE(c.has_value());
    CHECK(a->get() == b->get());
    CHECK(a->get() != c->get());
}

TEST_CASE("Cabinet: without a response the sound passes through", "[audio][cabinet]") {
    Cabinet cabinet(cabinetAt(6.0), kRate);
    std::vector<float> frames = noise(1000);
    const std::vector<float> dry = frames;
    run(cabinet, frames);
    CHECK(frames == dry);
    CHECK_FALSE(cabinet.convolves());
    cabinet.offer(nullptr);
    run(cabinet, frames);
    CHECK(frames == dry);
}

TEST_CASE("Cabinet: the response convolved at its level, however the frames are cut",
          "[audio][cabinet]") {
    const std::vector<float> h = response(3000, 0, 600.0, 3);
    for (const std::size_t block :
         {std::size_t{1}, std::size_t{64}, std::size_t{100}, std::size_t{1000}}) {
        CAPTURE(block);
        Cabinet cabinet(cabinetAt(-6.0), kRate);
        cabinet.offer(ConvolutionResponse::make(h));
        std::vector<float> frames = noise(4000);
        std::vector<float> wanted = convolved(frames, h);
        for (float& sample : wanted) {
            sample *= static_cast<float>(std::pow(10.0, -6.0 / 20.0));
        }
        run(cabinet, frames, block);
        CHECK(cabinet.convolves());
        CHECK(largestDifference(frames, wanted) < 1e-4);
    }
}

TEST_CASE("Cabinet: two sides summed into one and given back on both", "[audio][cabinet]") {
    const std::vector<float> h = response(500, 0, 100.0, 5);
    Cabinet cabinet(cabinetAt(0.0), kRate);
    cabinet.offer(ConvolutionResponse::make(h));
    std::vector<float> left = noise(1000, 1);
    std::vector<float> right = noise(1000, 2);
    std::vector<float> mono(1000);
    for (std::size_t i = 0; i < mono.size(); ++i) {
        mono[i] = 0.5f * (left[i] + right[i]);
    }
    cabinet.prepare();
    cabinet.run(left, right);
    CHECK(left == right);
    CHECK(largestDifference(left, convolved(mono, h)) < 1e-4);
}

TEST_CASE("Cabinet: a new response crossfaded in over 64 frames", "[audio][cabinet]") {
    const std::vector<float> first = response(800, 0, 200.0, 8);
    const std::vector<float> second = response(800, 0, 200.0, 9);
    Cabinet cabinet(cabinetAt(0.0), kRate);
    cabinet.offer(ConvolutionResponse::make(first));
    std::vector<float> before = noise(2000, 4);
    run(cabinet, before);

    cabinet.offer(ConvolutionResponse::make(second));
    std::vector<float> frames = noise(2000, 5);
    const std::vector<float> in = frames;
    run(cabinet, frames, 50);
    // After the fade, the new response alone, over what came in since it
    // was taken.
    const std::vector<float> wanted = convolved(in, second);
    CHECK(largestDifference(std::span(frames).subspan(64), std::span(wanted).subspan(64)) < 1e-4);
    // During it, between the two.
    CHECK(largestDifference(std::span(frames).first(64), std::span(wanted).first(64)) > 1e-4);

    // Taken away, it fades to the sound as it comes.
    cabinet.offer(nullptr);
    std::vector<float> dry = noise(500, 6);
    const std::vector<float> asItComes = dry;
    run(cabinet, dry);
    CHECK(largestDifference(std::span(dry).subspan(64), std::span(asItComes).subspan(64)) == 0.0);
    CHECK_FALSE(cabinet.convolves());
}

TEST_CASE("Cabinet: many responses offered while it plays", "[audio][cabinet]") {
    // Each offer frees what the audio thread gave back; none is lost or
    // freed twice (the sanitizers check it).
    Cabinet cabinet(cabinetAt(0.0), kRate);
    std::vector<float> frames(256, 0.0f);
    for (std::uint32_t i = 0; i < 40; ++i) {
        cabinet.offer(i % 5 == 4 ? nullptr
                                 : ConvolutionResponse::make(response(300, 0, 100.0, i + 20)));
        if (i % 3 != 0) {
            run(cabinet, frames, 32);
        }
    }
    CHECK(cabinet.offered() == nullptr);
}

namespace {

// A rig of one cabinet block playing `files`.
core::Rig cabinetRig(std::vector<core::AssetRef> files, double blend = 50.0) {
    core::Rig rig{.id = 1, .name = "Amp"};
    core::Effect effect = cabinetAt(0.0);
    effect.values[core::CabinetParameter::kBlend] = blend;
    rig.blocks.push_back({.id = 1, .effect = effect, .files = std::move(files)});
    rig.nextBlock = 2;
    return rig;
}

void runRig(audio::Rig& rig, std::span<float> frames, std::size_t block = 128) {
    for (std::size_t at = 0; at < frames.size(); at += block) {
        rig.process(frames.subspan(at, std::min(block, frames.size() - at)), {});
    }
}

} // namespace

TEST_CASE("Cabinet in a rig: its files' response convolved", "[audio][cabinet][rig]") {
    const std::vector files{fileOf(response(2400, 24, 600.0, 31), 44100.0)};
    const core::Rig rig = cabinetRig(files);
    audio::Rig engine(rig, kRate, false);
    CHECK_FALSE(engine.stereo());
    std::vector<float> frames = noise(3000, 12);
    const auto h = cabinetSamples(files, 50.0, kRate);
    REQUIRE(h.has_value());
    const std::vector<float> wanted = convolved(frames, *h);
    runRig(engine, frames);
    CHECK(largestDifference(frames, wanted) < 1e-4);
}

TEST_CASE("Cabinet in a rig: its tail rings out in the first block too", "[audio][cabinet][rig]") {
    // An export's first block, a second long, takes the response and holds
    // the whole of a short sound and what rings after it.
    const std::vector files{fileOf(response(4800, 0, 9600.0, 35), kRate)};
    std::vector<float> whole = noise(48000, 18);
    std::fill(whole.begin() + 2000, whole.end(), 0.0f);
    std::vector<float> pieces = whole;
    const auto h = cabinetSamples(files, 50.0, kRate);
    REQUIRE(h.has_value());
    const std::vector<float> wanted = convolved(std::span(whole).first(8000), *h);

    audio::Rig exported(cabinetRig(files), kRate, false);
    runRig(exported, whole, whole.size());
    audio::Rig played(cabinetRig(files), kRate, false);
    runRig(played, pieces, 480);
    CHECK(largestDifference(std::span(whole).first(8000), wanted) < 1e-4);
    CHECK(largestDifference(whole, pieces) < 1e-6);
}

TEST_CASE("Cabinet in a rig: two sides summed into it, the track kept stereo",
          "[audio][cabinet][rig]") {
    CHECK(audio::kindWidth(core::EffectKind::Cabinet) == audio::KindWidth::Mono);
    const std::vector files{fileOf(response(600, 0, 200.0, 32), kRate)};
    audio::Rig engine(cabinetRig(files), kRate, true);
    CHECK(engine.stereo());
    std::vector<float> left = noise(1000, 13);
    std::vector<float> right = noise(1000, 14);
    engine.process(left, right);
    CHECK(left == right);
}

TEST_CASE("Cabinet in a rig: with no file, or one that is not a response, the sound passes",
          "[audio][cabinet][rig]") {
    const auto notWav = core::Asset::make(std::vector<std::uint8_t>(64, 7),
                                          {.kind = core::AssetKind::ImpulseResponse,
                                           .extension = "wav",
                                           .name = "Broken",
                                           .author = {},
                                           .licence = {}});
    for (const auto& files : {std::vector<core::AssetRef>{}, std::vector<core::AssetRef>{notWav}}) {
        audio::Rig engine(cabinetRig(files), kRate, false);
        std::vector<float> frames = noise(1000, 15);
        const std::vector<float> dry = frames;
        runRig(engine, frames);
        CHECK(frames == dry);
    }
}

TEST_CASE("Cabinet in a rig: new files are a new response, crossfaded in where it is kept",
          "[audio][cabinet][rig]") {
    const std::vector first{fileOf(response(1200, 0, 300.0, 33), kRate)};
    const std::vector second{fileOf(response(1200, 0, 300.0, 34), kRate)};
    core::Rig rig = cabinetRig(first);
    audio::Rig engine(rig, kRate, false);
    std::vector<float> before = noise(2000, 16);
    runRig(engine, before);

    // Its values alone still fit; new files or a new blend between two do
    // not, but the rig carries them, its cabinet taking the new response.
    core::Rig louder = rig;
    louder.blocks[0].effect.values[core::CabinetParameter::kLevel] = 3.0;
    CHECK(engine.fits(louder));
    core::Rig changed = rig;
    changed.blocks[0].files = second;
    CHECK_FALSE(engine.fits(changed));
    CHECK(engine.carries(changed, false, {}));
    core::Rig blended = cabinetRig({first[0], second[0]}, 30.0);
    CHECK_FALSE(engine.fits(blended));

    engine.offerResponses(changed);
    CHECK(engine.fits(changed));
    CHECK(engine.update(changed));
    std::vector<float> frames = noise(2000, 17);
    const auto h = cabinetSamples(second, 50.0, kRate);
    REQUIRE(h.has_value());
    const std::vector<float> wanted = convolved(frames, *h);
    runRig(engine, frames);
    CHECK(largestDifference(std::span(frames).subspan(64), std::span(wanted).subspan(64)) < 1e-4);
}

TEST_CASE("Cabinet: each cabinet that comes with the program loads and renders",
          "[audio][cabinet][builtin]") {
    // At the rate of the song and at another (the response is resampled).
    for (const double rate : {48000.0, 44100.0}) {
        for (std::size_t index = 0; index < core::builtinCabinets().size(); ++index) {
            const core::BuiltinCabinet& cabinet = core::builtinCabinets()[index];
            CAPTURE(cabinet.name, rate);
            const std::vector<core::AssetRef> files{core::builtinCabinetAsset(index)};
            const auto samples = cabinetSamples(files, 50.0, rate);
            REQUIRE(samples.has_value());
            CHECK(samples->size() > 500);
            // A note of the guitar's range through it: sound, finite, and not
            // blown up by the response.
            const auto response = cabinetResponse(files, 50.0, rate);
            REQUIRE(response.has_value());
            Cabinet convolution(cabinetAt(0.0), rate);
            convolution.offer(*response);
            std::vector<float> played(4800);
            for (std::size_t i = 0; i < played.size(); ++i) {
                played[i] = 0.3f * std::sin(0.05f * static_cast<float>(i));
            }
            run(convolution, played);
            double energy = 0.0;
            for (const float sample : played) {
                REQUIRE(std::isfinite(sample));
                REQUIRE(std::abs(sample) < 4.0f);
                energy += static_cast<double>(sample) * static_cast<double>(sample);
            }
            CHECK(energy > 1.0);
        }
    }
}

namespace {

core::AssetRef missed(const core::AssetRef& file) {
    return core::Asset::withoutBytes(file->hash(), file->about());
}

} // namespace

TEST_CASE("Cabinet in a rig: with its files missing the sound passes as if it were off",
          "[audio][cabinet][rig][missing]") {
    const core::AssetRef close = fileOf(response(2400, 24, 600.0, 41), kRate);
    const core::AssetRef far = fileOf(response(2400, 60, 600.0, 42), kRate);
    // Its level, which would be heard if it played, and two sides into it.
    core::Rig rig = cabinetRig({missed(close), missed(far)}, 30.0);
    rig.blocks[0].effect.values[core::CabinetParameter::kLevel] = -12.0;
    core::Rig off = cabinetRig({close, far}, 30.0);
    off.blocks[0].effect.bypassed = true;
    for (const bool stereo : {false, true}) {
        INFO("in stereo: " << stereo);
        audio::Rig engine(rig, kRate, stereo);
        audio::Rig bypassed(off, kRate, stereo);
        CHECK(engine.problems().empty());
        CHECK(engine.latency() == bypassed.latency());
        std::vector<float> left = noise(2000, 43);
        std::vector<float> right = stereo ? noise(2000, 44) : std::vector<float>();
        std::vector<float> offLeft = left;
        std::vector<float> offRight = right;
        engine.process(left, right);
        bypassed.process(offLeft, offRight);
        CHECK(left == offLeft);
        CHECK(right == offRight);
        if (!stereo) {
            CHECK(left == noise(2000, 43));
        }
    }
}

TEST_CASE("Cabinet in a rig: with one of its two files missing it plays the other alone",
          "[audio][cabinet][rig][missing]") {
    const core::AssetRef close = fileOf(response(2400, 24, 600.0, 45), kRate);
    const core::AssetRef far = fileOf(response(2400, 60, 600.0, 46), kRate);
    const auto played = [](const std::vector<core::AssetRef>& files) {
        audio::Rig engine(cabinetRig(files, 80.0), kRate, false);
        std::vector<float> frames = noise(2000, 47);
        runRig(engine, frames);
        return frames;
    };
    CHECK(played({missed(close), far}) == played({far}));
    CHECK(played({close, missed(far)}) == played({close}));
}

TEST_CASE("Cabinet in a rig: a file found is heard, its hash being the one it had",
          "[audio][cabinet][rig][missing]") {
    const core::AssetRef file = fileOf(response(1200, 0, 300.0, 48), kRate);
    const core::Rig missing = cabinetRig({missed(file)});
    const core::Rig found = cabinetRig({file});
    audio::Rig engine(missing, kRate, false);
    std::vector<float> before = noise(2000, 49);
    runRig(engine, before);
    CHECK(engine.fits(missing));
    CHECK_FALSE(engine.fits(found));
    CHECK(engine.carries(found, false, {}));
    engine.offerResponses(found);
    CHECK(engine.update(found));
    std::vector<float> frames = noise(2000, 50);
    const auto h = cabinetSamples(std::vector{file}, 50.0, kRate);
    REQUIRE(h.has_value());
    const std::vector<float> wanted = convolved(frames, *h);
    runRig(engine, frames);
    CHECK(largestDifference(std::span(frames).subspan(64), std::span(wanted).subspan(64)) < 1e-4);
}

TEST_CASE("Cabinet: the curve the window draws is the response the block plays",
          "[audio][cabinet]") {
    // A short click rings flat; a long ring at one pitch stands out where it rings.
    std::vector<float> click(256, 0.0f);
    click[0] = 1.0f;
    const auto flat = audio::cabinetCurve(std::vector{fileOf(click, kRate)}, 0.0, kRate);
    REQUIRE(flat.has_value());
    REQUIRE(flat->decibels.size() > 30);
    CHECK(audio::CabinetCurve::hertzOf(0) == Catch::Approx(62.5));
    CHECK(audio::CabinetCurve::hertzOf(flat->decibels.size() - 1) <= 12000.0 * 1.0001);
    for (const double level : flat->decibels) {
        CHECK(level == Catch::Approx(flat->decibels.front()).margin(0.01));
    }

    std::vector<float> ring(4800, 0.0f);
    for (std::size_t i = 0; i < ring.size(); ++i) {
        ring[i] = static_cast<float>(
            std::sin(2.0 * 3.14159265358979 * 1000.0 * static_cast<double>(i) / kRate) *
            std::exp(-static_cast<double>(i) / 2400.0));
    }
    const auto rung = audio::cabinetCurve(std::vector{fileOf(ring, kRate)}, 0.0, kRate);
    REQUIRE(rung.has_value());
    const auto top = std::ranges::max_element(rung->decibels);
    CHECK(audio::CabinetCurve::hertzOf(static_cast<std::size_t>(top - rung->decibels.begin())) ==
          Catch::Approx(1000.0).epsilon(0.1));
    CHECK(*top - rung->decibels.front() > 20.0);

    // What no cabinet plays has no curve, and a lower rate stops lower.
    CHECK_FALSE(audio::cabinetCurve({}, 0.0, kRate).has_value());
    const auto low = audio::cabinetCurve(std::vector{fileOf(click, 16000.0, 1)}, 0.0, 16000.0);
    REQUIRE(low.has_value());
    CHECK(low->decibels.size() < flat->decibels.size());
}
