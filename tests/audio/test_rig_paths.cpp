// SPDX-License-Identifier: AGPL-3.0-or-later
// A rig whose paths run side by side (ADR-0410, sections 2 and 4, task 4): a
// split's two outputs and a mix's inputs, each path in a buffer of its own,
// paths put in step where they meet, two sides summed where a mono kind
// takes them; the same samples however the frames are cut, in playback and
// in the render.
#include <ghostnote/audio/effect_chain.hpp>
#include <ghostnote/audio/offline_renderer.hpp>
#include <ghostnote/audio/player.hpp>
#include <ghostnote/audio/rig.hpp>
#include <ghostnote/audio/rig_cost.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <span>
#include <vector>

using ghostnote::audio::EffectChain;
using ghostnote::audio::OfflineRenderer;
using ghostnote::audio::Player;
using ghostnote::audio::RenderOptions;
using ghostnote::audio::Sequence;
using ghostnote::core::Beat;
using ghostnote::core::Duration;
using ghostnote::core::Effect;
using ghostnote::core::EffectKind;
using ghostnote::core::Instrument;
using ghostnote::core::InstrumentKind;
using ghostnote::core::Note;
using ghostnote::core::NoteValue;
using ghostnote::core::Pitch;
using ghostnote::core::RigBlock;
using ghostnote::core::RigCable;
using ghostnote::core::Song;
using ghostnote::core::Staff;
using ghostnote::core::Track;
using AudioRig = ghostnote::audio::Rig;
using CoreRig = ghostnote::core::Rig;
using C = ghostnote::core::CompressorParameter;
using SatP = ghostnote::core::SaturationParameter;
using SplitP = ghostnote::core::SplitParameter;
using MixP = ghostnote::core::MixBlockParameter;

namespace {

constexpr double kRate = 48000.0;

Effect utility() {
    return Effect::of(EffectKind::Utility);
}

// A compressor that never compresses the quiet frames below, looking
// `lookahead` ms ahead: the sound as it came, that much late.
Effect lookingAhead(double lookahead) {
    Effect effect = Effect::of(EffectKind::Compressor);
    effect.values[C::kThreshold] = 0.0;
    effect.values[C::kRatio] = 2.0;
    effect.values[C::kKnee] = 0.0;
    effect.values[C::kAutoMakeup] = 0.0;
    effect.values[C::kLookahead] = lookahead;
    return effect;
}

Effect saturation() {
    Effect effect = Effect::of(EffectKind::Saturation);
    effect.values[SatP::kOversampling] = 1.0; // 4x
    return effect;
}

Effect split(ghostnote::core::SplitMode mode, double crossover = 800.0) {
    Effect effect = Effect::of(EffectKind::Split);
    effect.values[SplitP::kMode] = static_cast<double>(mode);
    effect.values[SplitP::kCrossover] = crossover;
    return effect;
}

RigCable port(ghostnote::core::RigBlockId from, std::uint8_t out, std::uint8_t into) {
    RigCable cable = RigCable::ofBlock(from);
    cable.fromPort = out;
    cable.toPort = into;
    return cable;
}

// A rig of `blocks`, identifiers from 1 in order, each with its cables.
CoreRig rigOf(std::vector<std::pair<Effect, std::vector<RigCable>>> blocks) {
    CoreRig rig{.id = 1, .name = "Rig"};
    for (auto& [effect, from] : blocks) {
        rig.blocks.push_back(
            RigBlock{.id = rig.nextBlock++, .effect = std::move(effect), .from = std::move(from)});
    }
    ghostnote::core::checkRig(rig);
    return rig;
}

// Split by `mode` into a first path through `first` and a second through
// `second`, mixed back at the centre: split (1), first (2), second (3), mix
// (4).
CoreRig twoPaths(const Effect& splitter, const Effect& first, const Effect& second) {
    return rigOf({{splitter, {}},
                  {first, {}},
                  {second, {port(1, 1, 0)}},
                  {Effect::of(EffectKind::Mix), {port(2, 0, 0), port(3, 0, 1)}}});
}

std::vector<float> sine(double frequency, std::size_t n, float level = 0.25f) {
    std::vector<float> out(n);
    for (std::size_t i = 0; i < n; ++i) {
        out[i] = level * static_cast<float>(std::sin(2.0 * std::numbers::pi * frequency *
                                                     static_cast<double>(i) / kRate));
    }
    return out;
}

// Runs `rig` over mono `input` in blocks of `block`: the left and right.
std::pair<std::vector<float>, std::vector<float>> run(AudioRig& rig, std::vector<float> input,
                                                      std::size_t block) {
    std::vector<float> right(input.size(), 0.0f);
    for (std::size_t at = 0; at < input.size(); at += block) {
        const std::size_t n = std::min(block, input.size() - at);
        rig.process(std::span(input).subspan(at, n),
                    rig.stereo() ? std::span(right).subspan(at, n) : std::span<float>());
    }
    return {std::move(input), std::move(right)};
}

double rms(std::span<const float> frames) {
    double sum = 0.0;
    for (const float x : frames) {
        sum += static_cast<double>(x) * static_cast<double>(x);
    }
    return std::sqrt(sum / static_cast<double>(frames.size()));
}

Beat beat(NoteValue value, std::vector<int> keys = {}) {
    Beat result{.duration = Duration(value)};
    for (const int key : keys) {
        result.notes.push_back(Note{.pitch = Pitch::fromMidi(key)});
    }
    return result;
}

// An organ over two measures of 4/4, chords and single notes.
Song organ() {
    Song s;
    s.addTrack(
        Track("Organ", Instrument{.kind = InstrumentKind::Keyboard, .midiProgram = 16}, {Staff{}}));
    s.appendMeasures(2);
    for (std::size_t m = 0; m < 2; ++m) {
        s.track(0).staff(0).measure(m).voices[0].beats = {
            beat(NoteValue::Quarter), beat(NoteValue::Quarter, {48, 55, 64}),
            beat(NoteValue::Quarter, {67}), beat(NoteValue::Quarter, {72})};
    }
    return s;
}

std::vector<float> played(Player& player, std::size_t count, std::size_t block) {
    std::vector<float> left(block);
    std::vector<float> right(block);
    std::vector<float> out;
    out.reserve(2 * count);
    for (std::size_t done = 0; done < count;) {
        const std::size_t n = std::min(block, count - done);
        player.render(std::span<float>(left).first(n), std::span<float>(right).first(n));
        for (std::size_t i = 0; i < n; ++i) {
            out.push_back(left[i]);
            out.push_back(right[i]);
        }
        done += n;
    }
    return out;
}

} // namespace

