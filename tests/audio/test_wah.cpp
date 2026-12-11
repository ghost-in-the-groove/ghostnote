// SPDX-License-Identifier: AGPL-3.0-or-later
// The wah (ADR-0431), measured through the chain: the band's centre against
// the position along the sweep a pedal gives, a position that glides and
// never zips, the level opening it in its envelope mode, silence in giving
// silence out, the same samples however the frames are split, and, in a rig,
// the notes opening it in their mode, the same in the render and in
// playback.
#include <ghostnote/audio/effect_chain.hpp>
#include <ghostnote/audio/offline_renderer.hpp>
#include <ghostnote/audio/player.hpp>
#include <ghostnote/audio/rig.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <numbers>
#include <span>
#include <utility>
#include <vector>

using ghostnote::audio::EffectChain;
using ghostnote::audio::MixPoint;
using ghostnote::audio::OfflineRenderer;
using ghostnote::audio::Player;
using ghostnote::audio::RenderOptions;
using ghostnote::audio::RigLanes;
using ghostnote::audio::Sequence;
using namespace ghostnote::core;
using P = WahParameter;
using AudioRig = ghostnote::audio::Rig;

namespace {

constexpr double kRate = 48000.0;

Effect wah(std::initializer_list<std::pair<std::size_t, double>> values) {
    Effect effect = Effect::of(EffectKind::Wah);
    for (const auto& [place, value] : values) {
        effect.values[place] = value;
    }
    return effect;
}

std::vector<float> sine(std::size_t frames, double frequency, float amplitude = 0.5F) {
    std::vector<float> out(frames);
    for (std::size_t i = 0; i < frames; ++i) {
        out[i] = amplitude * static_cast<float>(std::sin(2.0 * std::numbers::pi * frequency *
                                                         static_cast<double>(i) / kRate));
    }
    return out;
}

std::vector<float> noise(std::size_t n, float level, std::uint32_t seed = 12345) {
    std::vector<float> out(n);
    for (float& x : out) {
        seed = (seed * 1664525U) + 1013904223U;
        x = level * ((static_cast<float>(seed >> 8U) / 8388608.0F) - 1.0F);
    }
    return out;
}

double rms(const std::vector<float>& x, std::size_t from, std::size_t to) {
    double sum = 0.0;
    for (std::size_t i = from; i < to; ++i) {
        sum += static_cast<double>(x[i]) * static_cast<double>(x[i]);
    }
    return std::sqrt(sum / static_cast<double>(to - from));
}

std::vector<float> through(EffectChain& chain, std::vector<float> in, std::size_t block = 512) {
    std::vector<float> out = std::move(in);
    for (std::size_t at = 0; at < out.size(); at += block) {
        const std::size_t n = std::min(block, out.size() - at);
        chain.process(std::span(out).subspan(at, n), {});
    }
    return out;
}

// The gain of a wah at `position` for a tone of `hertz`, once it has settled.
double gainAt(double position, double hertz, double mode = 0.0) {
    EffectChain chain(std::vector{wah({{P::kPosition, position}, {P::kMode, mode}})}, kRate);
    const std::vector<float> in = sine(24000, hertz, 0.1F);
    const std::vector<float> out = through(chain, in);
    return rms(out, 12000, 24000) / rms(in, 12000, 24000);
}

// The frequency the wah at `position` passes best, found on a grid of a
// twelfth of an octave.
double centreAt(double position) {
    double best = 0.0;
    double bestGain = 0.0;
    for (double hertz = 200.0; hertz < 4000.0; hertz *= std::pow(2.0, 1.0 / 24.0)) {
        const double gain = gainAt(position, hertz);
        if (gain > bestGain) {
            bestGain = gain;
            best = hertz;
        }
    }
    return best;
}

} // namespace

TEST_CASE("Wah: the band's centre follows the position along the pedal's sweep",
          "[audio][effects][wah]") {
    // Dunlop's published range for the Cry Baby GCB95: 350 Hz to 2.2 kHz,
    // an exponential sweep between.
    const double low = 350.0;
    const double high = 2200.0;
    for (const double position : {0.0, 25.0, 50.0, 75.0, 100.0}) {
        INFO("position " << position);
        const double expected = low * std::pow(high / low, position / 100.0);
        CHECK(centreAt(position) == Catch::Approx(expected).epsilon(0.06));
    }
    // A pedal's band is narrow: far from its centre the sound is down.
    CHECK(gainAt(0.0, 350.0) > 0.9);
    CHECK(gainAt(0.0, 2200.0) < 0.2);
    CHECK(gainAt(100.0, 350.0) < 0.2);
    // The ends move with the parameters.
    EffectChain narrow(std::vector{wah({{P::kPosition, 100.0}, {P::kHigh, 1000.0}})}, kRate);
    const std::vector<float> in = sine(24000, 1000.0, 0.1F);
    const std::vector<float> out = through(narrow, in);
    CHECK(rms(out, 12000, 24000) / rms(in, 12000, 24000) > 0.9);
}

