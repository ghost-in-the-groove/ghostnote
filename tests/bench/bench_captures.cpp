// SPDX-License-Identifier: AGPL-3.0-or-later
// What a capture costs inside a rig (ADR-0212, ADR-0410 section 9): each
// size the trainer makes, played through a rig's capture block over a second
// of frames in blocks of 128, at 48 kHz and resampled from 44.1 kHz, a
// capture prepared on the worker, and captures inside full rig chains on
// corpus songs through Player and OfflineRenderer.
#include <ghostnote/audio/nam_captures.hpp>
#include <ghostnote/audio/offline_renderer.hpp>
#include <ghostnote/audio/player.hpp>
#include <ghostnote/audio/rig.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/audio/wav_writer.hpp>
#include <ghostnote/core/asset.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/io/open.hpp>

#include "../audio/nam_models.hpp"
#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
// windows.h before psapi.h
#include <psapi.h>
#endif

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <format>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace {

namespace audio = ghostnote::audio;
namespace core = ghostnote::core;
namespace io = ghostnote::io;
namespace testing = ghostnote::testing;

constexpr std::size_t kBlockFrames = 128;

const std::vector<int> kA1Dilations = {1, 2, 4, 8, 16, 32, 64, 128, 256, 512};
const std::vector<int> kShortFirst = {1, 2, 4, 8, 16, 32, 64};
const std::vector<int> kLongSecond = {128, 256, 512, 1, 2, 4, 8, 16, 32, 64, 128, 256, 512};

// Private bytes committed by this process on Windows; 0 elsewhere.
std::size_t privateBytes() {
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS_EX counters{};
    counters.cb = sizeof(counters);
    if (K32GetProcessMemoryInfo(GetCurrentProcess(),
                                reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters),
                                sizeof(counters)) != 0) {
        return counters.PrivateUsage;
    }
#endif
    return 0;
}

double mib(std::size_t bytes) {
    return static_cast<double>(bytes) / (1024.0 * 1024.0);
}

std::filesystem::path corpusDir() {
    const std::filesystem::path fromCwd = std::filesystem::path("tests") / "corpus";
    if (std::filesystem::exists(fromCwd / "gp" / "guitar-techniques.gp")) {
        return fromCwd;
    }
    return std::filesystem::path(__FILE__).parent_path().parent_path() / "corpus";
}

core::Song loadCorpusSong(const std::filesystem::path& relativePath) {
    const auto opened = io::openFile(corpusDir() / relativePath);
    REQUIRE(opened.has_value());
    return opened->song;
}

// A 300 ms synthetic cabinet impulse response as a 24-bit mono WAV asset.
core::AssetRef cabinetAsset(double rate = 48000.0, std::uint32_t seed = 19) {
    std::vector<float> samples(static_cast<std::size_t>(rate * 0.3));
    for (std::size_t i = 0; i < samples.size(); ++i) {
        seed = (seed * 1664525U) + 1013904223U;
        const double noise = (static_cast<double>(seed >> 8U) / (1U << 24U)) - 0.5;
        samples[i] = static_cast<float>(
            noise * std::pow(10.0, -3.0 * static_cast<double>(i) / (0.3 * rate)));
    }
    const std::vector<std::byte> wav =
        audio::encodeWav(samples, {.sampleRate = static_cast<std::uint32_t>(rate),
                                   .channels = 1,
                                   .encoding = audio::WavEncoding::Pcm24});
    std::vector<std::uint8_t> bytes(wav.size());
    std::memcpy(bytes.data(), wav.data(), wav.size());
    return core::Asset::make(std::move(bytes), {.kind = core::AssetKind::ImpulseResponse,
                                                .extension = "wav",
                                                .name = "Bench Cabinet",
                                                .author = {},
                                                .licence = {}});
}

core::RigBlock makeCaptureBlock(core::RigBlockId id, const core::AssetRef& asset) {
    core::Effect effect = core::Effect::of(core::EffectKind::Capture);
    effect.values[core::CaptureParameter::kQuality] =
        static_cast<double>(core::CaptureQuality::Full);
    return {.id = id, .effect = std::move(effect), .files = {asset}};
}

core::RigBlock makeCabinetBlock(core::RigBlockId id, const core::AssetRef& ir) {
    return {.id = id, .effect = core::Effect::of(core::EffectKind::Cabinet), .files = {ir}};
}

core::Rig rigOf(const std::string& capture) {
    core::Rig rig{.id = 1, .name = "Amp"};
    rig.blocks.push_back(makeCaptureBlock(1, testing::captureFile(capture)));
    rig.nextBlock = 2;
    return rig;
}

