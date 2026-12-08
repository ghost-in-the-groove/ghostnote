// SPDX-License-Identifier: AGPL-3.0-or-later
// An effect's parameters changing during the song (ADR-0342): the sequence's
// lanes of them, every time their measure is played, and a chain taking
// their values on a grid of the song's frames, so that how the frames are
// split, a jump and a held frame leave the same sound wherever it runs.
#include <ghostnote/audio/effect_chain.hpp>
#include <ghostnote/audio/player.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/song.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <numbers>
#include <span>
#include <vector>

using Catch::Matchers::WithinAbs;
using ghostnote::audio::EffectChain;
using ghostnote::audio::EffectLane;
using ghostnote::audio::Player;
using ghostnote::audio::Sequence;
using ghostnote::core::Bus;
using ghostnote::core::ChainPlace;
using ghostnote::core::Effect;
using ghostnote::core::EffectChange;
using ghostnote::core::EffectKind;
using ghostnote::core::Fraction;
using ghostnote::core::Instrument;
using ghostnote::core::InstrumentKind;
using ghostnote::core::Song;
using ghostnote::core::Staff;
using ghostnote::core::Track;
using EqP = ghostnote::core::EqParameter;
using P = ghostnote::core::UtilityParameter;

namespace {

constexpr double kRate = 48000.0;
constexpr std::size_t kGrid = 256;
// The gain in decibels that a float holds as exactly one half.
const double kHalf = 20.0 * std::log10(0.5);

// The seconds at the song's frame `frame`.
double at(std::size_t frame) {
    return static_cast<double>(frame) / kRate;
}

// A utility at 0 dB whose `parameters` change during the song: what the
// chain needs to take lanes of them.
Effect changing(std::vector<std::size_t> parameters) {
    Effect effect = Effect::of(EffectKind::Utility);
    for (const std::size_t parameter : parameters) {
        effect.changes.push_back({.parameter = parameter, .value = effect.values[parameter]});
    }
    return effect;
}

// `frames` of a constant 1 run through `chain` in blocks of `block` from
// the song's frame `from`.
std::vector<float> ones(EffectChain& chain, std::size_t frames, std::size_t block,
                        std::int64_t from = 0) {
    std::vector<float> out(frames, 1.0f);
    for (std::size_t done = 0; done < frames; done += block) {
        const std::size_t n = std::min(block, frames - done);
        chain.process(std::span<float>(out).subspan(done, n), {},
                      from + static_cast<std::int64_t>(done), false);
    }
    return out;
}

} // namespace

