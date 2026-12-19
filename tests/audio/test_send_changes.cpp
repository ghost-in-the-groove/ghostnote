// SPDX-License-Identifier: AGPL-3.0-or-later
// A track's sends changing during the song (ADR-0456): the sequencer's lanes,
// and the player and the offline render hearing a send move as they hear a
// volume or a pan move (ADR-0191).
#include <ghostnote/audio/offline_renderer.hpp>
#include <ghostnote/audio/player.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/song.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cstddef>
#include <span>
#include <vector>

using Catch::Matchers::WithinAbs;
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
using ghostnote::core::Fraction;
using ghostnote::core::Instrument;
using ghostnote::core::InstrumentKind;
using ghostnote::core::MixChange;
using ghostnote::core::MixParameter;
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
// A measure of 4/4 at quarter = 120 is two seconds, on the grid of 256 frames.
constexpr std::size_t kMeasureFrames = 96000;
constexpr std::size_t kGrid = 256;

Beat beat(NoteValue value, std::vector<int> keys = {}) {
    Beat result{.duration = Duration(value)};
    for (const int key : keys) {
        result.notes.push_back(Note{.pitch = Pitch::fromMidi(key)});
    }
    return result;
}

// An organ (mono) and a guitar over three measures of 4/4 at quarter = 120.
Song duo() {
    Song s;
    s.addTrack(
        Track("Organ", Instrument{.kind = InstrumentKind::Keyboard, .midiProgram = 16}, {Staff{}}));
    s.addTrack(
        Track("Guitar", Instrument{.kind = InstrumentKind::Fretted, .midiProgram = 25}, {Staff{}}));
    s.appendMeasures(3);
    for (std::size_t m = 0; m < 3; ++m) {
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

MixChange send(MixParameter which, std::size_t measure, Fraction offset, double value,
               bool gradual = false) {
    return {.measure = measure,
            .offset = offset,
            .parameter = which,
            .value = value,
            .gradual = gradual};
}

Effect utility(double gain, bool phase = false) {
    Effect effect = Effect::of(EffectKind::Utility);
    effect.values[P::kGain] = gain;
    effect.values[P::kPhase] = phase ? 1.0 : 0.0;
    return effect;
}

std::vector<float> rendered(const Song& s, bool master = false, bool metronome = false) {
    const Sequence sequence(s, {.metronome = metronome});
    OfflineRenderer renderer(s, sequence,
                             RenderOptions{.sampleRate = kRate, .tail = 0.5, .master = master});
    return renderer.renderRest();
}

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

TEST_CASE("Send changes: the sequence turns them into points in seconds, as volume's are",
          "[audio][sends]") {
    Song s = duo();
    s.measureHeader(0).repeatStart = true;
    s.measureHeader(1).repeatTimes = 2;
    s.setMixChanges(0, {send(MixParameter::ReverbSend, 1, Fraction(1, 2), 0.5),
                        send(MixParameter::DelaySend, 2, {}, 1.0, true)});
    const Sequence sequence(s);
    // Measures 0 1 0 1 2 are played: the reverb's change in the two plays of
    // measure 1, half a measure (one second) in.
    const auto reverb = sequence.mixPoints(0, MixParameter::ReverbSend);
    REQUIRE(reverb.size() == 2);
    CHECK(reverb[0].time == 3.0);
    CHECK(reverb[0].value == 0.5);
    CHECK(reverb[1].time == 7.0);
    const auto delay = sequence.mixPoints(0, MixParameter::DelaySend);
    REQUIRE(delay.size() == 1);
    CHECK(delay[0].time == 8.0);
    CHECK(delay[0].gradual);
    CHECK(sequence.mixPoints(1, MixParameter::ReverbSend).empty());
    CHECK(sequence.mixPoints(0, MixParameter::Volume).empty());
}

TEST_CASE("Send changes: a send that opens heard through the bus, a send that closes silences it",
          "[audio][sends]") {
    const std::vector<float> dry = rendered(duo());
    for (const MixParameter which : {MixParameter::ReverbSend, MixParameter::DelaySend}) {
        INFO(ghostnote::core::nameOf(which));
        // Both tracks send nothing until the second measure, then everything
        // to an empty bus, which returns the mix on top of itself.
        Song opens = duo();
        opens.setMixChanges(0, {send(which, 1, {}, 1.0)});
        opens.setMixChanges(1, {send(which, 1, {}, 1.0)});
        const std::vector<float> out = rendered(opens);
        REQUIRE(out.size() == dry.size());
        // Up to the block before the change, the very mix; from the change
        // on, twice it.
        const std::size_t before = 2 * (kMeasureFrames - kGrid);
        CHECK(std::equal(out.begin(), out.begin() + static_cast<std::ptrdiff_t>(before),
                         dry.begin()));
        for (std::size_t i = 2 * kMeasureFrames; i < out.size(); i += 7) {
            CHECK_THAT(out[i], WithinAbs(static_cast<double>(dry[i]) * 2.0, 1e-6));
        }

        // The other way round: sending whole from the start, nothing after.
        Song closes = duo();
        closes.track(0).setSends(which == MixParameter::ReverbSend ? TrackSends{.reverb = 1.0}
                                                                   : TrackSends{.delay = 1.0});
        closes.track(1).setSends(closes.track(0).sends());
        closes.setMixChanges(0, {send(which, 1, {}, 0.0)});
        closes.setMixChanges(1, {send(which, 1, {}, 0.0)});
        const std::vector<float> shut = rendered(closes);
        for (std::size_t i = 0; i < 2 * (kMeasureFrames - kGrid); i += 7) {
            CHECK_THAT(shut[i], WithinAbs(static_cast<double>(dry[i]) * 2.0, 1e-6));
        }
        CHECK(std::equal(shut.begin() + static_cast<std::ptrdiff_t>(2 * kMeasureFrames), shut.end(),
                         dry.begin() + static_cast<std::ptrdiff_t>(2 * kMeasureFrames)));
    }
}

TEST_CASE("Send changes: a gradual send moves in a line to the next change", "[audio][sends]") {
    // The organ alone, its delay send moving from nothing to everything over
    // the second measure.
    Song moving = duo();
    moving.track(1).setMix(TrackMix{.volume = 0.0});
    moving.setMixChanges(0, {send(MixParameter::DelaySend, 1, {}, 0.0, true),
                             send(MixParameter::DelaySend, 2, {}, 1.0)});
    Song quiet = duo();
    quiet.track(1).setMix(TrackMix{.volume = 0.0});
    const std::vector<float> out = rendered(moving);
    const std::vector<float> dry = rendered(quiet);
    REQUIRE(out.size() == dry.size());
    // The send is the share of the second measure played, its gain that
    // squared: the mix and that much of it again on the bus. Half-way it is a
    // half, a quarter of the gain.
    const std::size_t middle = 2 * (kMeasureFrames + (kMeasureFrames / 2));
    std::size_t heard = 0;
    for (std::size_t i = middle; i < middle + 4000; ++i) {
        const double share =
            static_cast<double>((i / 2) - kMeasureFrames) / static_cast<double>(kMeasureFrames);
        CHECK_THAT(out[i], WithinAbs(static_cast<double>(dry[i]) * (1.0 + (share * share)), 1e-5));
        heard += dry[i] != 0.0f ? 1U : 0U;
    }
    CHECK(heard > 100);
    // The first measure is the mix alone; the third has the send whole.
    CHECK(std::equal(out.begin(), out.begin() + static_cast<std::ptrdiff_t>(2 * kMeasureFrames),
                     dry.begin()));
    const std::size_t third = 2 * (2 * kMeasureFrames + kGrid);
    for (std::size_t i = third; i < third + 20000; i += 3) {
        CHECK_THAT(out[i], WithinAbs(static_cast<double>(dry[i]) * 2.0, 1e-6));
    }
}

TEST_CASE("Send changes: the player plays what the offline render writes, however the blocks go",
          "[audio][sends][player]") {
    Song s = duo();
    s.setEffects(ChainPlace::ofBus(Bus::Reverb), {utility(-6.0)});
    s.setEffects(ChainPlace::ofBus(Bus::Delay), {utility(-2.0, true)});
    s.track(1).setSends({.reverb = 0.3});
    s.setMixChanges(0, {send(MixParameter::ReverbSend, 0, Fraction(1, 4), 0.2),
                        send(MixParameter::ReverbSend, 1, {}, 1.0, true),
                        send(MixParameter::ReverbSend, 2, Fraction(1, 2), 0.1),
                        send(MixParameter::DelaySend, 1, Fraction(1, 8), 0.7, true),
                        send(MixParameter::DelaySend, 2, {}, 0.0)});
    s.setMixChanges(1, {send(MixParameter::ReverbSend, 1, Fraction(1, 2), 0.0),
                        send(MixParameter::DelaySend, 0, {}, 0.5, true),
                        send(MixParameter::DelaySend, 2, {}, 1.0)});
    const std::vector<float> file = rendered(s, true, true);
    REQUIRE(sounds(file));
    for (const std::size_t block : {std::size_t{128}, std::size_t{441}, std::size_t{4096}}) {
        INFO("blocks of " << block);
        const Sequence sequence(s, {.metronome = true});
        Player player(kRate, 1024);
        player.load(s, sequence);
        player.play();
        const std::vector<float> out = played(player, file.size() / 2, block);
        CHECK(differing(file, out) == 0);
    }
    // And it differs from a song whose sends stand still.
    Song still = duo();
    still.setEffects(ChainPlace::ofBus(Bus::Reverb), {utility(-6.0)});
    still.setEffects(ChainPlace::ofBus(Bus::Delay), {utility(-2.0, true)});
    still.track(1).setSends({.reverb = 0.3});
    CHECK(differing(file, rendered(still, true, true)) > 0);
}

TEST_CASE("Send changes: a song without any is rendered as before", "[audio][sends]") {
    Song s = duo();
    s.track(0).setSends({.reverb = 0.5});
    const Sequence sequence(s);
    CHECK(sequence.mixPoints(0, MixParameter::ReverbSend).empty());
    CHECK(sequence.mixPoints(0, MixParameter::DelaySend).empty());
}
