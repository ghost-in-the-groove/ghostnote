// SPDX-License-Identifier: AGPL-3.0-or-later
// What rig changes cost (ADR-0432): a song whose guitars change between three
// of their four rigs, alike but for their level, against the same song
// playing its first rig throughout,
// prepared (the time to load it, and the memory it holds once loaded) and per
// second of playback. The figures are recorded in docs/performance.md
// (python scripts/ghostnote.py bench -- "[rigchanges]").
#include <ghostnote/audio/player.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/song_with_rig.hpp>

#include "bench_songs.hpp"
#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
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

// A rig of an overdrive, an amp and a reverb, its level `db`: the three a
// guitar changes between cost the same, so what the changes cost shows apart
// from what a dearer rig would.
core::Rig rigOf(core::RigId id, double db) {
    core::Rig rig{.id = id, .name = std::format("Rig {}", id)};
    Effect utility = Effect::of(EffectKind::Utility);
    utility.values[core::UtilityParameter::kGain] = db;
    for (Effect& effect :
         std::vector<Effect>{Effect::of(EffectKind::Overdrive), Effect::of(EffectKind::Amp),
                             Effect::of(EffectKind::Reverb), utility}) {
        rig.blocks.push_back(core::RigBlock{.id = rig.nextBlock++, .effect = std::move(effect)});
    }
    return rig;
}

// Eight guitars of 200 measures, each with four rigs alike but for their
// level, the fourth named by no change. `changing`: every eight measures the
// next of the first three, each track a sixteenth later than the one before.
core::Song guitars(bool changing) {
    core::Song song = ghostnote::bench::largeSong(8, 200);
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        song.setRigs(t, {rigOf(1, 0.0), rigOf(2, -1.0), rigOf(3, -2.0), rigOf(4, -3.0)});
        if (changing) {
            std::vector<core::RigChange> changes;
            for (std::size_t m = 8; m < song.measureCount(); m += 8) {
                changes.push_back({.measure = m,
                                   .offset = core::Fraction(static_cast<std::int64_t>(t), 16),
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

    // What a loaded player holds, read before anything is timed so that the
    // heap has no freed memory to reuse, both kept while the second loads.
    {
        const double before = privateMegabytes();
        const auto one = loaded(plain, plainSequence);
        const double between = privateMegabytes();
        const auto three = loaded(changing, changingSequence);
        std::printf("rig changes: one rig each loaded, %.1f MB; three rigs each loaded, %.1f MB\n",
                    between - before, privateMegabytes() - between);
    }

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

// A rig heard before it is chosen (ADR-0441, section 4): what an audition adds
// to the interface thread (the song with the rig on a track) and to the worker
// that prepares it (its sequence, its load), against the figures above for the
// same eight guitars; with no audition none of it is made.
TEST_CASE("rig audition benchmarks", "[benchmark][audio][rigchanges][audition]") {
    const core::Song song = guitars(false);
    const core::Rig heard = rigOf(5, -4.0);
    const core::Song auditioned = core::songWithRig(song, 3, heard);
    const audio::Sequence sequence(auditioned);

    BENCHMARK("the song with the rig on one of 8 guitars of 200 measures (interface thread)") {
        return core::songWithRig(song, 3, heard).trackCount();
    };
    BENCHMARK("sequence that song (worker)") {
        return audio::Sequence(auditioned).eventCount();
    };
    BENCHMARK("load that song (worker, then published)") {
        return loaded(auditioned, sequence)->sampleRate();
    };
    SUCCEED();
}
