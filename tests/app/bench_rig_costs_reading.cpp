// SPDX-License-Identifier: AGPL-3.0-or-later
// What reading a rig's cost, clips and level costs the interface thread while
// the song plays and the Rig tab is shown (ADR-0441, sections 8 and 9): the
// three calls one reading of the tab makes of the player, for a rig of 8
// blocks and the largest of 24, four times a second. Hidden from CTest, run by
// `python scripts/ghostnote.py bench -- "[rigcosts]"`; the figures are
// recorded in docs/performance.md.
#include <ghostnote/audio/player.hpp>
#include <ghostnote/audio/rig.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>

#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace {

namespace audio = ghostnote::audio;
namespace core = ghostnote::core;

core::Song songWith(std::size_t blocks) {
    core::Song song;
    song.appendMeasures(2);
    song.addTrack(core::Track(
        "Guitar", core::Instrument{.kind = core::InstrumentKind::Fretted, .midiProgram = 25},
        {core::Staff{}}));
    core::Beat beat{.duration = core::Duration(core::NoteValue::Whole)};
    beat.notes.push_back(core::Note{.pitch = core::Pitch::fromMidi(52)});
    song.track(0).staff(0).measure(0).voices[0].beats = {beat};
    core::Rig rig{.id = 1, .name = "Bench"};
    for (std::size_t b = 0; b < blocks; ++b) {
        rig.blocks.push_back(core::RigBlock{.id = static_cast<core::RigBlockId>(b + 1),
                                            .effect = core::Effect::of(core::EffectKind::Utility)});
    }
    rig.nextBlock = static_cast<core::RigBlockId>(blocks + 1);
    song.setRigs(0, {rig});
    return song;
}

void measure(std::size_t blocks) {
    const core::Song song = songWith(blocks);
    audio::Player player(48000.0, 512);
    player.load(song, audio::Sequence(song));
    player.measureRig(0, 1, true);
    player.play();
    std::vector<float> left(512);
    std::vector<float> right(512);
    for (int b = 0; b < 20; ++b) {
        player.render(left, right);
    }
    const std::string costs = "player rig costs read, " + std::to_string(blocks) + " blocks";
    const std::string clips = "player rig clips read, " + std::to_string(blocks) + " blocks";
    const std::string levels = "player rig levels read, " + std::to_string(blocks) + " blocks";
    // One reading of the tab: what ran since the last one (two blocks, so a
    // reading has timings to take), timed by hand so that the blocks rendered
    // between readings are not in the figure.
    std::vector<double> took;
    for (int run = 0; run < 2000; ++run) {
        for (int b = 0; b < 2; ++b) {
            player.render(left, right);
        }
        const auto start = std::chrono::steady_clock::now();
        const std::uint64_t frames = player.rigCosts(0, 1).frames;
        const auto end = std::chrono::steady_clock::now();
        REQUIRE(frames > 0);
        took.push_back(std::chrono::duration<double, std::micro>(end - start).count());
    }
    std::ranges::sort(took);
    std::printf("%s: median %.2f us, 99th %.2f us\n", costs.c_str(), took[took.size() / 2],
                took[took.size() * 99 / 100]);
    BENCHMARK(clips.c_str()) {
        return player.rigClips().size();
    };
    BENCHMARK(levels.c_str()) {
        return player.rigLevels().size();
    };
}

} // namespace

TEST_CASE("Rig costs benchmarks", "[!benchmark][app][rigcosts][.]") {
    measure(8);
    measure(24);
}