// Overdrive -> [optional Amp or Capture] -> Cabinet -> Reverb.
core::Rig chainRig(const core::AssetRef& ir, bool useAmp,
                   const std::optional<core::AssetRef>& capture) {
    core::Rig rig{.id = 1, .name = "Guitar Chain"};
    rig.blocks.push_back(
        {.id = rig.nextBlock++, .effect = core::Effect::of(core::EffectKind::Overdrive)});
    if (capture) {
        rig.blocks.push_back(makeCaptureBlock(rig.nextBlock++, *capture));
    } else if (useAmp) {
        rig.blocks.push_back(
            {.id = rig.nextBlock++, .effect = core::Effect::of(core::EffectKind::Amp)});
    }
    rig.blocks.push_back(makeCabinetBlock(rig.nextBlock++, ir));
    rig.blocks.push_back(
        {.id = rig.nextBlock++, .effect = core::Effect::of(core::EffectKind::Reverb)});
    return rig;
}

// Returns a copy of `song` with every Amp block keeping its Amp or swapped for
// `capture`, and ensuring every Cabinet block has `ir` (inserting one after an
// Amp/Capture when none already follows).
core::Song withCapturesInRigs(const core::Song& base, const core::AssetRef& ir,
                              const std::optional<core::AssetRef>& capture,
                              std::size_t& ampBlocksOut, std::size_t& tracksWithAmpOut) {
    core::Song song = base;
    ampBlocksOut = 0;
    tracksWithAmpOut = 0;
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        const auto& existing = song.track(t).rigs();
        if (existing.empty()) {
            continue;
        }
        bool trackHadAmp = false;
        std::vector<core::Rig> updated;
        updated.reserve(existing.size());
        for (const core::Rig& src : existing) {
            core::Rig rig = src;
            for (core::RigBlock& block : rig.blocks) {
                if (block.effect.kind == core::EffectKind::Cabinet && block.files.empty()) {
                    block.files = {ir};
                }
            }
            const bool explicitCables = std::ranges::any_of(
                rig.blocks, [](const core::RigBlock& b) { return !b.from.empty(); });
            std::vector<core::RigBlock> blocks;
            blocks.reserve(rig.blocks.size() + 2);
            for (std::size_t i = 0; i < rig.blocks.size(); ++i) {
                core::RigBlock block = rig.blocks[i];
                const bool isAmp = block.effect.kind == core::EffectKind::Amp;
                if (isAmp) {
                    trackHadAmp = true;
                    ++ampBlocksOut;
                    if (capture) {
                        core::RigBlock replacement = makeCaptureBlock(block.id, *capture);
                        replacement.from = std::move(block.from);
                        replacement.at = block.at;
                        block = std::move(replacement);
                    }
                }
                const core::RigBlockId keptId = block.id;
                blocks.push_back(std::move(block));
                const bool nextIsCab = (i + 1 < rig.blocks.size()) &&
                                       rig.blocks[i + 1].effect.kind == core::EffectKind::Cabinet;
                if (isAmp && !nextIsCab) {
                    const core::RigBlockId cabId = rig.nextBlock++;
                    core::RigBlock cab = makeCabinetBlock(cabId, ir);
                    if (explicitCables) {
                        cab.from = {core::RigCable::ofBlock(keptId)};
                    }
                    for (std::size_t j = i + 1; j < rig.blocks.size(); ++j) {
                        for (core::RigCable& cable : rig.blocks[j].from) {
                            if (cable.from == keptId) {
                                cable.from = cabId;
                            }
                        }
                    }
                    blocks.push_back(std::move(cab));
                }
            }
            rig.blocks = std::move(blocks);
            updated.push_back(std::move(rig));
        }
        if (trackHadAmp) {
            ++tracksWithAmpOut;
        }
        song.setRigs(t, std::move(updated));
    }
    return song;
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
    for (std::size_t at = 0; at < frames.size(); at += kBlockFrames) {
        rig.process(
            std::span(frames).subspan(at, std::min<std::size_t>(kBlockFrames, frames.size() - at)),
            {});
    }
    return frames.back();
}

struct SongTiming {
    double durationSec = 0.0;
    double loadMs = 0.0;
    double loadDeltaMiB = 0.0;
    double minMs = 0.0;
    double meanMs = 0.0;
    double renderDeltaMiB = 0.0;
    double peak = 0.0;
    bool slept = false;
    double settleSec = 0.0;
    double silentMsPerSec = 0.0;
};

