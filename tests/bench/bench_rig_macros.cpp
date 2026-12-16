// SPDX-License-Identifier: AGPL-3.0-or-later
// What macros and snapshot changes cost (ADR-0434): a song whose guitars
// change snapshot every four measures within one rig, with a macro moved by a
// lane, against the same song with the rig standing still, prepared (the
// time to sequence and load it, and the memory it holds once loaded) and per
// second of playback. The figures are recorded in docs/performance.md
// (python scripts/ghostnote.py bench -- "[rigmacros]").
#include <ghostnote/audio/effect_chain.hpp>
#include <ghostnote/audio/meters.hpp>
#include <ghostnote/audio/player.hpp>
#include <ghostnote/audio/rig.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>

#include "bench_songs.hpp"
#include "effect_processor.hpp"
#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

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

namespace {

namespace audio = ghostnote::audio;
namespace core = ghostnote::core;
using core::Effect;
using core::EffectKind;

constexpr double kRate = 48000.0;

// The process's private memory in MB, or a negative number where it is not
// read.
double privateMegabytes() {
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS_EX counters{};
    if (K32GetProcessMemoryInfo(GetCurrentProcess(),
                                reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters),
                                sizeof(counters)) != 0) {
        return static_cast<double>(counters.PrivateUsage) / 1e6;
    }
#endif
    return -1.0;
}

// A rig of an overdrive, an amp, a reverb and a utility. `moving`: a macro
// drives the overdrive's drive and the utility's gain, a snapshot holds the
// reverb's mix and switches the amp off, and the macro has a lane of a change
// every two measures.
core::Rig rigOf(bool moving, std::size_t measures) {
    core::Rig rig{.id = 1, .name = "Rig"};
    for (Effect& effect :
         std::vector<Effect>{Effect::of(EffectKind::Overdrive), Effect::of(EffectKind::Amp),
                             Effect::of(EffectKind::Reverb), Effect::of(EffectKind::Utility)}) {
        rig.blocks.push_back(core::RigBlock{.id = rig.nextBlock++, .effect = std::move(effect)});
    }
    if (!moving) {
        return rig;
    }
    rig.macros = {
        {.slot = 0,
         .name = "Push",
         .value = 0.2,
         .targets = {
             {.block = 1, .parameter = core::DrivePedalParameter::kDrive, .from = 6.0, .to = 30.0},
             {.block = 4, .parameter = core::UtilityParameter::kGain, .from = 0.0, .to = -6.0}}}};
    for (std::size_t m = 2; m < measures; m += 2) {
        rig.macros[0].changes.push_back({.measure = m,
                                         .offset = {},
                                         .parameter = 0,
                                         .value = static_cast<double>((m / 2) % 5) / 4.0,
                                         .gradual = (m / 2) % 2 == 0});
    }
    rig.snapshots = {
        {.slot = 0,
         .name = "Roomy",
         .values = {{.block = 3, .parameter = core::ReverbParameter::kMix, .value = 50.0}},
         .switches = {{.block = 2, .bypassed = true}}},
        {.slot = 1, .name = "Tight", .macros = {{.macro = 0, .value = 0.9}}}};
    return rig;
}

// Eight guitars of 200 measures. `moving`: each changes snapshot every four
// measures within its one rig, each track a sixteenth later than the one before.
core::Song guitars(bool moving) {
    core::Song song = ghostnote::bench::largeSong(8, 200);
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        song.setRigs(t, {rigOf(moving, song.measureCount())});
        if (moving) {
            std::vector<core::RigChange> changes;
            for (std::size_t m = 4; m < song.measureCount(); m += 4) {
                changes.push_back({.measure = m,
                                   .offset = core::Fraction(static_cast<std::int64_t>(t), 16),
                                   .rig = 1,
                                   .snapshot = static_cast<std::uint8_t>((m / 4) % 2)});
            }
            song.setRigChanges(t, std::move(changes));
        }
    }
    return song;
}

std::unique_ptr<audio::Player> loaded(const core::Song& song, const audio::Sequence& sequence) {
    auto player = std::make_unique<audio::Player>(kRate);
    player->load(song, sequence);
    return player;
}

// One second of `player` in 512-frame blocks.
float second(audio::Player& player, std::vector<float>& left, std::vector<float>& right) {
    for (int b = 0; b < 94; ++b) {
        player.render(left, right);
    }
    return left[0];
}

} // namespace