TEST_CASE("Wah: a mix of 0 leaves the sound as it is, silence gives silence",
          "[audio][effects][wah]") {
    EffectChain off(std::vector{wah({{P::kMix, 0.0}})}, kRate);
    const std::vector<float> in = noise(4800, 0.5F);
    CHECK(through(off, in) == in);
    EffectChain chain(std::vector{wah({})}, kRate);
    const std::vector<float> quiet = through(chain, std::vector<float>(48000, 0.0F));
    CHECK(*std::ranges::max_element(quiet) == 0.0F);
    CHECK(*std::ranges::min_element(quiet) == 0.0F);
}

TEST_CASE("Wah: the same samples however the frames are split", "[audio][effects][wah]") {
    const std::vector<float> in = noise(48000, 0.5F);
    const Effect effect = wah({{P::kMode, 2.0}, {P::kPosition, 10.0}});
    EffectChain whole(std::vector{effect}, kRate);
    const std::vector<float> expected = through(whole, in, in.size());
    for (const std::size_t block :
         {std::size_t{1}, std::size_t{7}, std::size_t{100}, std::size_t{4096}}) {
        INFO("blocks of " << block);
        EffectChain cut(std::vector{effect}, kRate);
        CHECK(through(cut, in, block) == expected);
    }
}

TEST_CASE("Wah: a step in the position glides, it never zips", "[audio][effects][wah]") {
    // A tone at the toe's centre, the position stepping from heel to toe at
    // half a second through a lane, as a mark does.
    EffectChain chain(std::vector{wah({{P::kPosition, 0.0}})}, kRate);
    const std::vector<MixPoint> lane{{.time = 0.0, .value = 0.0, .gradual = false},
                                     {.time = 0.5, .value = 1.0, .gradual = false}};
    chain.follow(0, P::kPosition, lane, 0, 0.0, 100.0);
    const std::vector<float> in = sine(48000, 2200.0, 0.1F);
    const std::vector<float> out = [&] {
        std::vector<float> frames = in;
        for (std::size_t at = 0; at < frames.size(); at += 256) {
            const std::size_t n = std::min<std::size_t>(256, frames.size() - at);
            chain.process(std::span(frames).subspan(at, n), {}, static_cast<std::int64_t>(at),
                          false);
        }
        return frames;
    }();
    // Down before the step, up after it, and the rise takes a few
    // milliseconds: the first quarter of a millisecond is still down.
    CHECK(rms(out, 20000, 23000) < 0.2 * rms(in, 20000, 23000));
    CHECK(rms(out, 40000, 48000) > 0.8 * rms(in, 40000, 48000));
    CHECK(rms(out, 24000, 24012) < 0.5 * rms(in, 24000, 24012));
    // No sample jumps further than a tone of that size can.
    float most = 0.0F;
    float jump = 0.0F;
    for (std::size_t i = 1; i < out.size(); ++i) {
        most = std::max(most, std::abs(out[i]));
        jump = std::max(jump, std::abs(out[i] - out[i - 1]));
    }
    CHECK(jump < 2.0F * most * static_cast<float>(2.0 * std::numbers::pi * 2200.0 / kRate));
}