TEST_CASE("Effect changes: a lane holds a parameter's changes every time it is played",
          "[audio][effects][changes][sequence]") {
    // |: 0 1 :| 2, 4/4 at quarter = 120: two seconds a measure.
    Song song;
    song.addTrack(
        Track("Organ", Instrument{.kind = InstrumentKind::Keyboard, .midiProgram = 16}, {Staff{}}));
    song.addTrack(
        Track("Bass", Instrument{.kind = InstrumentKind::Fretted, .midiProgram = 33}, {Staff{}}));
    song.appendMeasures(3);
    song.measureHeader(0).repeatStart = true;
    song.measureHeader(1).repeatTimes = 2;
    Effect first = Effect::of(EffectKind::Utility);
    first.changes = {
        {.measure = 0, .parameter = P::kWidth, .value = 50.0},
        {.measure = 1,
         .offset = Fraction(1, 2),
         .parameter = P::kGain,
         .value = -6.0,
         .gradual = true},
        {.measure = 2, .parameter = P::kGain, .value = 0.0},
    };
    Effect second = Effect::of(EffectKind::Utility);
    second.changes = {
        {.measure = 2, .offset = Fraction(1, 4), .parameter = P::kMono, .value = 1.0}};
    song.setEffects(ChainPlace::ofTrack(1), {Effect::of(EffectKind::Utility), first, second});
    song.setEffects(ChainPlace::ofBus(Bus::Master), {second});

    const Sequence sequence(song);
    // By effect, then parameter; a point each time its measure is played.
    const std::vector<EffectLane> lanes{
        {.effect = 1,
         .parameter = P::kGain,
         .points = {{.time = 3.0, .value = -6.0, .gradual = true},
                    {.time = 7.0, .value = -6.0, .gradual = true},
                    {.time = 8.0, .value = 0.0}}},
        {.effect = 1,
         .parameter = P::kWidth,
         .points = {{.time = 0.0, .value = 50.0}, {.time = 4.0, .value = 50.0}}},
        {.effect = 2, .parameter = P::kMono, .points = {{.time = 8.5, .value = 1.0}}},
    };
    const auto lanesOf = [&sequence](ChainPlace place) {
        const std::span<const EffectLane> got = sequence.effectLanes(place);
        return std::vector<EffectLane>(got.begin(), got.end());
    };
    CHECK(lanesOf(ChainPlace::ofTrack(1)) == lanes);
    CHECK(lanesOf(ChainPlace::ofTrack(0)).empty());
    CHECK(lanesOf(ChainPlace::ofTrack(5)).empty());
    CHECK(lanesOf(ChainPlace::ofBus(Bus::Reverb)).empty());
    REQUIRE(lanesOf(ChainPlace::ofBus(Bus::Master)).size() == 1);
    CHECK(lanesOf(ChainPlace::ofBus(Bus::Master))[0].effect == 0);

    // Played at half speed, every point comes twice as late.
    const Sequence slower(song, {.speed = 0.5});
    CHECK_THAT(slower.effectLanes(ChainPlace::ofTrack(1))[0].points[1].time, WithinAbs(14.0, 1e-9));
}

TEST_CASE("Effect changes: a change is heard on the grid, gliding over the block before it",
          "[audio][effects][changes]") {
    const std::vector<Effect> effects{changing({P::kGain})};
    // At once at frame 1000: the grid block [768, 1024) glides to it.
    {
        const std::vector<EffectLane> lanes{
            {.effect = 0, .parameter = P::kGain, .points = {{.time = at(1000), .value = kHalf}}}};
        EffectChain chain(effects, kRate, lanes);
        CHECK(chain.moves());
        const std::vector<float> out = ones(chain, 4096, 4096);
        CHECK(std::all_of(out.begin(), out.begin() + 768, [](float x) { return x == 1.0f; }));
        CHECK(out[768] < 1.0f);
        CHECK(std::is_sorted(out.begin() + 768, out.begin() + 1024, std::greater<>()));
        CHECK(std::all_of(out.begin() + 1024, out.end(), [](float x) { return x == 0.5f; }));
    }
    // Gradually from the start to frame 2048: it moves all the way there.
    {
        const std::vector<EffectLane> lanes{
            {.effect = 0,
             .parameter = P::kGain,
             .points = {{.time = 0.0, .value = 0.0, .gradual = true},
                        {.time = at(2048), .value = kHalf}}}};
        EffectChain chain(effects, kRate, lanes);
        const std::vector<float> out = ones(chain, 4096, 4096);
        // Asleep before it, it stands at once at the end of the first grid
        // block, then glides on.
        CHECK_THAT(out[0], WithinAbs(std::pow(10.0, kHalf * (256.0 / 2048.0) / 20.0), 1e-6));
        CHECK(std::is_sorted(out.begin(), out.begin() + 2048, std::greater<>()));
        CHECK_THAT(out[1024], WithinAbs(std::pow(10.0, kHalf / 40.0), 0.01));
        CHECK(std::all_of(out.begin() + 2048, out.end(), [](float x) { return x == 0.5f; }));
    }
}

