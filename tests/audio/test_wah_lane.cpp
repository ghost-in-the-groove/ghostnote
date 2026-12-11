// SPDX-License-Identifier: AGPL-3.0-or-later
// The wah lane the sequencer reads from a track's marks (ADR-0429): 1 from a
// mark that opens the pedal, 0 from one that closes it, held until the next,
// from the first mark's value at the start of the song; kept through measure
// repeats and voices; and what a rig's parameter that follows it does, the
// same in playback and in the render.
#include <ghostnote/audio/offline_renderer.hpp>
#include <ghostnote/audio/player.hpp>
#include <ghostnote/audio/rig.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <span>
#include <utility>
#include <vector>

using ghostnote::audio::MixPoint;
using ghostnote::audio::OfflineRenderer;
using ghostnote::audio::Player;
using ghostnote::audio::RenderOptions;
using ghostnote::audio::RigLanes;
using ghostnote::audio::Sequence;
using namespace ghostnote::core;
using AudioRig = ghostnote::audio::Rig;

namespace {

constexpr double kRate = 48000.0;

Beat beat(NoteValue value, int key = 0, Wah wah = Wah::None) {
    Beat result{.duration = Duration(value)};
    if (key != 0) {
        result.notes.push_back(Note{.pitch = Pitch::fromMidi(key)});
    }
    result.effects.wah = wah;
    return result;
}

// Two measures of 4/4 at the default tempo (half a second a beat): an open
// pedal on the second beat, closed on the third; a measure that repeats.
Song marked() {
    Song s;
    s.addTrack(Track::fromPreset(*findInstrumentPreset("electric-guitar")));
    s.appendMeasures(2);
    s.track(0).staff(0).measure(0).voices[0].beats = {
        beat(NoteValue::Quarter, 60), beat(NoteValue::Quarter, 62, Wah::Open),
        beat(NoteValue::Quarter, 64, Wah::Closed), beat(NoteValue::Quarter)};
    s.track(0).staff(0).measure(1).repeat = MeasureRepeat::One;
    return s;
}

Rig gainFollowsWah() {
    Rig rig{.id = 1, .name = "Pedal"};
    Effect utility = Effect::of(EffectKind::Utility);
    rig.blocks.push_back(
        RigBlock{.id = rig.nextBlock++,
                 .effect = std::move(utility),
                 .follows = {{.parameter = UtilityParameter::kGain, .source = LaneSource::Wah}}});
    checkRig(rig);
    return rig;
}

} // namespace

TEST_CASE("wah lane: a step at each mark, from the first mark's value at the start",
          "[audio][sequence][wah]") {
    const Song s = [] {
        Song song = marked();
        song.setRigs(0, {gainFollowsWah()});
        return song;
    }();
    const Sequence sequence(s);
    const auto lane = sequence.scoreLane(0, LaneSource::Wah);
    REQUIRE(lane.has_value());
    // The first mark is at half a second, opening: the lane stands at 1 from
    // the start, drops to 0 at a second, and the repeated measure's marks come
    // two seconds later.
    REQUIRE(lane->size() >= 3);
    CHECK(lane->front().time == 0.0);
    CHECK(lane->front().value == 1.0);
    CHECK_FALSE(lane->front().gradual);
    CHECK(std::ranges::none_of(*lane, [](const MixPoint& p) { return p.gradual; }));
    // Every value is 0 or 1, a time never goes back.
    for (std::size_t i = 0; i < lane->size(); ++i) {
        CHECK((*lane)[i].value >= 0.0);
        CHECK((*lane)[i].value <= 1.0);
        if (i > 0) {
            CHECK((*lane)[i].time >= (*lane)[i - 1].time);
        }
    }
    const auto at = [&](double time) {
        double value = lane->front().value;
        for (const MixPoint& point : *lane) {
            if (point.time <= time) {
                value = point.value;
            }
        }
        return value;
    };
    CHECK(at(0.1) == 1.0);
    CHECK(at(0.75) == 1.0);
    CHECK(at(1.25) == 0.0);
    CHECK(at(2.75) == 1.0); // the measure repeat's second beat
    CHECK(at(3.25) == 0.0);
    CHECK(at(3.9) == 0.0);
}

TEST_CASE("wah lane: a track whose rigs follow no wah has none, and neither has one without marks",
          "[audio][sequence][wah]") {
    Song plain = marked();
    CHECK_FALSE(Sequence(plain).scoreLane(0, LaneSource::Wah).has_value());
    Song unmarked;
    unmarked.addTrack(Track::fromPreset(*findInstrumentPreset("electric-guitar")));
    unmarked.appendMeasures(1);
    unmarked.track(0).staff(0).measure(0).voices[0].beats = {beat(NoteValue::Whole, 60)};
    unmarked.setRigs(0, {gainFollowsWah()});
    const auto lane = Sequence(unmarked).scoreLane(0, LaneSource::Wah);
    CHECK((!lane.has_value() || lane->empty()));
}

TEST_CASE("wah lane: a gain that follows it is up while the pedal is open, in render and in play",
          "[audio][rig][wah][player]") {
    Song s = marked();
    s.setRigs(0, {gainFollowsWah()});
    const Sequence sequence(s);
    OfflineRenderer renderer(s, sequence, RenderOptions{.sampleRate = kRate, .tail = 0.25});
    const std::vector<float> file = renderer.renderRest();
    REQUIRE(std::ranges::any_of(file, [](float x) { return x != 0.0F; }));
    const auto peak = [&](const std::vector<float>& frames, double from, double to) {
        float most = 0.0F;
        const auto first = static_cast<std::size_t>(from * kRate) * 2;
        const auto last = std::min(frames.size(), static_cast<std::size_t>(to * kRate) * 2);
        for (std::size_t i = first; i < last; ++i) {
            most = std::max(most, std::abs(frames[i]));
        }
        return most;
    };
    // The pedal open (second beat) is +24 dB up where closed (third beat) is
    // 48 dB down: far louder.
    CHECK(peak(file, 0.55, 0.95) > 20.0F * peak(file, 1.05, 1.45));
    // Playback gives the same frames in any block size.
    for (const std::size_t block : {std::size_t{128}, std::size_t{441}, std::size_t{1024}}) {
        INFO("blocks of " << block);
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
}
