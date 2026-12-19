// SPDX-License-Identifier: AGPL-3.0-or-later
// Mixing effects (ADR-0340): a chain as the audio thread runs it, and the
// player and the offline render hearing a track's chain, the sends, the buses
// and the master's chain alike.
#include <ghostnote/audio/effect_chain.hpp>
#include <ghostnote/audio/offline_renderer.hpp>
#include <ghostnote/audio/player.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/song.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <utility>
#include <vector>

using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
using ghostnote::audio::EffectChain;
using ghostnote::audio::OfflineRenderer;
using ghostnote::audio::Player;
using ghostnote::audio::RenderOptions;
using ghostnote::audio::Sequence;
using ghostnote::core::Beat;
using ghostnote::core::Bus;
using ghostnote::core::ChainPlace;
using ghostnote::core::Duration;
using ghostnote::core::Effect;
using ghostnote::core::EffectKind;
using ghostnote::core::Instrument;
using ghostnote::core::InstrumentKind;
using ghostnote::core::Note;
using ghostnote::core::NoteValue;
using ghostnote::core::Pitch;
using ghostnote::core::Song;
using ghostnote::core::Staff;
using ghostnote::core::Track;
using ghostnote::core::TrackMix;
using ghostnote::core::TrackSends;
using P = ghostnote::core::UtilityParameter;

namespace {

constexpr double kRate = 48000.0;
// The gain in decibels that a float holds as exactly one half.
const double kHalf = 20.0 * std::log10(0.5);

Effect utility(double gain = 0.0, bool phase = false, bool mono = false, double width = 100.0,
               bool bypassed = false) {
    Effect effect = Effect::of(EffectKind::Utility);
    effect.values[P::kGain] = gain;
    effect.values[P::kPhase] = phase ? 1.0 : 0.0;
    effect.values[P::kMono] = mono ? 1.0 : 0.0;
    effect.values[P::kWidth] = width;
    effect.bypassed = bypassed;
    return effect;
}

// Stereo frames: a different ramp on each side, with stretches of silence.
std::pair<std::vector<float>, std::vector<float>> frames(std::size_t n) {
    std::pair<std::vector<float>, std::vector<float>> out{std::vector<float>(n),
                                                          std::vector<float>(n)};
    for (std::size_t i = 0; i < n; ++i) {
        if ((i / 300) % 3 == 2) {
            continue; // silent
        }
        out.first[i] = std::sin(static_cast<float>(i) * 0.01f) * 0.5f;
        out.second[i] = std::cos(static_cast<float>(i) * 0.013f) * 0.25f;
    }
    return out;
}

Beat beat(NoteValue value, std::vector<int> keys = {}) {
    Beat result{.duration = Duration(value)};
    for (const int key : keys) {
        result.notes.push_back(Note{.pitch = Pitch::fromMidi(key)});
    }
    return result;
}

// An organ (mono) and a guitar over two measures of 4/4 at quarter = 120,
// quiet enough that the master's limiter leaves them as they are.
Song duo() {
    Song s;
    s.addTrack(
        Track("Organ", Instrument{.kind = InstrumentKind::Keyboard, .midiProgram = 16}, {Staff{}}));
    s.addTrack(
        Track("Guitar", Instrument{.kind = InstrumentKind::Fretted, .midiProgram = 25}, {Staff{}}));
    s.appendMeasures(2);
    for (std::size_t m = 0; m < 2; ++m) {
        s.track(0).staff(0).measure(m).voices[0].beats = {
            beat(NoteValue::Quarter, {60}), beat(NoteValue::Quarter, {64}),
            beat(NoteValue::Quarter, {67}), beat(NoteValue::Quarter)};
        s.track(1).staff(0).measure(m).voices[0].beats = {beat(NoteValue::Half, {40, 47}),
                                                          beat(NoteValue::Half)};
    }
    s.track(0).setMix(TrackMix{.volume = 0.5, .pan = -0.5});
    s.track(1).setMix(TrackMix{.volume = 0.5, .pan = 0.3});
    return s;
}

// The whole of `s` rendered offline, interleaved.
std::vector<float> rendered(const Song& s, bool master = true, bool metronome = false) {
    const Sequence sequence(s, {.metronome = metronome});
    OfflineRenderer renderer(s, sequence,
                             RenderOptions{.sampleRate = kRate, .tail = 0.5, .master = master});
    return renderer.renderRest();
}

// `frames` from the player in blocks of `block`, interleaved.
std::vector<float> played(Player& player, std::size_t frames, std::size_t block) {
    std::vector<float> left(block);
    std::vector<float> right(block);
    std::vector<float> out;
    out.reserve(2 * frames);
    for (std::size_t done = 0; done < frames;) {
        const std::size_t n = std::min(block, frames - done);
        player.render(std::span<float>(left).first(n), std::span<float>(right).first(n));
        for (std::size_t i = 0; i < n; ++i) {
            out.push_back(left[i]);
            out.push_back(right[i]);
        }
        done += n;
    }
    return out;
}

std::size_t differing(std::span<const float> a, std::span<const float> b) {
    std::size_t count = a.size() > b.size() ? a.size() - b.size() : b.size() - a.size();
    for (std::size_t i = 0; i < std::min(a.size(), b.size()); ++i) {
        count += a[i] != b[i] ? 1U : 0U;
    }
    return count;
}

bool sounds(std::span<const float> samples) {
    return std::ranges::any_of(samples, [](float x) { return x != 0.0f; });
}

} // namespace