TEST_CASE("Rig paths: a split by frequency mixed back is flat and in step", "[audio][rig]") {
    // The lows through a compressor 5 ms late, the highs straight: the
    // highs are put back 240 frames to meet them, and the two add up to the
    // input's level at every frequency, the crossover's allpass aside.
    AudioRig rig(
        twoPaths(split(ghostnote::core::SplitMode::Frequency), lookingAhead(5.0), utility()), kRate,
        false);
    CHECK(rig.stereo());
    CHECK(rig.buffers() == 1);
    CHECK(rig.delayLines() == 1);
    CHECK(rig.latency() == 240);
    for (const double frequency : {60.0, 400.0, 800.0, 1600.0, 6000.0}) {
        INFO(frequency << " Hz");
        const std::vector<float> in = sine(frequency, 24000);
        AudioRig fresh(
            twoPaths(split(ghostnote::core::SplitMode::Frequency), lookingAhead(5.0), utility()),
            kRate, false);
        const auto [left, right] = run(fresh, in, 512);
        std::vector<float> sum(left.size());
        for (std::size_t i = 0; i < sum.size(); ++i) {
            sum[i] = left[i] + right[i]; // the centre's two halves
        }
        const double ratio = rms(std::span(sum).subspan(12000)) / rms(std::span(in).subspan(12000));
        CHECK(std::abs(20.0 * std::log10(ratio)) < 0.05);
    }
}

TEST_CASE("Rig paths: a dry path beside a saturation meets it in step", "[audio][rig]") {
    // An impulse through both, less the same rig with the dry path muted:
    // what is left is the dry copy alone, half on each side, coming out
    // exactly where the saturation's does, not before it, so the two do not
    // comb.
    const CoreRig both = twoPaths(split(ghostnote::core::SplitMode::Both), saturation(), utility());
    CoreRig muted = both;
    muted.blocks[3].effect.values[MixP::level(1)] = -60.0;
    const std::int64_t late = EffectChain::latencyOf(std::vector<Effect>{saturation()}, kRate);
    REQUIRE(late > 0);
    AudioRig rig(both, kRate, false);
    AudioRig without(muted, kRate, false);
    CHECK(rig.delayLines() == 1);
    CHECK(rig.latency() == late);
    std::vector<float> impulse(4096, 0.0f);
    impulse[1000] = 0.05f;
    const auto [left, right] = run(rig, impulse, 256);
    const auto [leftWithout, rightWithout] = run(without, impulse, 256);
    const auto at = static_cast<std::size_t>(1000 + late);
    const float dry = 0.5f * 0.05f * (1.0f - 0.001f);
    for (std::size_t i = 0; i < left.size(); ++i) {
        INFO("frame " << i);
        REQUIRE(std::abs(left[i] - leftWithout[i] - (i == at ? dry : 0.0f)) < 1e-5f);
        REQUIRE(std::abs(right[i] - rightWithout[i] - (i == at ? dry : 0.0f)) < 1e-5f);
    }
}

