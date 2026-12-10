// SPDX-License-Identifier: AGPL-3.0-or-later
// A knob being dragged, heard (ADR-0413): Player::previewEffect() hands one
// value of one effect, named by its identifier (ADR-0415), to the audio
// thread without a song, and what is committed afterwards renders as it
// plays.
#include <ghostnote/audio/offline_renderer.hpp>
#include <ghostnote/audio/player.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/song.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <span>
#include <vector>

using ghostnote::audio::OfflineRenderer;
using ghostnote::audio::Player;
using ghostnote::audio::RenderOptions;
using ghostnote::audio::Sequence;
using ghostnote::core::Beat;
using ghostnote::core::Bus;
using ghostnote::core::ChainPlace;
using ghostnote::core::CompressorParameter;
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
using P = ghostnote::core::UtilityParameter;

namespace {

constexpr double kRate = 48000.0;
constexpr std::size_t kBlock = 480;
// The gain in decibels that a float holds as exactly one half.
const double kHalf = 20.0 * std::log10(0.5);

Effect utility(EffectId id, double gain = 0.0) {
    Effect effect = Effect::of(EffectKind::Utility);
    effect.id = id;
    effect.values[P::kGain] = gain;
    return effect;
}

Beat beat(NoteValue value, std::vector<int> keys = {}) {
    Beat result{.duration = Duration(value)};
    for (const int key : keys) {
        result.notes.push_back(Note{.pitch = Pitch::fromMidi(key)});
    }
    return result;
}

// An organ and a guitar over two measures of 4/4 at quarter = 120, quiet
// enough that the master's limiter leaves them as they are.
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
    // Ids not in place order: effect 0 is the 5th, effect 1 the 2nd.
    s.setEffects(ChainPlace::ofTrack(0), {utility(5), utility(2)});
    s.setEffects(ChainPlace::ofBus(Bus::Master), {utility(1)});
    return s;
}

std::vector<float> rendered(const Song& s) {
    const Sequence sequence(s);
    OfflineRenderer renderer(s, sequence, RenderOptions{.sampleRate = kRate, .tail = 0.5});
    return renderer.renderRest();
}

std::vector<float> played(Player& player, std::size_t frames) {
    std::vector<float> left(kBlock);
    std::vector<float> right(kBlock);
    std::vector<float> out;
    out.reserve(2 * frames);
    for (std::size_t done = 0; done < frames;) {
        const std::size_t n = std::min(kBlock, frames - done);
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
        if (a[i] != b[i]) {
            ++count;
        }
    }
    return count;
}

} // namespace

TEST_CASE("Effect preview: a value is heard on the effect named by its id, without a song",
          "[audio][effects][player]") {
    const Song s = duo();
    const Sequence sequence(s);
    Player player(kRate, 512);
    player.load(s, sequence);
    player.play();
    static_cast<void>(played(player, 10 * kBlock));

    // The effect with id 2 is the chain's second.
    REQUIRE(player.previewEffect(ChainPlace::ofTrack(0), 2, P::kGain, kHalf));
    const std::vector<float> after = played(player, 40 * kBlock);
    Song changed = s;
    changed.setEffects(ChainPlace::ofTrack(0), {utility(5), utility(2, kHalf)});
    const std::vector<float> file = rendered(changed);
    // After the block that glides, it plays what a render of the song so
    // changed renders.
    const std::span<const float> settled = std::span(after).subspan(2 * kBlock);
    CHECK(differing(settled, std::span(file).subspan(2 * 11 * kBlock, settled.size())) == 0);
}

TEST_CASE("Effect preview: a bus's and the master's effects are found by their ids",
          "[audio][effects][player]") {
    const Song s = duo();
    const Sequence sequence(s);
    Player player(kRate, 512);
    player.load(s, sequence);
    player.play();
    static_cast<void>(played(player, 10 * kBlock));
    REQUIRE(player.previewEffect(ChainPlace::ofBus(Bus::Master), 1, P::kGain, kHalf));
    const std::vector<float> after = played(player, 40 * kBlock);
    Song changed = s;
    changed.setEffects(ChainPlace::ofBus(Bus::Master), {utility(1, kHalf)});
    const std::vector<float> file = rendered(changed);
    const std::span<const float> settled = std::span(after).subspan(2 * kBlock);
    CHECK(differing(settled, std::span(file).subspan(2 * 11 * kBlock, settled.size())) == 0);
}

TEST_CASE("Effect preview: nothing is handed over for an effect, a parameter or a value not there",
          "[audio][effects][player]") {
    const Song s = duo();
    const Sequence sequence(s);
    Player player(kRate, 512);
    CHECK_FALSE(player.previewEffect(ChainPlace::ofTrack(0), 2, P::kGain, -3.0)); // none loaded
    player.load(s, sequence);
    CHECK(player.previewEffect(ChainPlace::ofTrack(0), 5, P::kGain, -3.0));
    CHECK_FALSE(player.previewEffect(ChainPlace::ofTrack(0), 3, P::kGain, -3.0)); // no id 3
    CHECK_FALSE(player.previewEffect(ChainPlace::ofTrack(0), 0, P::kGain, -3.0)); // not numbered
    CHECK_FALSE(player.previewEffect(ChainPlace::ofTrack(1), 5, P::kGain, -3.0)); // other chain
    CHECK_FALSE(player.previewEffect(ChainPlace::ofTrack(2), 5, P::kGain, -3.0)); // no track
    CHECK_FALSE(player.previewEffect(ChainPlace::ofBus(Bus::Reverb), 1, P::kGain, -3.0));
    CHECK_FALSE(player.previewEffect(ChainPlace::ofTrack(0), 5, 99, 0.0)); // no parameter 99
    CHECK_FALSE(player.previewEffect(ChainPlace::ofTrack(0), 5, P::kGain, 100.0)); // too loud
    CHECK_FALSE(player.previewEffect(ChainPlace::ofTrack(0), 5, P::kPhase, 0.5));  // a switch
    // A compressor's ratio may be infinity.
    Song limited = s;
    limited.setEffects(ChainPlace::ofTrack(1), {Effect::of(EffectKind::Compressor)});
    player.load(limited, Sequence(limited));
    CHECK(player.previewEffect(ChainPlace::ofTrack(1), 1, CompressorParameter::kRatio,
                               std::numeric_limits<double>::infinity()));
}

TEST_CASE("Effect preview: a drag committed renders as it plays", "[audio][effects][player]") {
    // A knob dragged through several values, each heard at once, then let
    // go: the song with the last value is handed over as every edit is.
    // Playback goes on as the render of that song plays: what the drag left
    // on the audio thread is the song's value, with no glide left over.
    const Song s = duo();
    const Sequence sequence(s);
    Player player(kRate, 512);
    player.load(s, sequence);
    player.play();
    constexpr std::size_t kStep = (3 * kBlock) + 17;
    for (const double gain : {-1.0, -4.5, -9.0, kHalf}) {
        REQUIRE(player.previewEffect(ChainPlace::ofTrack(0), 2, P::kGain, gain));
        static_cast<void>(played(player, kStep));
    }
    Song committed = s;
    committed.setEffects(ChainPlace::ofTrack(0), {utility(5), utility(2, kHalf)});
    REQUIRE(player.updateEffects(committed));
    const std::vector<float> after = played(player, 40 * kBlock);
    const std::vector<float> file = rendered(committed);
    CHECK(differing(after, std::span(file).subspan(2 * 4 * kStep, after.size())) == 0);
}