TEST_CASE("Effect changes: the chain's output does not depend on how the frames are split",
          "[audio][effects][changes]") {
    const std::vector<Effect> effects{changing({P::kGain, P::kMono, P::kWidth})};
    const std::vector<EffectLane> lanes{
        {.effect = 0,
         .parameter = P::kGain,
         .points = {{.time = at(700), .value = -9.0, .gradual = true},
                    {.time = at(5000), .value = 4.0},
                    {.time = at(9100), .value = -2.0, .gradual = true},
                    {.time = at(9300), .value = 6.0}}},
        {.effect = 0, .parameter = P::kMono, .points = {{.time = at(3333), .value = 1.0}}},
        {.effect = 0,
         .parameter = P::kWidth,
         .points = {{.time = 0.0, .value = 180.0, .gradual = true},
                    {.time = at(12000), .value = 20.0}}},
    };
    const std::size_t frames = 16000;
    const auto run = [&](std::size_t block) {
        EffectChain chain(effects, kRate, lanes);
        std::vector<float> left(frames);
        std::vector<float> right(frames);
        for (std::size_t i = 0; i < frames; ++i) {
            left[i] = 0.4f * std::sin(static_cast<float>(i) * 0.03f);
            right[i] = 0.3f * std::cos(static_cast<float>(i) * 0.011f);
        }
        for (std::size_t done = 0; done < frames; done += block) {
            const std::size_t n = std::min(block, frames - done);
            chain.process(std::span<float>(left).subspan(done, n),
                          std::span<float>(right).subspan(done, n), static_cast<std::int64_t>(done),
                          false);
        }
        left.insert(left.end(), right.begin(), right.end());
        return left;
    };
    const std::vector<float> whole = run(frames);
    for (const std::size_t block : {std::size_t{37}, std::size_t{100}, kGrid, std::size_t{1000}}) {
        INFO("blocks of " << block);
        CHECK(run(block) == whole);
    }
}

TEST_CASE("Effect changes: after a jump or held at a frame, the values stand there at once",
          "[audio][effects][changes]") {
    const std::vector<Effect> effects{changing({P::kGain})};
    const std::vector<EffectLane> lanes{
        {.effect = 0, .parameter = P::kGain, .points = {{.time = 0.5, .value = kHalf}}}};
    const auto all = [](const std::vector<float>& out, float value) {
        return std::ranges::all_of(out, [value](float x) { return x == value; });
    };

    EffectChain chain(effects, kRate, lanes);
    CHECK(all(ones(chain, 512, 512), 1.0f));
    // A jump past the change: at its value from the first frame.
    CHECK(all(ones(chain, 512, 128, 30000), 0.5f));
    // And back before it.
    CHECK(all(ones(chain, 512, 128, 1000), 1.0f));

    // Held (paused, counting in, past the end): the value at that frame.
    std::vector<float> held(300, 1.0f);
    chain.process(held, {}, 30000, true);
    CHECK(all(held, 0.5f));
    std::fill(held.begin(), held.end(), 1.0f);
    chain.process(held, {}, 0, true);
    CHECK(all(held, 1.0f));
    // Playing on from where it was held, it goes on from there.
    CHECK(all(ones(chain, 512, 512, 0), 1.0f));
}

TEST_CASE("Effect changes: lanes of parameters the chain does not change are left out",
          "[audio][effects][changes]") {
    const std::vector<EffectLane> lanes{
        {.effect = 0, .parameter = P::kGain, .points = {{.time = 0.0, .value = kHalf}}},
        {.effect = 3, .parameter = P::kGain, .points = {{.time = 0.0, .value = kHalf}}}};
    // No change of its gain: none moves, and the chain runs as it is.
    EffectChain still(std::vector<Effect>{Effect::of(EffectKind::Utility)}, kRate, lanes);
    CHECK_FALSE(still.moves());
    // A value its parameter does not allow: left out too.
    const std::vector<EffectLane> loud{
        {.effect = 0, .parameter = P::kGain, .points = {{.time = 0.0, .value = 60.0}}}};
    EffectChain safe(std::vector<Effect>{changing({P::kGain})}, kRate, loud);
    CHECK_FALSE(safe.moves());
}

