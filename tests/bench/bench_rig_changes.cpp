// SPDX-License-Identifier: AGPL-3.0-or-later
// What rig changes cost (ADR-0432): a song whose guitars change between three
// of their four rigs against the same song playing its first rig throughout,
// prepared (the time to load it, and the memory it holds once loaded) and per
// second of playback. The figures are recorded in docs/performance.md
// (python scripts/ghostnote.py bench -- "[rigchanges]").
#include <ghostnote/audio/player.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>

#include "bench_songs.hpp"
#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdio>
#include <format>
#include <memory>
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

core::Rig rigOf(core::RigId id, std::vector<Effect> effects) {
    core::Rig rig{.id = id, .name = std::format("Rig {}", id)};
    for (Effect& effect : effects) {
        rig.blocks.push_back(core::RigBlock{.id = rig.nextBlock++, .effect = std::move(effect)});
    }
    return rig;
}

// Eight guitars of 200 measures, each with four rigs: a clean amp, a drive
// into the amp, the amp into a reverb, and a fourth with a delay that no
// change names. `changing`: every eight measures the next of the first three.
core::Song guitars(bool changing) {
    core::Song song = ghostnote::bench::largeSong(8, 200);
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        song.setRigs(t, {rigOf(1, {Effect::of(EffectKind::Amp)}),
                         rigOf(2, {Effect::of(EffectKind::Overdrive), Effect::of(EffectKind::Amp)}),
                         rigOf(3, {Effect::of(EffectKind::Amp), Effect::of(EffectKind::Reverb)}),
                         rigOf(4, {Effect::of(EffectKind::Delay)})});
        if (changing) {
            std::vector<core::RigChange> changes;
            for (std::size_t m = 8; m < song.measureCount(); m += 8) {
                changes.push_back({.measure = m,
                                   .offset = core::Fraction(t % 4, 8),
                                   .rig = static_cast<core::RigId>(1 + (m / 8) % 3)});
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

TEST_CASE("rig change benchmarks", "[benchmark][audio][rigchanges]") {
    const core::Song plain = guitars(false);
    const core::Song changing = guitars(true);
    const audio::Sequence plainSequence(plain);
    const audio::Sequence changingSequence(changing);

    BENCHMARK("sequence 8 guitars of 200 measures, one rig each") {
        return audio::Sequence(plain).eventCount();
    };
    BENCHMARK("sequence them changing rig every 8 measures (24 changes a track)") {
        return audio::Sequence(changing).eventCount();
    };
    BENCHMARK("load them, one rig each prepared") {
        return loaded(plain, plainSequence)->sampleRate();
    };
    BENCHMARK("load them changing rig, three of four rigs prepared") {
        return loaded(changing, changingSequence)->sampleRate();
    };

    // What a loaded player holds, each on its own.
    {
        const double before = privateMegabytes();
        const auto player = loaded(plain, plainSequence);
        std::printf("rig changes: one rig each loaded, %.1f MB\n", privateMegabytes() - before);
    }
    {
        const double before = privateMegabytes();
        const auto player = loaded(changing, changingSequence);
        std::printf("rig changes: three rigs each loaded, %.1f MB\n",
                    privateMegabytes() - before);
    }

    // A second of each, playing its first minute again and again: the
    // changing one crosses a change every 16 s on each track (8 measures at
    // 120 a minute).
    std::vector<float> left(512);
    std::vector<float> right(512);
    const auto plainPlayer = loaded(plain, plainSequence);
    plainPlayer->setLoop(0.0, 60.0);
    plainPlayer->play();
    const auto changingPlayer = loaded(changing, changingSequence);
    changingPlayer->setLoop(0.0, 60.0);
    changingPlayer->play();
    BENCHMARK("1 s of 8 guitars through one rig each (512-frame blocks)") {
        return second(*plainPlayer, left, right);
    };
    BENCHMARK("1 s of 8 guitars changing rig every 8 measures") {
        return second(*changingPlayer, left, right);
    };
    SUCCEED();
}