TEST_CASE("rig macro benchmarks", "[benchmark][audio][rigmacros]") {
    const core::Song plain = guitars(false);
    const core::Song moving = guitars(true);
    const audio::Sequence plainSequence(plain);
    const audio::Sequence movingSequence(moving);

    {
        const double before = privateMegabytes();
        const auto one = loaded(plain, plainSequence);
        const double between = privateMegabytes();
        const auto two = loaded(moving, movingSequence);
        std::printf("rig macros: a standing rig each loaded, %.1f MB; macros and snapshots "
                    "loaded, %.1f MB\n",
                    between - before, privateMegabytes() - between);
    }

    BENCHMARK("sequence 8 guitars of 200 measures, a standing rig each") {
        return audio::Sequence(plain).eventCount();
    };
    BENCHMARK("sequence them with a macro moved by a lane and a snapshot change every 4 measures") {
        return audio::Sequence(moving).eventCount();
    };
    BENCHMARK("load them, a standing rig each prepared") {
        return loaded(plain, plainSequence)->sampleRate();
    };
    BENCHMARK("load them with macros and snapshot changes") {
        return loaded(moving, movingSequence)->sampleRate();
    };

    // A second of each, playing its first minute again and again: the moving
    // one crosses a snapshot change every 8 s on each track (4 measures at
    // 120 a minute).
    std::vector<float> left(512);
    std::vector<float> right(512);
    const auto plainPlayer = loaded(plain, plainSequence);
    plainPlayer->setLoop(0.0, 60.0);
    plainPlayer->play();
    const auto movingPlayer = loaded(moving, movingSequence);
    movingPlayer->setLoop(0.0, 60.0);
    movingPlayer->play();
    BENCHMARK("1 s of 8 guitars through a standing rig each (512-frame blocks)") {
        return second(*plainPlayer, left, right);
    };
    // Points in the rig of the first guitar (ADR-0448), with nobody reading:
    // the audio thread's side alone, its rings filled once and then only
    // counting what they drop; then read as a view would.
    const auto metered = [&](const std::vector<audio::MeterPoint>& points,
                             std::vector<audio::Meter>& meters) {
        auto player = loaded(plain, plainSequence);
        for (const audio::MeterPoint& point : points) {
            std::optional<audio::Meter> meter = player->meter(point);
            REQUIRE(meter.has_value());
            meters.push_back(std::move(*meter));
        }
        player->setLoop(0.0, 60.0);
        player->play();
        return player;
    };
    const auto readSecond = [&](audio::Player& player, std::vector<audio::Meter>& meters) {
        for (int b = 0; b < 94; ++b) {
            player.render(left, right);
            if (b % 10 == 9) {
                for (audio::Meter& meter : meters) {
                    static_cast<void>(meter.read());
                }
            }
        }
        return left[0];
    };
    std::vector<audio::Meter> around;
    const auto aroundPlayer = metered(
        {audio::MeterPoint::beforeBlock(0, 1, 2), audio::MeterPoint::afterBlock(0, 1, 2)}, around);
    BENCHMARK("1 s of them, before and after a block of one rig metered, nobody reading") {
        return second(*aroundPlayer, left, right);
    };
    BENCHMARK("1 s of them, before and after a block of one rig metered, read every 100 ms") {
        return readSecond(*aroundPlayer, around);
    };
    std::vector<audio::Meter> whole;
    const auto wholePlayer =
        metered({audio::MeterPoint::rigInput(0, 1), audio::MeterPoint::rigOutput(0, 1)}, whole);
    BENCHMARK("1 s of them, the input and output of one rig metered with what its blocks take "
              "off, nobody reading") {
        return second(*wholePlayer, left, right);
    };
    BENCHMARK("1 s of 8 guitars with macros and a snapshot change every 4 measures") {
        return second(*movingPlayer, left, right);
    };

    // A hand on the macro of the first guitar, over its lane (ADR-0441): held
    // where it is, and dragged, a step each of the 94 blocks.
    const audio::RigKnob push = audio::RigKnob::ofMacro(0, 1, 0);
    CHECK(movingPlayer->previewRig(moving, push, 0.5));
    BENCHMARK("1 s of them, the macro of one held by a hand") {
        return second(*movingPlayer, left, right);
    };
    BENCHMARK("1 s of them, the macro of one dragged, a step a block") {
        for (int b = 0; b < 94; ++b) {
            static_cast<void>(movingPlayer->previewRig(moving, push, b / 94.0));
            movingPlayer->render(left, right);
        }
        return left[0];
    };
    BENCHMARK("Player::previewRig(), a macro of two parameters") {
        static double at = 0.0;
        at = at >= 1.0 ? 0.0 : at + 0.01;
        return movingPlayer->previewRig(moving, push, at);
    };
    movingPlayer->endRigPreviews();
    SUCCEED();
}

// The engine alone, a block of 512 frames of a guitar-like level at a time,
// and what is added to it: the look for samples above full scale that every
// block and the input get, and the points of a meter (ADR-0448).
TEST_CASE("rig point benchmarks", "[benchmark][audio][rigpoints]") {
    std::vector<float> source(512);
    for (std::size_t i = 0; i < source.size(); ++i) {
        source[i] = static_cast<float>(0.2 * std::sin(0.03 * static_cast<double>(i)) *
                                       std::cos(0.0071 * static_cast<double>(i)));
    }
    std::vector<float> left(512);
    std::vector<float> right(512);
    std::vector<float> tapLeft(512);
    std::vector<float> tapRight(512);
    audio::Rig rig(rigOf(false, 0), kRate, false);
    const auto run = [&]() {
        left = source;
        rig.process(left, right);
        return left[0];
    };
    const auto tapOf = [&](bool after) {
        return audio::EffectTap{.after = after, .left = tapLeft, .right = tapRight};
    };
    BENCHMARK("a rig of four blocks over 512 frames, no point asked") {
        return run();
    };
    BENCHMARK("the same, before and after its amp copied") {
        audio::EffectTap before = tapOf(false);
        audio::EffectTap after = tapOf(true);
        static_cast<void>(rig.tap(before, 2));
        static_cast<void>(rig.tap(after, 2));
        const float first = run();
        rig.untap();
        return first;
    };
    BENCHMARK("the same, its output copied and what each block takes off kept") {
        audio::EffectTap after = tapOf(true);
        static_cast<void>(rig.tap(after, 0));
        const float first = run();
        rig.untap();
        return first;
    };
    BENCHMARK("512 samples looked over for those above full scale, none of them") {
        return audio::detail::overFullScale(source);
    };
    const std::vector<float> loud(512, 1.5f);
    BENCHMARK("512 samples looked over, all of them above") {
        return audio::detail::overFullScale(loud);
    };
}