TEST_CASE("EffectChain: a chain at unity leaves the frames as they are and sleeps",
          "[audio][effects]") {
    auto [left, right] = frames(2000);
    const auto before = std::pair{left, right};
    const std::vector<Effect> effects{utility(), utility(0.0, false, false, 100.0, true)};
    EffectChain chain(effects, kRate);
    REQUIRE(chain.size() == 2);
    chain.process(left, right);
    CHECK(left == before.first);
    CHECK(right == before.second);
    CHECK_FALSE(chain.awake());

    EffectChain none;
    CHECK(none.empty());
    none.process(left, right);
    CHECK(left == before.first);
}

TEST_CASE("EffectChain: a utility's gain, polarity, mono and width", "[audio][effects]") {
    const auto run = [](const Effect& effect, float l, float r) {
        std::vector<float> left(8, l);
        std::vector<float> right(8, r);
        const std::vector<Effect> effects{effect};
        EffectChain chain(effects, kRate);
        chain.process(left, right);
        return std::pair{left.back(), right.back()};
    };
    SECTION("gain") {
        const auto [l, r] = run(utility(kHalf), 0.5f, -0.25f);
        CHECK(l == 0.25f);
        CHECK(r == -0.125f);
        CHECK_THAT(run(utility(6.0), 0.1f, 0.0f).first, WithinRel(0.1 * 1.9952623, 1e-5));
    }
    SECTION("polarity") {
        const auto [l, r] = run(utility(0.0, true), 0.5f, -0.25f);
        CHECK(l == -0.5f);
        CHECK(r == 0.25f);
    }
    SECTION("mono: the two sides' mean on both") {
        const auto [l, r] = run(utility(0.0, false, true), 0.5f, -0.25f);
        CHECK(l == 0.125f);
        CHECK(r == 0.125f);
        const auto narrow = run(utility(0.0, false, false, 0.0), 0.5f, -0.25f);
        CHECK(narrow.first == 0.125f);
    }
    SECTION("width: the sides' difference spread or narrowed") {
        const auto [l, r] = run(utility(0.0, false, false, 200.0), 0.5f, -0.25f);
        CHECK(l == 0.875f); // 1.5 x 0.5 - 0.5 x -0.25
        CHECK(r == -0.625f);
        const auto half = run(utility(0.0, false, false, 50.0), 0.5f, -0.25f);
        CHECK(half.first == 0.3125f); // 0.75 x 0.5 + 0.25 x -0.25
    }
    SECTION("mono frames: gain and polarity, nothing to narrow") {
        std::vector<float> mono(8, 0.5f);
        const std::vector<Effect> effects{utility(kHalf, true, true, 0.0)};
        EffectChain chain(effects, kRate);
        chain.process(mono, {});
        CHECK(mono.back() == -0.25f);
    }
}

