// SPDX-License-Identifier: AGPL-3.0-or-later
// The chains the player makes anew as it loads the song again keep the
// effects the change left in place (ADR-0410, section 4; ADR-0340): a
// track's, the reverb and delay buses' and the master's. Their tails ring on
// as if the player had never reloaded, the clicks on their way past the
// master's chain go on, while an effect of another kind, or one taken out,
// starts from silence.
#include <ghostnote/audio/effect_chain.hpp>
#include <ghostnote/audio/player.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/song.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

using ghostnote::audio::EffectChain;
using ghostnote::audio::Player;
using ghostnote::audio::Sequence;
using ghostnote::audio::SequenceOptions;
using ghostnote::core::Beat;
using ghostnote::core::Bus;
using ghostnote::core::ChainPlace;
using ghostnote::core::Duration;
using ghostnote::core::Effect;
using ghostnote::core::EffectId;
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

namespace {

constexpr double kRate = 48000.0;
constexpr std::size_t kBlock = 480;
constexpr std::size_t kBefore = 48000; // the note is over, its tail rings
constexpr std::size_t kAfter = 24000;

Effect numbered(Effect effect, EffectId id) {
    effect.id = id;
    return effect;
}

Effect utility(double gain, EffectId id) {
    Effect effect = Effect::of(EffectKind::Utility);
    effect.values[ghostnote::core::UtilityParameter::kGain] = gain;
    return numbered(effect, id);
}

Effect reverb(EffectId id, double mix = 40.0) {
    Effect effect = Effect::of(EffectKind::Reverb);
    effect.values[ghostnote::core::ReverbParameter::kDecay] = 4.0;
    effect.values[ghostnote::core::ReverbParameter::kMix] = mix;
    return numbered(effect, id);
}

Effect delay(EffectId id, double feedback = 70.0) {
    Effect effect = Effect::of(EffectKind::Delay);
    effect.values[ghostnote::core::DelayParameter::kTime] = 300.0;
    effect.values[ghostnote::core::DelayParameter::kFeedback] = feedback;
    effect.values[ghostnote::core::DelayParameter::kMix] = 50.0;
    return numbered(effect, id);
}

Effect limiter(EffectId id) {
    return numbered(Effect::of(EffectKind::Limiter), id);
}

Beat beat(NoteValue value, std::vector<int> keys = {}) {
    Beat result{.duration = Duration(value)};
    for (const int key : keys) {
        result.notes.push_back(Note{.pitch = Pitch::fromMidi(key)});
    }
    return result;
}

// An organ over two measures of 4/4 that plays one short note at the start,
// then rests, quiet enough that the master's limiter leaves it as it is; its
// chain is `effects`.
Song organ(std::vector<Effect> effects) {
    Song s;
    s.addTrack(
        Track("Organ", Instrument{.kind = InstrumentKind::Keyboard, .midiProgram = 16}, {Staff{}}));
    s.appendMeasures(2);
    s.track(0).staff(0).measure(0).voices[0].beats = {
        beat(NoteValue::Eighth, {60}), beat(NoteValue::Eighth), beat(NoteValue::Quarter),
        beat(NoteValue::Half)};
    s.track(0).staff(0).measure(1).voices[0].beats = {beat(NoteValue::Whole)};
    s.track(0).setMix(TrackMix{.volume = 0.5, .pan = 0.0});
    s.setEffects(ChainPlace::ofTrack(0), std::move(effects));
    return s;
}

// The organ sent to the reverb bus and the delay bus, which hold `reverbBus`
// and `delayBus`, and a master's chain of `master`; the track's own chain
// a utility at 0 dB.
Song bused(std::vector<Effect> reverbBus, std::vector<Effect> delayBus,
           std::vector<Effect> master) {
    Song s = organ({utility(0.0, 1)});
    s.track(0).setSends({.reverb = 0.5, .delay = 0.5});
    s.setEffects(ChainPlace::ofBus(Bus::Reverb), std::move(reverbBus));
    s.setEffects(ChainPlace::ofBus(Bus::Delay), std::move(delayBus));
    s.setEffects(ChainPlace::ofBus(Bus::Master), std::move(master));
    return s;
}

// The buses and the master each holding an effect with a tail.
Song ringing() {
    return bused({reverb(1)}, {delay(1)}, {reverb(1)});
}

// `count` frames from the player in blocks of kBlock, interleaved.
std::vector<float> played(Player& player, std::size_t count) {
    std::vector<float> left(kBlock);
    std::vector<float> right(kBlock);
    std::vector<float> out;
    out.reserve(2 * count);
    for (std::size_t done = 0; done < count; done += kBlock) {
        player.render(left, right);
        for (std::size_t i = 0; i < kBlock; ++i) {
            out.push_back(left[i]);
            out.push_back(right[i]);
        }
    }
    return out;
}

// What the player plays `before` frames into `first`, after loading
// `second` in its place there.
std::vector<float> afterReload(const Song& first, const Song& second, std::size_t before = kBefore,
                               SequenceOptions options = {}) {
    Player player(kRate, kBlock);
    player.load(first, Sequence(first, options));
    player.play();
    static_cast<void>(played(player, before));
    player.load(second, Sequence(second, options));
    return played(player, kAfter);
}

// The same frames from a player that never reloaded `song`; given
// `values`, it takes their values there (Player::updateEffects()).
std::vector<float> unbroken(const Song& song, const Song* values = nullptr,
                            std::size_t before = kBefore, SequenceOptions options = {}) {
    Player player(kRate, kBlock);
    player.load(song, Sequence(song, options));
    player.play();
    static_cast<void>(played(player, before));
    if (values != nullptr) {
        REQUIRE(player.updateEffects(*values));
    }
    return played(player, kAfter);
}

bool sounds(std::span<const float> samples) {
    return std::ranges::any_of(samples, [](float x) { return x != 0.0f; });
}

// Whether `a` and `b` are the same samples to within float rounding.
bool near(std::span<const float> a, std::span<const float> b) {
    if (a.size() != b.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (std::abs(a[i] - b[i]) > 1.0e-5f) {
            return false;
        }
    }
    return true;
}

// `song` with a note late in it, after the frames heard here.
Song withLateNote(Song song) {
    song.track(0).staff(0).measure(1).voices[0].beats = {beat(NoteValue::Half),
                                                         beat(NoteValue::Half, {64})};
    return song;
}

} // namespace