SongTiming measurePlayerSong(const core::Song& song, const audio::Sequence& sequence,
                             const std::shared_ptr<const audio::CaptureSource>& captures,
                             double rate, int timedRuns,
                             std::vector<std::unique_ptr<audio::Player>>& keptPlayers) {
    SongTiming result;
    std::vector<float> left(kBlockFrames);
    std::vector<float> right(kBlockFrames);

    // Prepare on a fresh Player and retain it so PrivateUsage delta is not
    // masked by reusing the previous variant's freed heap pages.
    const std::size_t beforeLoad = privateBytes();
    const auto loadStart = std::chrono::steady_clock::now();
    auto player = std::make_unique<audio::Player>(rate);
    player->setCaptureSource(captures);
    player->load(song, sequence);
    result.loadMs =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - loadStart)
            .count();
    const std::size_t afterLoad = privateBytes();
    result.loadDeltaMiB = afterLoad > beforeLoad ? mib(afterLoad - beforeLoad) : 0.0;
    result.durationSec = player->duration();
    const auto songBlocks = static_cast<std::size_t>(
        std::ceil((result.durationSec * rate) / static_cast<double>(kBlockFrames)));

    const auto runOnce = [&](bool trackPeak) {
        player->seek(0.0);
        player->play();
        float peak = 0.0f;
        const auto start = std::chrono::steady_clock::now();
        for (std::size_t b = 0; b < songBlocks; ++b) {
            player->render(left, right);
            if (trackPeak) {
                for (std::size_t i = 0; i < kBlockFrames; ++i) {
                    peak = std::max(peak, std::max(std::abs(left[i]), std::abs(right[i])));
                }
            }
        }
        const double ms =
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start)
                .count();
        if (trackPeak) {
            result.peak = static_cast<double>(peak);
        }
        return ms;
    };

    // Warm-up pass (fills internal caches and checks output is non-silent).
    static_cast<void>(runOnce(true));

    // Measure how long after the song's end until playback sleeps.
    const auto maxSettleBlocks = static_cast<std::size_t>(std::ceil((15.0 * rate) / kBlockFrames));
    std::size_t settleBlocks = 0;
    while (settleBlocks < maxSettleBlocks) {
        player->render(left, right);
        ++settleBlocks;
        if (!player->wasActive()) {
            result.slept = true;
            break;
        }
    }
    result.settleSec = static_cast<double>(settleBlocks * kBlockFrames) / rate;

    // Measure 2 seconds of settled silence.
    const auto silentBlocks = static_cast<std::size_t>(std::ceil((2.0 * rate) / kBlockFrames));
    const auto silentStart = std::chrono::steady_clock::now();
    for (std::size_t b = 0; b < silentBlocks; ++b) {
        player->render(left, right);
    }
    const double silentMs =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - silentStart)
            .count();
    result.silentMsPerSec = silentMs / (static_cast<double>(silentBlocks * kBlockFrames) / rate);

    const std::size_t beforeTimed = privateBytes();
    double sum = 0.0;
    double best = 1.0e12;
    for (int run = 0; run < timedRuns; ++run) {
        const double ms = runOnce(false);
        sum += ms;
        best = std::min(best, ms);
    }
    const std::size_t afterTimed = privateBytes();
    result.minMs = best;
    result.meanMs = sum / static_cast<double>(timedRuns);
    result.renderDeltaMiB = afterTimed > beforeTimed ? mib(afterTimed - beforeTimed) : 0.0;
    keptPlayers.push_back(std::move(player));
    return result;
}

struct OfflineTiming {
    double durationSec = 0.0;
    double minMs = 0.0;
    double meanMs = 0.0;
};

OfflineTiming measureOfflineSong(const core::Song& song, const audio::Sequence& sequence,
                                 const std::shared_ptr<const audio::CaptureSource>& captures,
                                 double rate, unsigned threads, int timedRuns) {
    OfflineTiming result;
    const auto runOnce = [&] {
        const auto start = std::chrono::steady_clock::now();
        audio::OfflineRenderer renderer(
            song, sequence,
            {.sampleRate = rate, .tail = 2.0, .threads = threads, .captures = captures});
        const std::vector<float> rendered = renderer.renderRest();
        result.durationSec = static_cast<double>(rendered.size() / 2) / rate;
        return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start)
            .count();
    };
    static_cast<void>(runOnce());
    double sum = 0.0;
    double best = 1.0e12;
    for (int run = 0; run < timedRuns; ++run) {
        const double ms = runOnce();
        sum += ms;
        best = std::min(best, ms);
    }
    result.minMs = best;
    result.meanMs = sum / static_cast<double>(timedRuns);
    return result;
}