TEST_CASE("EffectChain: its output does not depend on how the frames are split",
          "[audio][effects]") {
    const std::vector<Effect> effects{utility(-3.0), utility(1.5, true, false, 150.0)};
    auto [left, right] = frames(5000);
    auto [splitLeft, splitRight] = std::pair{left, right};
    EffectChain whole(effects, kRate);
    whole.process(left, right);
    EffectChain split(effects, kRate);
    const std::size_t sizes[] = {1, 7, 64, 299, 300, 301, 512, 33, 1000};
    std::size_t done = 0;
    for (std::size_t k = 0; done < splitLeft.size(); ++k) {
        const std::size_t n = std::min(sizes[k % std::size(sizes)], splitLeft.size() - done);
        split.process(std::span(splitLeft).subspan(done, n),
                      std::span(splitRight).subspan(done, n));
        done += n;
    }
    CHECK(differing(left, splitLeft) == 0);
    CHECK(differing(right, splitRight) == 0);
}

TEST_CASE("EffectChain: it sleeps on silence and wakes on sound", "[audio][effects]") {
    const std::vector<Effect> effects{utility(-6.0)};
    EffectChain chain(effects, kRate);
    std::vector<float> left(256, 0.0f);
    std::vector<float> right(256, 0.0f);
    chain.process(left, right);
    CHECK_FALSE(chain.awake());
    left[255] = 1.0f;
    chain.process(left, right);
    CHECK(chain.awake()); // its last frame sounds: the next block may too
    std::ranges::fill(left, 0.0f);
    chain.process(left, right);
    CHECK_FALSE(chain.awake());
    CHECK_FALSE(sounds(left));
    left[3] = 1.0f;
    chain.process(left, right);
    CHECK_FALSE(chain.awake()); // silent after the sound, with no tail
    CHECK_THAT(left[3], WithinAbs(0.501187, 1e-6));
}

TEST_CASE("EffectChain: a value handed over glides over 256 frames, across blocks",
          "[audio][effects]") {
    std::vector<Effect> effects{utility()};
    EffectChain chain(effects, kRate);
    std::vector<float> left(100, 1.0f);
    std::vector<float> right(100, 1.0f);
    chain.process(left, right);
    CHECK(left.back() == 1.0f);

    // Blocks of 100: the glide goes on through the next three, a step a
    // frame, wherever the blocks end (ADR-0342).
    effects[0].values[P::kGain] = kHalf;
    REQUIRE(chain.update(effects));
    std::vector<float> glided;
    for (int block = 0; block < 4; ++block) {
        std::ranges::fill(left, 1.0f);
        std::ranges::fill(right, 1.0f);
        chain.process(left, right);
        glided.insert(glided.end(), left.begin(), left.end());
    }
    CHECK(glided.front() < 1.0f);
    CHECK(glided.front() > 0.99f);
    CHECK(std::ranges::is_sorted(std::span(glided).first(256), std::greater<>()));
    CHECK(glided[254] > 0.5f);
    CHECK(std::ranges::all_of(std::span(glided).subspan(255), [](float x) { return x == 0.5f; }));
}

TEST_CASE("EffectChain: a bypass that flips crossfades over 64 frames", "[audio][effects]") {
    std::vector<Effect> effects{utility(kHalf, false, false, 100.0, true)};
    EffectChain chain(effects, kRate);
    std::vector<float> left(200, 1.0f);
    std::vector<float> right(200, 1.0f);
    chain.process(left, right);
    CHECK(std::ranges::all_of(left, [](float x) { return x == 1.0f; }));

    effects[0].bypassed = false;
    REQUIRE(chain.update(effects));
    chain.process(left, right);
    CHECK(left[0] > 0.98f);
    CHECK(left[31] > 0.5f);
    CHECK(left[31] < 1.0f);
    CHECK(left[63] == 0.5f);
    CHECK(std::ranges::all_of(std::span(left).subspan(63), [](float x) { return x == 0.5f; }));

    effects[0].bypassed = true;
    REQUIRE(chain.update(effects));
    std::ranges::fill(left, 1.0f);
    chain.process(left, right);
    CHECK(left[0] < 0.51f);
    CHECK(left[63] == 1.0f);
    CHECK(std::ranges::all_of(std::span(left).subspan(63), [](float x) { return x == 1.0f; }));
}

TEST_CASE("EffectChain: update() takes values of the same kinds in the same order only",
          "[audio][effects]") {
    const std::vector<Effect> effects{utility(), utility(-3.0)};
    EffectChain chain(effects, kRate);
    CHECK(chain.fits(effects));
    const std::vector<Effect> fewer{utility()};
    CHECK_FALSE(chain.fits(fewer));
    CHECK_FALSE(chain.update(fewer));
    std::vector<Effect> moved = effects;
    moved[1].values[P::kWidth] = 0.0;
    CHECK(chain.update(moved));
}