TEST_CASE("Rig paths: the same samples however the frames are cut", "[audio][rig]") {
    // Four paths from the input (the most), one late, one split by its
    // balance, mixed, then a mono drive and a reverb.
    using Mode = ghostnote::core::SplitMode;
    Effect balance = split(Mode::Balance);
    balance.values[SplitP::kBalance] = 40.0;
    Effect mix = Effect::of(EffectKind::Mix);
    mix.values[MixP::pan(0)] = -60.0;
    mix.values[MixP::pan(1)] = 30.0;
    mix.values[MixP::level(2)] = -6.0;
    mix.values[MixP::pan(3)] = 100.0;
    const CoreRig rig = rigOf({{balance, {}},
                               {lookingAhead(2.0), {RigCable::ofInput()}},
                               {saturation(), {RigCable::ofInput()}},
                               {utility(), {port(1, 1, 0)}},
                               {mix, {port(1, 0, 0), port(2, 0, 1), port(3, 0, 2), port(4, 0, 3)}},
                               {Effect::of(EffectKind::Overdrive), {}},
                               {Effect::of(EffectKind::Reverb), {}}});
    CHECK(ghostnote::core::rigPaths(rig) == 4);
    std::vector<float> input = sine(220.0, 20000);
    for (std::size_t i = 0; i < input.size(); ++i) {
        input[i] *= (i / 3000) % 2 == 0 ? 1.0f : 0.0f; // with silences
    }
    AudioRig whole(rig, kRate, false);
    CHECK(whole.stereo());
    const auto expected = run(whole, input, input.size());
    CHECK(rms(expected.first) > 0.01);
    for (const std::size_t block :
         {std::size_t{1}, std::size_t{37}, std::size_t{256}, std::size_t{300}, std::size_t{4096}}) {
        INFO("blocks of " << block);
        AudioRig cut(rig, kRate, false);
        CHECK(run(cut, input, block) == expected);
    }
}

TEST_CASE("Rig paths: buffers given out in one pass", "[audio][rig]") {
    // A rig in a row needs none and copies nothing.
    const CoreRig row = rigOf({{utility(), {}}, {lookingAhead(1.0), {}}, {utility(), {}}});
    const AudioRig inRow(row, kRate, false);
    CHECK(inRow.buffers() == 0);
    CHECK(inRow.delayLines() == 0);
    CHECK(inRow.sections() == 1);
    CHECK(inRow.blockLatencies().empty());
    // Four paths from the input mixed: one buffer for each but the last,
    // which runs in the track's frames.
    std::vector<std::pair<Effect, std::vector<RigCable>>> four;
    for (int p = 0; p < 4; ++p) {
        four.push_back({utility(), {RigCable::ofInput()}});
    }
    four.push_back({Effect::of(EffectKind::Mix),
                    {port(1, 0, 0), port(2, 0, 1), port(3, 0, 2), port(4, 0, 3)}});
    AudioRig paths(rigOf(four), kRate, false);
    CHECK(paths.buffers() == 3);
    CHECK(paths.delayLines() == 0);
    // Each input at the centre: the four add up to four times the input.
    const std::vector<float> in = sine(440.0, 2048, 0.1f);
    const auto [left, right] = run(paths, in, 512);
    for (std::size_t i = 0; i < in.size(); ++i) {
        REQUIRE(std::abs(left[i] + right[i] - (4.0f * in[i])) < 1e-5f);
    }
}

TEST_CASE("Rig paths: two sides summed into a mono kind, over a mono sound", "[audio][rig]") {
    // A reverb makes two sides, a fuzz runs in mono: the track stays mono,
    // the rig keeping a right side of its own between them.
    const CoreRig rig =
        rigOf({{Effect::of(EffectKind::Reverb), {}}, {Effect::of(EffectKind::Fuzz), {}}});
    const std::vector<ghostnote::audio::BlockWidth> widths =
        ghostnote::audio::rigWidths(rig, false);
    CHECK(widths[0].widened);
    CHECK(widths[0].twoSidesOut);
    CHECK(widths[1].summed);
    CHECK_FALSE(widths[1].twoSidesOut);
    AudioRig engine(rig, kRate, false);
    CHECK_FALSE(engine.stereo());
    const auto [left, right] = run(engine, sine(330.0, 4800), 480);
    CHECK(rms(left) > 0.01);
}