TEST_CASE("Effect changes: an equaliser's band that changes at once leaves no step",
          "[audio][effects][changes][eq]") {
    Effect eq = Effect::of(EffectKind::Equalizer);
    const std::size_t gain = EqP::of(0, EqP::kGain);
    ghostnote::core::setEqBand(
        eq.values, 0, {.shape = ghostnote::core::EqShape::Bell, .frequency = 1000.0, .q = 1.0});
    eq.changes = {{.measure = 0, .parameter = gain, .value = 18.0}};
    const std::vector<EffectLane> lanes{
        {.effect = 0, .parameter = gain, .points = {{.time = 0.5, .value = 18.0}}}};
    EffectChain chain(std::vector<Effect>{eq}, kRate, lanes);
    const std::size_t frames = 48000;
    const double amplitude = 0.1;
    const double step = 2.0 * std::numbers::pi * 1000.0 / kRate;
    std::vector<float> out(frames);
    for (std::size_t i = 0; i < frames; ++i) {
        out[i] = static_cast<float>(amplitude * std::sin(step * static_cast<double>(i)));
    }
    for (std::size_t done = 0; done < frames; done += 480) {
        chain.process(std::span<float>(out).subspan(done, 480), {}, static_cast<std::int64_t>(done),
                      false);
    }
    // No frame moves further from the last than the boosted sine itself can.
    const double boosted = amplitude * std::pow(10.0, 18.0 / 20.0);
    float largest = 0.0f;
    for (std::size_t i = 1; i < frames; ++i) {
        largest = std::max(largest, std::abs(out[i] - out[i - 1]));
    }
    CHECK(largest < static_cast<float>(1.1 * boosted * step));
    // And it ends boosted.
    const float peak = *std::ranges::max_element(std::span<const float>(out).last(4800));
    CHECK_THAT(peak, WithinAbs(boosted, 0.01));
}

TEST_CASE("Effect changes: other changes need a new chain, other values do not",
          "[audio][effects][changes][player]") {
    Song s;
    s.addTrack(
        Track("Organ", Instrument{.kind = InstrumentKind::Keyboard, .midiProgram = 16}, {Staff{}}));
    s.appendMeasures(2);
    // A note, so that the player runs the track's chain.
    s.track(0).staff(0).measure(0).voices[0].beats = {ghostnote::core::Beat{
        .duration = ghostnote::core::Duration(ghostnote::core::NoteValue::Whole),
        .notes = {ghostnote::core::Note{.pitch = ghostnote::core::Pitch::fromMidi(60)}}}};
    Effect effect = Effect::of(EffectKind::Utility);
    effect.changes = {{.measure = 1, .parameter = P::kGain, .value = -6.0}};
    s.setEffects(ChainPlace::ofTrack(0), {effect});
    const Sequence sequence(s);
    Player player(kRate, 512);
    player.load(s, sequence);
    CHECK(player.updateEffects(s));

    // A value that does not change during the song is handed over.
    Song wider = s;
    Effect widened = effect;
    widened.values[P::kWidth] = 150.0;
    wider.setEffects(ChainPlace::ofTrack(0), {widened});
    CHECK(player.updateEffects(wider));
    // Another change, or none, needs a new chain, as the sequence does.
    Song other = s;
    Effect moved = effect;
    moved.changes[0].value = -3.0;
    other.setEffects(ChainPlace::ofTrack(0), {moved});
    CHECK_FALSE(player.updateEffects(other));
    Song none = s;
    none.setEffects(ChainPlace::ofTrack(0), {Effect::of(EffectKind::Utility)});
    CHECK_FALSE(player.updateEffects(none));
    // And a chain with none takes no change.
    Song plain = none;
    const Sequence plainSequence(plain);
    player.load(plain, plainSequence);
    CHECK_FALSE(player.updateEffects(s));
}