namespace {

Effect numbered(Effect effect, ghostnote::core::EffectId id) {
    effect.id = id;
    return effect;
}

Effect room(double decay) {
    Effect effect = Effect::of(EffectKind::Reverb);
    effect.values[ghostnote::core::ReverbParameter::kDecay] = decay;
    effect.values[ghostnote::core::ReverbParameter::kMix] = 40.0;
    return effect;
}

// Runs `frames` of sound through `chain` in blocks of 480.
void sound(EffectChain& chain, std::size_t count) {
    auto [left, right] = frames(count);
    for (std::size_t at = 0; at < count; at += 480) {
        const std::size_t n = std::min<std::size_t>(480, count - at);
        chain.process(std::span(left).subspan(at, n), std::span(right).subspan(at, n));
    }
}

// What `chain` gives over `count` frames of silence, its left side.
std::vector<float> silenceThrough(EffectChain& chain, std::size_t count) {
    std::vector<float> left(count, 0.0f);
    std::vector<float> right(count, 0.0f);
    for (std::size_t at = 0; at < count; at += 480) {
        const std::size_t n = std::min<std::size_t>(480, count - at);
        chain.process(std::span(left).subspan(at, n), std::span(right).subspan(at, n));
    }
    return left;
}

} // namespace

TEST_CASE("EffectChain: a chain made anew runs the effects of the one before it by identifier",
          "[audio][effects]") {
    // A reverb rings in the old chain; a utility put before it makes a new
    // chain, which runs the old reverb: its tail rings on as the old chain's
    // alone would (ADR-0410, section 4).
    const std::vector<Effect> before{numbered(room(2.0), 1)};
    EffectChain old(before, kRate);
    EffectChain reference(before, kRate);
    sound(old, 9600);
    sound(reference, 9600);
    const std::vector<Effect> after{numbered(utility(), 2), numbered(room(2.0), 1)};
    EffectChain made(after, kRate);
    CHECK_FALSE(made.awake());
    CHECK(made.keep(old, after) == 1);
    CHECK(made.awake());
    const std::vector<float> tail = silenceThrough(made, 24000);
    CHECK(std::ranges::any_of(tail, [](float x) { return x != 0.0f; }));
    CHECK(tail == silenceThrough(reference, 24000));
}

TEST_CASE("EffectChain: an effect another chain cannot run as it is is made anew",
          "[audio][effects]") {
    const std::vector<Effect> before{numbered(room(2.0), 1), numbered(utility(-3.0), 2),
                                     room(2.0)};
    EffectChain old(before, kRate);
    sound(old, 4800);
    // Another identifier, none (as the old chain's last), or another kind
    // under the same one.
    const std::vector<Effect> others{numbered(room(2.0), 3), room(2.0), numbered(utility(-3.0), 1)};
    EffectChain fresh(others, kRate);
    CHECK(fresh.keep(old, others) == 0);
    CHECK_FALSE(fresh.awake());
    CHECK(std::ranges::all_of(silenceThrough(fresh, 4800), [](float x) { return x == 0.0f; }));
    // At another rate.
    EffectChain slower(before, 44100.0);
    CHECK(slower.keep(old, before) == 0);
    // A delay made for a slower tempo needs more room.
    Effect echo = numbered(Effect::of(EffectKind::Delay), 4);
    const std::vector<Effect> echoes{echo};
    EffectChain delayed(echoes, kRate);
    const ghostnote::audio::TempoPoint slow{.time = 0.0, .perWhole = 8.0};
    EffectChain roomier(echoes, kRate, {}, std::span(&slow, 1));
    CHECK(roomier.keep(delayed, echoes) == 0);
    EffectChain same(echoes, kRate);
    CHECK(same.keep(delayed, echoes) == 1);
}