void measureRigSilenceSleep(const std::string& name, const std::string& captureText,
                            const std::shared_ptr<const audio::CaptureSource>& captures,
                            double rate) {
    audio::Rig rig(rigOf(captureText), rate, false, {}, audio::kindWidth, false, captures.get());
    REQUIRE(rig.problems().empty());
    const std::vector<float> input = guitar(rate);
    std::vector<float> frames = input;
    for (std::size_t at = 0; at < frames.size(); at += kBlockFrames) {
        rig.process(
            std::span(frames).subspan(at, std::min<std::size_t>(kBlockFrames, frames.size() - at)),
            {});
    }
    const auto maxBlocks = static_cast<std::size_t>(std::ceil((2.0 * rate) / kBlockFrames));
    std::size_t settleBlocks = 0;
    bool slept = false;
    while (settleBlocks < maxBlocks) {
        frames.assign(kBlockFrames, 0.0f);
        rig.process(frames, {});
        ++settleBlocks;
        if (!rig.awake()) {
            slept = true;
            break;
        }
    }
    const auto silentBlocks = static_cast<std::size_t>(std::ceil(rate / kBlockFrames));
    const auto start = std::chrono::steady_clock::now();
    for (std::size_t b = 0; b < silentBlocks; ++b) {
        std::ranges::fill(frames, 0.0f);
        rig.process(frames, {});
    }
    const double silentMs =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    std::printf("  silence-sleep %-12s @ %5.1f kHz: slept=%s settle=%.1f ms silent=%.3f ms/s\n",
                name.c_str(), rate / 1000.0, slept ? "yes" : "no",
                1000.0 * static_cast<double>(settleBlocks * kBlockFrames) / rate,
                silentMs / (static_cast<double>(silentBlocks * kBlockFrames) / rate));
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

TEST_CASE("capture song benchmarks", "[benchmark][capture][capture-song]") {
    const auto captures = audio::namCaptures();
    const core::AssetRef ir = cabinetAsset(48000.0, 19);
    const std::string a2LiteText = testing::a2Capture(3, 5);
    const std::string a2FullText = testing::a2Capture(8, 6);
    const std::string a1StdText = testing::waveNetCapture(16, kA1Dilations, kA1Dilations, 4);

    struct Variant {
        std::string label;
        bool useAmp = false;
        std::optional<core::AssetRef> asset{};
    };
    const std::vector<Variant> soloVariants = {
        {"no capture", false, std::nullopt},
        {"built-in Amp", true, std::nullopt},
        {"A2-Lite", false, testing::captureFile(a2LiteText, "A2-Lite")},
        {"A2-Full", false, testing::captureFile(a2FullText, "A2-Full")},
        {"A1 Standard", false, testing::captureFile(a1StdText, "A1 Standard")},
    };
    const std::vector<Variant> multiVariants = {
        {"built-in Amp", true, std::nullopt},
        {"A2-Lite", false, testing::captureFile(a2LiteText, "A2-Lite")},
        {"A2-Full", false, testing::captureFile(a2FullText, "A2-Full")},
        {"A1 Standard", false, testing::captureFile(a1StdText, "A1 Standard")},
    };

    // Warm the resampler design cache for 44.1 kHz before timing loads.
    static_cast<void>(captures->latencyAt(44100.0));

    // Solo corpus song: guitar-techniques.gp (1 electric guitar track, bends,
    // palm mutes, harmonics, dead notes, rests, repeats).
    const core::Song soloBase =
        loadCorpusSong(std::filesystem::path("gp") / "guitar-techniques.gp");
    std::printf("\ncapture song benchmark: guitar-techniques.gp (%zu track, %zu measures)\n",
                soloBase.trackCount(), soloBase.measureCount());
    std::printf("chain: Overdrive -> [variant] -> Cabinet (300 ms IR) -> Reverb, Player 128-frame "
                "blocks, 5 timed runs\n");
    for (const double rate : {48000.0, 44100.0}) {
        std::printf("\n  rate %.1f kHz:\n", rate / 1000.0);
        // Warm the cabinet IR cache and built-in instrument probe once at this rate.
        {
            core::Song warmSong = soloBase;
            warmSong.setRigs(0, {chainRig(ir, false, std::nullopt)});
            audio::Player warm(rate);
            warm.setCaptureSource(captures);
            warm.load(warmSong, audio::Sequence(warmSong));
        }
        std::vector<std::unique_ptr<audio::Player>> kept;
        for (const Variant& variant : soloVariants) {
            core::Song song = soloBase;
            song.setRigs(0, {chainRig(ir, variant.useAmp, variant.asset)});
            const audio::Sequence seq(song);
            const SongTiming t = measurePlayerSong(song, seq, captures, rate, 5, kept);
            REQUIRE(t.peak > 1e-4);
            std::printf("  %-12s  dur=%5.2fs  min=%6.1f ms (%5.2f%% core)  mean=%6.1f ms "
                        "(%5.2f%%)  load=%5.1f ms (+%4.2f MiB)  render_d=%+4.2f MiB  "
                        "slept=%s (%.2fs)  silent=%.3f ms/s\n",
                        variant.label.c_str(), t.durationSec, t.minMs,
                        100.0 * t.minMs / (t.durationSec * 1000.0), t.meanMs,
                        100.0 * t.meanMs / (t.durationSec * 1000.0), t.loadMs, t.loadDeltaMiB,
                        t.renderDeltaMiB, t.slept ? "yes" : "no", t.settleSec, t.silentMsPerSec);
        }
    }

    // Multi-track corpus song with imported Guitar Pro rigs and switching:
    // rig-chain.gp.
    const core::Song multiBase = loadCorpusSong(std::filesystem::path("gp") / "rig-chain.gp");
    std::size_t ampBlocks = 0;
    std::size_t tracksWithAmp = 0;
    const core::Song multiBaseline =
        withCapturesInRigs(multiBase, ir, std::nullopt, ampBlocks, tracksWithAmp);
    std::printf("\ncapture song benchmark: rig-chain.gp (%zu tracks, %zu measures, "
                "%zu tracks with Amp, %zu Amp blocks replaced)\n",
                multiBase.trackCount(), multiBase.measureCount(), tracksWithAmp, ampBlocks);
    std::printf("Player (single thread, 128-frame blocks, 3 timed runs):\n");
    for (const double rate : {48000.0, 44100.0}) {
        std::printf("\n  rate %.1f kHz:\n", rate / 1000.0);
        // Warm cabinet IR cache and built-in probes at this rate.
        {
            audio::Player warm(rate);
            warm.setCaptureSource(captures);
            warm.load(multiBaseline, audio::Sequence(multiBaseline));
        }
        std::vector<std::unique_ptr<audio::Player>> kept;
        for (const Variant& variant : multiVariants) {
            std::size_t amps = 0;
            std::size_t ampTracks = 0;
            const core::Song song =
                withCapturesInRigs(multiBase, ir, variant.asset, amps, ampTracks);
            const audio::Sequence seq(song);
            const SongTiming t = measurePlayerSong(song, seq, captures, rate, 3, kept);
            REQUIRE(t.peak > 1e-4);
            std::printf("  %-12s  dur=%5.2fs  min=%6.1f ms (%5.2f%% core)  mean=%6.1f ms "
                        "(%5.2f%%)  load=%5.1f ms (+%4.2f MiB)  render_d=%+4.2f MiB  "
                        "slept=%s (%.2fs)  silent=%.3f ms/s\n",
                        variant.label.c_str(), t.durationSec, t.minMs,
                        100.0 * t.minMs / (t.durationSec * 1000.0), t.meanMs,
                        100.0 * t.meanMs / (t.durationSec * 1000.0), t.loadMs, t.loadDeltaMiB,
                        t.renderDeltaMiB, t.slept ? "yes" : "no", t.settleSec, t.silentMsPerSec);
        }
    }

    std::printf("\nOfflineRenderer on rig-chain.gp (48.0 kHz, default threads=0, 2 s tail, "
                "3 timed runs):\n");
    for (const Variant& variant : multiVariants) {
        std::size_t amps = 0;
        std::size_t ampTracks = 0;
        const core::Song song = withCapturesInRigs(multiBase, ir, variant.asset, amps, ampTracks);
        const audio::Sequence seq(song);
        const OfflineTiming t = measureOfflineSong(song, seq, captures, 48000.0, 0, 3);
        std::printf("  %-12s  dur=%5.2fs  min=%6.1f ms (%.1fx realtime)  mean=%6.1f ms (%.1fx)\n",
                    variant.label.c_str(), t.durationSec, t.minMs,
                    (t.durationSec * 1000.0) / t.minMs, t.meanMs,
                    (t.durationSec * 1000.0) / t.meanMs);
    }

    std::printf("\nCapture rig silence-sleep isolation (1 s guitar then silence, 128-frame "
                "blocks):\n");
    for (const double rate : {48000.0, 44100.0}) {
        measureRigSilenceSleep("A2-Lite", a2LiteText, captures, rate);
        measureRigSilenceSleep("A2-Full", a2FullText, captures, rate);
        measureRigSilenceSleep("A1 Standard", a1StdText, captures, rate);
    }
    std::fflush(stdout);
}