TEST_CASE("Track chain: a reverb's tail rings on across an effect added after it",
          "[audio][player][effects]") {
    const Song song = organ({reverb(1)});
    const Song more = organ({reverb(1), utility(0.0, 2)});
    const std::vector<float> after = afterReload(song, more);
    REQUIRE(sounds(after));
    // As if the player had never reloaded: the utility at 0 dB adds nothing.
    CHECK(near(after, unbroken(song)));
}

TEST_CASE("Track chain: a delay's echoes ring on across an effect put before it",
          "[audio][player][effects]") {
    const Song song = organ({delay(1)});
    const Song more = organ({utility(0.0, 2), delay(1)});
    const std::vector<float> after = afterReload(song, more);
    REQUIRE(sounds(after));
    CHECK(near(after, unbroken(song)));
}

TEST_CASE("Track chain: a note edit leaves the tail ringing", "[audio][player][effects]") {
    const Song song = organ({reverb(1), utility(0.0, 2)});
    CHECK(near(afterReload(song, withLateNote(song)), unbroken(song)));
}

TEST_CASE("Track chain: an effect of another kind or taken out starts from silence",
          "[audio][player][effects]") {
    const Song song = organ({reverb(1)});
    // The reverb's identifier now a utility's: of another kind, made anew.
    CHECK_FALSE(sounds(afterReload(song, organ({utility(0.0, 1)}))));
    // The reverb taken out, another effect added.
    CHECK_FALSE(sounds(afterReload(song, organ({utility(0.0, 2)}))));
    // The reverb taken out, none left.
    CHECK_FALSE(sounds(afterReload(song, organ({}))));
    // A reverb of another identifier is another effect: it starts silent.
    CHECK_FALSE(sounds(afterReload(song, organ({utility(0.0, 1), reverb(2)}))));
}