TEST_CASE("Mixing effects: a track's chain plays in the player as in the offline render",
          "[audio][effects][player]") {
    Song s = duo();
    s.setEffects(ChainPlace::ofTrack(0), {utility(-4.0), utility(0.0, true)});
    s.setEffects(ChainPlace::ofTrack(1), {utility(2.0, false, false, 160.0)});
    s.track(0).setSends({.reverb = 0.7, .delay = 0.0});
    s.track(1).setSends({.reverb = 0.3, .delay = 0.5});
    s.setEffects(ChainPlace::ofBus(Bus::Reverb), {utility(-6.0, false, true)});
    s.setEffects(ChainPlace::ofBus(Bus::Delay), {utility(-2.0, true)});
    s.setEffects(ChainPlace::ofBus(Bus::Master), {utility(-1.0, false, false, 80.0)});
    const std::vector<float> file = rendered(s, true, true);
    for (const std::size_t block : {std::size_t{128}, std::size_t{441}, std::size_t{4096}}) {
        INFO("blocks of " << block);
        const Sequence sequence(s, {.metronome = true});
        Player player(kRate, 1024);
        player.load(s, sequence);
        player.play();
        const std::vector<float> out = played(player, file.size() / 2, block);
        CHECK(differing(file, out) == 0);
    }
    CHECK(differing(file, rendered(duo(), true, true)) > 0);
}

TEST_CASE("Mixing effects: a track's utility at -6 dB halves it", "[audio][effects]") {
    // A gain of one half is exact in floats: the mix is exactly half, before
    // the master's limiter (left out).
    const std::vector<float> dry = rendered(duo(), false);
    REQUIRE(sounds(dry));
    Song s = duo();
    s.setEffects(ChainPlace::ofTrack(0), {utility(kHalf)});
    s.setEffects(ChainPlace::ofTrack(1), {utility(kHalf)});
    const std::vector<float> wet = rendered(s, false);
    REQUIRE(wet.size() == dry.size());
    std::size_t off = 0;
    for (std::size_t i = 0; i < dry.size(); ++i) {
        off += wet[i] != dry[i] * 0.5f ? 1U : 0U;
    }
    CHECK(off == 0);

    s.setEffects(ChainPlace::ofTrack(0), {utility(0.0, true)});
    s.setEffects(ChainPlace::ofTrack(1), {utility(0.0, true)});
    const std::vector<float> inverted = rendered(s, false);
    off = 0;
    for (std::size_t i = 0; i < dry.size(); ++i) {
        off += inverted[i] != -dry[i] ? 1U : 0U;
    }
    CHECK(off == 0);
}

TEST_CASE("Mixing effects: a send adds the track, after its fader, to a bus that returns at unity",
          "[audio][effects]") {
    const std::vector<float> dry = rendered(duo(), false);
    Song s = duo();
    // Every track sent whole to an empty bus: the bus holds the mix again,
    // summed in the same order, so the whole is exactly twice the mix.
    s.track(0).setSends({.reverb = 1.0});
    s.track(1).setSends({.reverb = 1.0});
    const std::vector<float> doubled = rendered(s, false);
    std::size_t off = 0;
    for (std::size_t i = 0; i < dry.size(); ++i) {
        off += doubled[i] != dry[i] * 2.0f ? 1U : 0U;
    }
    CHECK(off == 0);

    // A send at a half is a quarter of the gain: 1.25 times the mix.
    s.track(0).setSends({.delay = 0.5});
    s.track(1).setSends({.delay = 0.5});
    const std::vector<float> quarter = rendered(s, false);
    for (std::size_t i = 0; i < dry.size(); i += 997) {
        CHECK_THAT(quarter[i], WithinAbs(static_cast<double>(dry[i] * 1.25f), 1e-6));
    }

    // The bus's chain changes what comes back: a bus inverted cancels a
    // whole send.
    s.setEffects(ChainPlace::ofBus(Bus::Delay), {utility(0.0, true)});
    s.track(0).setSends({.delay = 1.0});
    s.track(1).setSends({.delay = 1.0});
    const std::vector<float> cancelled = rendered(s, false);
    CHECK_FALSE(sounds(cancelled));
}

TEST_CASE("Mixing effects: the master's chain runs on the whole mix, before the limiter",
          "[audio][effects]") {
    // Halving the master is halving every track, the limiter after both.
    Song master = duo();
    master.setEffects(ChainPlace::ofBus(Bus::Master), {utility(kHalf)});
    Song tracks = duo();
    tracks.setEffects(ChainPlace::ofTrack(0), {utility(kHalf)});
    tracks.setEffects(ChainPlace::ofTrack(1), {utility(kHalf)});
    CHECK(differing(rendered(master), rendered(tracks)) == 0);
    // Without the master, neither its chain nor its limiter.
    CHECK(differing(rendered(master, false), rendered(duo(), false)) == 0);
}