TEST_CASE("Wah: in its envelope mode a louder sound opens it further", "[audio][effects][wah]") {
    // Heel at rest, a tone at the toe's centre: only the level moves it.
    const auto gain = [](float amplitude) {
        EffectChain chain(std::vector{wah({{P::kMode, 2.0}, {P::kPosition, 0.0}})}, kRate);
        const std::vector<float> in = sine(48000, 2200.0, amplitude);
        const std::vector<float> out = through(chain, in);
        return rms(out, 36000, 48000) / rms(in, 36000, 48000);
    };
    CHECK(gain(0.5F) > 3.0 * gain(0.005F));
    CHECK(gain(0.5F) > 0.5);
    // And it falls back once the sound has gone.
    EffectChain chain(std::vector{wah({{P::kMode, 2.0}, {P::kPosition, 0.0}})}, kRate);
    std::vector<float> loud = sine(24000, 2200.0, 0.5F);
    loud.resize(96000, 0.0F);
    const std::vector<float> tail = sine(24000, 2200.0, 0.005F);
    loud.insert(loud.end(), tail.begin(), tail.end());
    const std::vector<float> out = through(chain, loud);
    CHECK(rms(out, 96000 + 12000, 120000) < 0.3 * rms(loud, 96000 + 12000, 120000));
}

namespace {

// Four quarter notes at the default tempo (half a second each), the first
// and the third struck hard, the second and the fourth soft.
Song played() {
    Song s;
    s.addTrack(Track::fromPreset(*findInstrumentPreset("electric-guitar")));
    s.appendMeasures(1);
    const auto note = [](int key, int velocity) {
        Beat beat{.duration = Duration(NoteValue::Quarter),
                  .notes = {Note{.pitch = Pitch::fromMidi(key)}}};
        beat.notes[0].effects.velocity =
            NoteVelocity{.mode = VelocityMode::Value, .value = static_cast<std::int8_t>(velocity)};
        return beat;
    };
    s.track(0).staff(0).measure(0).voices[0].beats = {note(64, 120), note(64, 40), note(64, 120),
                                                      note(64, 40)};
    return s;
}

Song withWah(double mode) {
    Song s = played();
    Rig rig{.id = 1, .name = "Wah"};
    rig.blocks.push_back(RigBlock{.id = rig.nextBlock++, .effect = wah({{P::kMode, mode}})});
    checkRig(rig);
    s.setRigs(0, {rig});
    return s;
}

} // namespace

TEST_CASE("Wah: in its notes mode each note opens it as hard as it is struck",
          "[audio][rig][wah]") {
    const Song s = withWah(1.0);
    const Sequence sequence(s);
    REQUIRE(sequence.scoreLane(0, LaneSource::Notes).has_value());
    const Rig& rig = s.track(0).rigs().front();
    const RigLanes lanes{.notes = sequence.scoreLane(0, LaneSource::Notes), .early = 0};
    const std::vector<float> in = sine(96000, 1500.0, 0.1F);
    const auto run = [&](std::size_t block) {
        AudioRig engine(rig, kRate, false, sequence.tempi(), ghostnote::audio::kindWidth, false,
                        nullptr, lanes);
        CHECK(engine.moves());
        std::vector<float> out = in;
        for (std::size_t at = 0; at < out.size(); at += block) {
            const std::size_t n = std::min(block, out.size() - at);
            engine.process(std::span(out).subspan(at, n), {}, static_cast<std::int64_t>(at), false);
        }
        return out;
    };
    const std::vector<float> out = run(512);
    // 1.5 kHz is nearer the toe's: the hard notes open it more than the soft.
    const double hard = rms(out, 12000, 22000);
    const double soft = rms(out, 36000, 46000);
    CHECK(hard > 2.0 * soft);
    // The same samples however the frames are cut.
    for (const std::size_t block : {std::size_t{64}, std::size_t{1000}}) {
        INFO("blocks of " << block);
        CHECK(run(block) == out);
    }
}

TEST_CASE("Wah: playback plays what the render does", "[audio][rig][wah][player]") {
    const Song s = withWah(1.0);
    const Sequence sequence(s);
    OfflineRenderer renderer(s, sequence, RenderOptions{.sampleRate = kRate, .tail = 0.25});
    const std::vector<float> file = renderer.renderRest();
    REQUIRE(std::ranges::any_of(file, [](float x) { return x != 0.0F; }));
    const std::size_t block = 441;
    Player player(kRate, 1024);
    player.load(s, sequence);
    player.play();
    std::vector<float> left(block);
    std::vector<float> right(block);
    std::vector<float> got;
    const std::size_t count = file.size() / 2;
    for (std::size_t done = 0; done < count;) {
        const std::size_t n = std::min(block, count - done);
        player.render(std::span<float>(left).first(n), std::span<float>(right).first(n));
        for (std::size_t i = 0; i < n; ++i) {
            got.push_back(left[i]);
            got.push_back(right[i]);
        }
        done += n;
    }
    CHECK(got == file);
}
