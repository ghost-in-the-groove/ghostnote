// SPDX-License-Identifier: AGPL-3.0-or-later
// What a rig that reads the score costs (ADR-0427, task 5): the notes lane the
// sequencer builds for a track whose rig holds a gate, the spans and the rig
// made from it, and a gate keyed by the notes or by a threshold over a second
// of sound.
#include <ghostnote/audio/effect_chain.hpp>
#include <ghostnote/audio/rig.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>

#include "bench_songs.hpp"
#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <span>
#include <utility>
#include <vector>

namespace {

namespace core = ghostnote::core;
using core::Effect;
using core::EffectKind;
using GateP = core::GateParameter;

constexpr double kRate = 48000.0;

// The large song with a rest between its notes, so that each sounds apart: 20
// tracks, 4000 notes each (two notes struck together on every other eighth).
core::Song staccato() {
    core::Song song = ghostnote::bench::largeSong();
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        for (std::size_t m = 0; m < song.measureCount(); ++m) {
            auto& beats = song.track(t).staff(0).measure(m).voices[0].beats;
            for (std::size_t b = 1; b < beats.size(); b += 2) {
                beats[b].notes.clear();
            }
        }
    }
    return song;
}

core::Rig rigOf(std::vector<Effect> effects) {
    core::Rig rig{.id = 1, .name = "Rig"};
    for (Effect& effect : effects) {
        rig.blocks.push_back(core::RigBlock{.id = rig.nextBlock++, .effect = std::move(effect)});
    }
    return rig;
}

Effect keyedGate(double range = -80.0) {
    Effect gate = Effect::of(EffectKind::Gate);
    gate.values[GateP::kRange] = range;
    return gate;
}

Effect levelGate() {
    Effect gate = Effect::of(EffectKind::Gate);
    gate.values[GateP::kMode] = 1.0;
    gate.values[GateP::kThreshold] = -30.0;
    return gate;
}

// 1 s of a sine in blocks of 512, run on the song's frames from `*frame`.
float second(ghostnote::audio::Rig& rig, std::vector<float>& block, std::int64_t& frame) {
    for (int b = 0; b < 94; ++b) {
        for (std::size_t i = 0; i < block.size(); ++i) {
            block[i] = 0.25f * std::sin(static_cast<float>(i) * 0.05f);
        }
        rig.process(block, {}, frame, false);
        frame += static_cast<std::int64_t>(block.size());
    }
    return block[0];
}

} // namespace

TEST_CASE("score lane benchmarks", "[benchmark][audio][rig]") {
    const core::Song plain = staccato();
    core::Song gated = plain;
    for (std::size_t t = 0; t < gated.trackCount(); ++t) {
        gated.setRigs(t, {rigOf({keyedGate()})});
    }
    BENCHMARK("sequence the staccato large song, no rig on any track") {
        return ghostnote::audio::Sequence(plain).eventCount();
    };
    BENCHMARK("sequence it with a gate in a rig on each of its 20 tracks (the notes lane built)") {
        return ghostnote::audio::Sequence(gated).eventCount();
    };

    // One track's lane: its points, its spans in frames, and the rig made
    // from them.
    const ghostnote::audio::Sequence sequence(gated);
    const auto lane = sequence.scoreLane(0, core::LaneSource::Notes);
    REQUIRE(lane.has_value());
    BENCHMARK("make the spans of one track's notes lane (4000 notes)") {
        return ghostnote::audio::detail::noteSpansOf(*lane, kRate)->size();
    };
    const auto spans = ghostnote::audio::detail::noteSpansOf(*lane, kRate);
    BENCHMARK("check a rig's spans against the lane (what carries() does, 4000 notes)") {
        return ghostnote::audio::detail::sameNoteSpans(*spans, *lane, kRate);
    };
    const core::Rig rig = rigOf({keyedGate()});
    BENCHMARK("make a rig of one gate, keyed by the lane of 4000 notes") {
        return ghostnote::audio::Rig(rig, kRate, false, {}, ghostnote::audio::kindWidth, false,
                                     nullptr, {.notes = lane, .early = 0})
            .sections();
    };
    std::printf(
        "score lane: %zu points %.0f KB, %zu spans %.0f KB per track\n", lane->size(),
        static_cast<double>(lane->size() * sizeof(ghostnote::audio::MixPoint)) / 1e3, spans->size(),
        static_cast<double>(spans->size() * sizeof(ghostnote::audio::detail::NoteSpan)) / 1e3);

    // A second of sound through each.
    std::vector<float> block(512);
    std::int64_t frame = 0;
    ghostnote::audio::Rig utility(rigOf({Effect::of(EffectKind::Utility)}), kRate, false);
    ghostnote::audio::Rig keyed(rig, kRate, false, {}, ghostnote::audio::kindWidth, false, nullptr,
                                {.notes = lane, .early = 0});
    ghostnote::audio::Rig open(rigOf({keyedGate(0.0)}), kRate, false, {},
                               ghostnote::audio::kindWidth, false, nullptr,
                               {.notes = lane, .early = 0});
    ghostnote::audio::Rig level(rigOf({levelGate()}), kRate, false);
    BENCHMARK("1 s through a utility on the song's frames (the baseline)") {
        return second(utility, block, frame);
    };
    BENCHMARK("1 s through a gate keyed by the notes (a note every other eighth)") {
        return second(keyed, block, frame);
    };
    BENCHMARK("1 s through a gate keyed by the notes, its range at 0 dB (does nothing)") {
        return second(open, block, frame);
    };
    BENCHMARK("1 s through a gate on a threshold") {
        return second(level, block, frame);
    };
}