TEST_CASE("Rig paths: playback plays what the render does", "[audio][rig][player]") {
    Song s = organ();
    s.setRigs(0, {twoPaths(split(ghostnote::core::SplitMode::Frequency, 500.0), saturation(),
                           lookingAhead(3.0))});
    const Sequence sequence(s);
    OfflineRenderer renderer(s, sequence, RenderOptions{.sampleRate = kRate, .tail = 0.5});
    const std::vector<float> file = renderer.renderRest();
    REQUIRE(std::ranges::any_of(file, [](float x) { return x != 0.0f; }));
    const std::size_t block = GENERATE(std::size_t{128}, std::size_t{441}, std::size_t{1024});
    INFO("blocks of " << block);
    Player player(kRate, 1024);
    player.load(s, sequence);
    player.play();
    CHECK(played(player, file.size() / 2, block) == file);
}

TEST_CASE("Rig paths: a value that moves a path's latency needs a load", "[audio][rig][player]") {
    // The two paths are in step by their latencies when loaded: a lookahead
    // on the shorter path, even one that leaves the longest as it is, reloads.
    Song s = organ();
    s.setRigs(0, {twoPaths(split(ghostnote::core::SplitMode::Both), lookingAhead(5.0),
                           lookingAhead(1.0))});
    Player player(kRate, 512);
    player.load(s, Sequence(s));
    Song threshold = s;
    std::vector<CoreRig> rigs = threshold.track(0).rigs();
    rigs[0].blocks[3].effect.values[MixP::pan(0)] = -50.0;
    rigs[0].blocks[1].effect.values[C::kThreshold] = -3.0;
    threshold.setRigs(0, rigs);
    CHECK(player.updateEffects(threshold));
    Song shorter = s;
    rigs = shorter.track(0).rigs();
    rigs[0].blocks[2].effect.values[C::kLookahead] = 2.0;
    shorter.setRigs(0, rigs);
    CHECK_FALSE(player.updateEffects(shorter));
    // A cable moved is a change of structure.
    Song moved = s;
    rigs = moved.track(0).rigs();
    rigs[0].blocks[3].from = {port(2, 0, 1), port(3, 0, 0)};
    moved.setRigs(0, rigs);
    CHECK_FALSE(player.updateEffects(moved));
}