TEST_CASE("Mixing effects: the metronome's clicks go past every effect", "[audio][effects]") {
    // Every track muted: what plays is the clicks, as loud with a master
    // chain that would take the song down 48 dB.
    Song s = duo();
    for (std::size_t t = 0; t < s.trackCount(); ++t) {
        s.track(t).setMix(TrackMix{.mute = true});
    }
    const std::vector<float> clicks = rendered(s, true, true);
    REQUIRE(sounds(clicks));
    s.setEffects(ChainPlace::ofBus(Bus::Master), {utility(-48.0)});
    CHECK(differing(rendered(s, true, true), clicks) == 0);
}

TEST_CASE("Mixing effects: values handed to a playing player take over without reloading",
          "[audio][effects][player]") {
    Song s = duo();
    s.setEffects(ChainPlace::ofTrack(0), {utility()});
    s.setEffects(ChainPlace::ofTrack(1), {utility()});
    s.track(1).setSends({.reverb = 0.5});
    const Sequence sequence(s);
    Player player(kRate, 512);
    player.load(s, sequence);
    player.play();
    constexpr std::size_t kBlock = 480;
    static_cast<void>(played(player, 10 * kBlock, kBlock));

    // After the block that glides, the player plays what a render of the
    // song so changed renders.
    Song changed = s;
    Effect half = utility(kHalf);
    changed.setEffects(ChainPlace::ofTrack(0), {half});
    changed.setEffects(ChainPlace::ofTrack(1), {utility(0.0, true)});
    changed.track(1).setSends({.reverb = 0.25});
    REQUIRE(player.updateEffects(changed));
    const std::vector<float> after = played(player, 40 * kBlock, kBlock);
    const std::vector<float> file = rendered(changed);
    const std::span<const float> settled = std::span(after).subspan(2 * kBlock);
    CHECK(differing(settled, std::span(file).subspan(2 * 11 * kBlock, settled.size())) == 0);

    // A bypass flipped crossfades, then plays the dry track.
    Song bypassed = changed;
    half.bypassed = true;
    bypassed.setEffects(ChainPlace::ofTrack(0), {half});
    REQUIRE(player.updateEffects(bypassed));
    const std::vector<float> dry = played(player, 20 * kBlock, kBlock);
    const std::vector<float> bypassedFile = rendered(bypassed);
    const std::span<const float> settledDry = std::span(dry).subspan(2 * kBlock);
    CHECK(differing(settledDry,
                    std::span(bypassedFile).subspan(2 * 51 * kBlock, settledDry.size())) == 0);
}

TEST_CASE("Mixing effects: a chain changed in kind, or a send to a bus not used, needs a load",
          "[audio][effects][player]") {
    Song s = duo();
    s.setEffects(ChainPlace::ofTrack(0), {utility()});
    const Sequence sequence(s);
    Player player(kRate, 512);
    CHECK(player.updateEffects(s)); // nothing loaded: nothing to take
    player.load(s, sequence);
    CHECK(player.updateEffects(s));

    Song more = s;
    more.setEffects(ChainPlace::ofTrack(0), {utility(), utility()});
    CHECK_FALSE(player.updateEffects(more));
    Song master = s;
    master.setEffects(ChainPlace::ofBus(Bus::Master), {utility()});
    CHECK_FALSE(player.updateEffects(master));
    Song sent = s;
    sent.track(1).setSends({.delay = 0.5});
    CHECK_FALSE(player.updateEffects(sent)); // the delay bus holds no frames

    player.load(sent, sequence);
    sent.track(0).setSends({.delay = 0.25});
    CHECK(player.updateEffects(sent));
    Song fewer = sent;
    fewer.removeTrack(1);
    CHECK_FALSE(player.updateEffects(fewer));
}

TEST_CASE("Mixing effects: a paused player whose chains are asleep idles", "[audio][effects]") {
    Song s = duo();
    s.setEffects(ChainPlace::ofTrack(0), {utility(-3.0)});
    s.setEffects(ChainPlace::ofBus(Bus::Master), {utility(-1.0)});
    const Sequence sequence(s);
    Player player(kRate, 512);
    player.load(s, sequence);
    player.play();
    static_cast<void>(played(player, 9600, 480));
    player.pause();
    static_cast<void>(played(player, 5 * 48000, 480)); // the notes ring out
    static_cast<void>(played(player, 480, 480));
    CHECK_FALSE(player.wasActive());
}