TEST_CASE("Bus chains: the buses and the master ring on across a note edit",
          "[audio][player][effects]") {
    const Song song = ringing();
    const std::vector<float> after = afterReload(song, withLateNote(song));
    REQUIRE(sounds(after));
    CHECK(near(after, unbroken(song)));
}

TEST_CASE("Bus chains: the buses and the master ring on across a track's change of structure",
          "[audio][player][effects]") {
    const Song song = ringing();
    Song changed = song;
    changed.setEffects(ChainPlace::ofTrack(0), {utility(0.0, 1), utility(0.0, 2)});
    const std::vector<float> after = afterReload(song, changed);
    REQUIRE(sounds(after));
    CHECK(near(after, unbroken(song)));
}

TEST_CASE("Bus chains: values of their own taken by a load glide as when handed live",
          "[audio][player][effects]") {
    const Song song = ringing();
    const Song changed = bused({reverb(1, 60.0)}, {delay(1, 50.0)}, {reverb(1, 20.0)});
    const std::vector<float> after = afterReload(song, changed);
    REQUIRE(sounds(after));
    CHECK(near(after, unbroken(song, &changed)));
}

TEST_CASE("Bus chains: a change of their own structure keeps the effects left in place",
          "[audio][player][effects]") {
    const Song song = ringing();
    const Song more = bused({reverb(1), utility(0.0, 2)}, {utility(0.0, 2), delay(1)},
                            {utility(0.0, 2), reverb(1)});
    const std::vector<float> after = afterReload(song, more);
    REQUIRE(sounds(after));
    CHECK(near(after, unbroken(song)));
}

TEST_CASE("Bus chains: an effect of another kind or taken out starts from silence",
          "[audio][player][effects]") {
    const Song song = ringing();
    // Each taken out or made of another kind: nothing rings.
    CHECK_FALSE(sounds(afterReload(song, bused({}, {utility(0.0, 1)}, {}))));
    // One at a time.
    CHECK_FALSE(sounds(afterReload(bused({reverb(1)}, {}, {}), bused({}, {}, {}))));
    CHECK_FALSE(sounds(afterReload(bused({}, {delay(1)}, {}), bused({}, {}, {}))));
    CHECK_FALSE(sounds(afterReload(bused({}, {}, {reverb(1)}), bused({}, {}, {utility(0.0, 1)}))));
    // A bus no track sends to and that holds nothing is not used.
    Song unsent = bused({}, {}, {});
    unsent.track(0).setSends({});
    CHECK_FALSE(sounds(afterReload(bused({reverb(1)}, {delay(1)}, {}), unsent)));
}

TEST_CASE("Bus chains: the clicks on their way past the master's chain go on across a load",
          "[audio][player][effects]") {
    // A limiter on the master looks ahead: the clicks wait in a line as long
    // as it delays the mix. A load one block after a beat's click began
    // hands those already in the line to the new song.
    const Song song = bused({}, {}, {limiter(1)});
    const auto late = static_cast<std::size_t>(
        EffectChain::latencyOf(song.effects(ChainPlace::ofBus(Bus::Master)), kRate));
    REQUIRE(late > 0);
    REQUIRE(late < kBlock);
    const SequenceOptions clicking{.metronome = true};
    const std::size_t before = kBefore + kBlock; // a click began at kBefore
    const std::vector<float> after = afterReload(song, withLateNote(song), before, clicking);
    const std::vector<float> whole = unbroken(song, nullptr, before, clicking);
    // The metronome's sound is made anew, its click cut; those already in
    // the line come out.
    const std::span<const float> inLine = std::span(whole).first(2 * late);
    REQUIRE(sounds(inLine));
    CHECK(near(std::span(after).first(2 * late), inLine));
}