TEST_CASE("Rig paths: a bypassed pedal costs nothing in series and on parallel paths",
          "[audio][rig][costs]") {
    // Series: active reverb beside bypassed overdrive and bypassed delay.
    Effect bypassedDrive = Effect::of(EffectKind::Overdrive);
    bypassedDrive.values[ghostnote::core::DrivePedalParameter::kDrive] = 18.0;
    bypassedDrive.bypassed = true;
    Effect bypassedDelay = Effect::of(EffectKind::Delay);
    bypassedDelay.bypassed = true;
    const CoreRig series =
        rigOf({{bypassedDrive, {}}, {Effect::of(EffectKind::Reverb), {}}, {bypassedDelay, {}}});
    AudioRig seriesEngine(series, kRate, false);
    seriesEngine.measure(true);
    const std::vector<float> in = sine(220.0, 48000, 0.25f);
    static_cast<void>(run(seriesEngine, in, 128));
    const ghostnote::audio::MeasuredRig seriesCosts = seriesEngine.takeCosts();
    REQUIRE(seriesCosts.blocks.size() == 3);
    CHECK(seriesCosts.frames >= 45000);
    CHECK(seriesCosts.blocks[0].seconds == 0.0);
    CHECK(seriesCosts.blocks[0].share == 0.0);
    CHECK(seriesCosts.blocks[1].seconds > 0.0);
    CHECK(seriesCosts.blocks[2].seconds == 0.0);
    CHECK(seriesCosts.blocks[2].share == 0.0);

    // All bypassed in series: dry signal passes through unchanged and costs nothing.
    CoreRig allBypassed = series;
    allBypassed.blocks[1].effect.bypassed = true;
    AudioRig dryEngine(allBypassed, kRate, false);
    dryEngine.measure(true);
    const auto [dryLeft, dryRight] = run(dryEngine, in, 128);
    CHECK(dryLeft == dryRight);
    for (std::size_t i = 0; i < in.size(); ++i) {
        REQUIRE(std::abs((dryLeft[i] + dryRight[i]) - in[i]) < 1e-6f);
    }
    for (const auto& block : dryEngine.takeCosts().blocks) {
        CHECK(block.seconds == 0.0);
        CHECK(block.share == 0.0);
    }

    // Parallel paths: active reverb on path 1, bypassed overdrive and delay on path 2.
    const CoreRig parallel = rigOf({{split(ghostnote::core::SplitMode::Both), {}},
                                    {Effect::of(EffectKind::Reverb), {}},
                                    {bypassedDrive, {port(1, 1, 0)}},
                                    {bypassedDelay, {}},
                                    {Effect::of(EffectKind::Mix), {port(2, 0, 0), port(4, 0, 1)}}});
    AudioRig parallelEngine(parallel, kRate, false);
    parallelEngine.measure(true);
    const auto [parLeft, parRight] = run(parallelEngine, in, 128);
    const ghostnote::audio::MeasuredRig parCosts = parallelEngine.takeCosts();
    REQUIRE(parCosts.blocks.size() == 5);
    CHECK(parCosts.blocks[1].seconds > 0.0);
    CHECK(parCosts.blocks[2].seconds == 0.0);
    CHECK(parCosts.blocks[2].share == 0.0);
    CHECK(parCosts.blocks[3].seconds == 0.0);
    CHECK(parCosts.blocks[3].share == 0.0);

    // Bypassing path 2's blocks matches a straight-through wire on path 2.
    const CoreRig wire = twoPaths(split(ghostnote::core::SplitMode::Both),
                                  Effect::of(EffectKind::Reverb), utility());
    AudioRig wireEngine(wire, kRate, false);
    CHECK(run(wireEngine, in, 128) == std::pair{parLeft, parRight});

    // Bypassed Split (Frequency mode) and Mix (attenuated and panned): zero cost,
    // flat unity pass-through, and no Mix clip count.
    Effect offSplit = split(ghostnote::core::SplitMode::Frequency, 800.0);
    offSplit.bypassed = true;
    Effect offMix = Effect::of(EffectKind::Mix);
    offMix.values[MixP::level(0)] = -24.0;
    offMix.values[MixP::pan(0)] = -100.0;
    offMix.values[MixP::level(1)] = -18.0;
    offMix.values[MixP::pan(1)] = 100.0;
    offMix.bypassed = true;
    const CoreRig bypassedRouters = rigOf({{offSplit, {}},
                                           {utility(), {}},
                                           {utility(), {port(1, 1, 0)}},
                                           {offMix, {port(2, 0, 0), port(3, 0, 1)}}});
    AudioRig routerEngine(bypassedRouters, kRate, false);
    routerEngine.measure(true);
    const std::vector<float> hot = sine(440.0, 48000, 0.7f);
    const auto [mixLeft, mixRight] = run(routerEngine, hot, 128);
    const ghostnote::audio::MeasuredRig routerCosts = routerEngine.takeCosts();
    REQUIRE(routerCosts.blocks.size() == 4);
    CHECK(routerCosts.blocks[0].seconds == 0.0);
    CHECK(routerCosts.blocks[0].share == 0.0);
    CHECK(routerCosts.blocks[3].seconds == 0.0);
    CHECK(routerCosts.blocks[3].share == 0.0);
    CHECK(routerEngine.clips(0, 1).blocks[3].over == 0);
    for (std::size_t i = 0; i < hot.size(); ++i) {
        INFO("frame " << i);
        REQUIRE(std::abs(mixLeft[i] - hot[i]) < 1e-5f);
        REQUIRE(std::abs(mixRight[i] - hot[i]) < 1e-5f);
    }

    // Predicted cost also counts bypassed blocks on parallel paths as zero.
    ghostnote::audio::MemoryCostStore store;
    store.put("reverb@48000/128", 0.02);
    const ghostnote::audio::RigCost activePred =
        ghostnote::audio::predictedCost(parallel, kRate, store);
    CHECK(activePred.share == Catch::Approx(0.02));
    CHECK(activePred.unmeasured == 0);
    CoreRig allOffParallel = parallel;
    allOffParallel.blocks[1].effect.bypassed = true;
    const ghostnote::audio::RigCost bypassedPred =
        ghostnote::audio::predictedCost(allOffParallel, kRate, store);
    CHECK(bypassedPred.share == 0.0);
    CHECK(bypassedPred.unmeasured == 0);
}
