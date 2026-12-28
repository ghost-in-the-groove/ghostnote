// SPDX-License-Identifier: AGPL-3.0-or-later
// Several rigs on a track and the changes between them (ADR-0410, section 5;
// ADR-0432): the sound moves from one rig's input to the next one's over 64
// frames, with no gap and no click, the rig before ringing on until its tail
// ends and then sleeping; rigs late by other frames put in step; the same
// samples in playback and the render, however the frames are cut, after a
// seek and across a loop; only the rigs a track plays prepared.
#include <ghostnote/audio/offline_renderer.hpp>
#include <ghostnote/audio/player.hpp>
#include <ghostnote/audio/rig.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/audio/sound_bank.hpp>
#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>

#include "track_engine.hpp"
#include "track_rigs.hpp"
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <memory>
#include <numbers>
#include <span>
#include <utility>
#include <vector>

namespace audio = ghostnote::audio;
namespace core = ghostnote::core;
namespace detail = ghostnote::audio::detail;
using audio::OfflineRenderer;
using audio::Player;
using audio::RenderOptions;
using audio::Sequence;
using core::Beat;
using core::Duration;
using core::Effect;
using core::EffectKind;
using core::Fraction;
using core::Note;
using core::NoteValue;
using core::Pitch;
using core::RigBlock;
using core::RigChange;
using core::Song;
using CoreRig = core::Rig;

namespace {

constexpr double kRate = 48000.0;

// An organ through `measures` measures of 4/4, a whole note C4 in each, or a
// half note then a rest in the first alone (`once`).
Song organ(std::size_t measures, bool once = false) {
    Song s;
    s.addTrack(core::Track(
        "Organ", core::Instrument{.kind = core::InstrumentKind::Keyboard, .midiProgram = 16},
        {core::Staff{}}));
    s.appendMeasures(measures);
    for (std::size_t m = 0; m < measures; ++m) {
        std::vector<Beat>& beats = s.track(0).staff(0).measure(m).voices[0].beats;
        if (!once) {
            beats = {Beat{.duration = Duration(NoteValue::Whole),
                          .notes = {Note{.pitch = Pitch::fromMidi(60)}}}};
        } else if (m == 0) {
            beats = {Beat{.duration = Duration(NoteValue::Half),
                          .notes = {Note{.pitch = Pitch::fromMidi(60)}}},
                     Beat{.duration = Duration(NoteValue::Half)}};
        }
    }
    return s;
}

CoreRig rigOf(core::RigId id, std::vector<Effect> effects) {
    CoreRig rig{.id = id, .name = std::format("Rig {}", id)};
    for (Effect& effect : effects) {
        rig.blocks.push_back(RigBlock{.id = rig.nextBlock++, .effect = std::move(effect)});
    }
    core::checkRig(rig);
    return rig;
}

Effect gain(double db) {
    Effect effect = Effect::of(EffectKind::Utility);
    effect.values[core::UtilityParameter::kGain] = db;
    return effect;
}

// A room whose tail rings on for seconds.
Effect room() {
    Effect effect = Effect::of(EffectKind::Reverb);
    effect.values[core::ReverbParameter::kDecay] = 3.0;
    effect.values[core::ReverbParameter::kMix] = 60.0;
    return effect;
}

// A compressor that compresses nothing here, looking `lookahead` ms ahead:
// the sound as it came, that much late.
Effect lookingAhead(double lookahead) {
    using C = core::CompressorParameter;
    Effect effect = Effect::of(EffectKind::Compressor);
    effect.values[C::kThreshold] = 0.0;
    effect.values[C::kRatio] = 2.0;
    effect.values[C::kKnee] = 0.0;
    effect.values[C::kAutoMakeup] = 0.0;
    effect.values[C::kMakeup] = 0.0;
    effect.values[C::kLookahead] = lookahead;
    return effect;
}

std::vector<float> rendered(const Song& s) {
    const Sequence sequence(s);
    OfflineRenderer renderer(s, sequence, RenderOptions{.sampleRate = kRate, .tail = 0.5});
    return renderer.renderRest();
}

// What `player` plays of `count` frames, interleaved, in blocks of `block`.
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

// The frame `fraction` of the way through `measure`.
std::int64_t frameAt(const Song& s, std::size_t measure, double fraction) {
    const auto seconds = Sequence(s).secondsAt(measure, fraction);
    REQUIRE(seconds.has_value());
    return std::llround(*seconds * kRate);
}

// The left side of interleaved frames.
std::vector<float> leftOf(const std::vector<float>& interleaved) {
    std::vector<float> out(interleaved.size() / 2);
    for (std::size_t f = 0; f < out.size(); ++f) {
        out[f] = interleaved[2 * f];
    }
    return out;
}

double largestStep(const std::vector<float>& x, std::int64_t from, std::int64_t to) {
    double most = 0.0;
    for (auto f = static_cast<std::size_t>(std::max<std::int64_t>(from, 1));
         f < static_cast<std::size_t>(to) && f < x.size(); ++f) {
        most = std::max(most, std::abs(static_cast<double>(x[f]) - static_cast<double>(x[f - 1])));
    }
    return most;
}

double rms(const std::vector<float>& x, std::int64_t from, std::size_t count) {
    double sum = 0.0;
    for (std::size_t i = 0; i < count; ++i) {
        const auto value = static_cast<double>(x[static_cast<std::size_t>(from) + i]);
        sum += value * value;
    }
    return std::sqrt(sum / static_cast<double>(count));
}

double largestDifference(std::span<const float> a, std::span<const float> b) {
    double most = 0.0;
    for (std::size_t i = 0; i < std::min(a.size(), b.size()); ++i) {
        most = std::max(most, std::abs(static_cast<double>(a[i]) - static_cast<double>(b[i])));
    }
    return most;
}

} // namespace

TEST_CASE("rig changes: the sequencer gives each rig the track plays a lane into it",
          "[audio][rig][changes]") {
    Song s = organ(4);
    s.setRigs(0, {rigOf(1, {}), rigOf(2, {gain(-12.0)}), rigOf(3, {room()})});
    // Rig 2 is never played: no lane, nothing prepared.
    s.setRigChanges(0, {RigChange{.measure = 1, .rig = 3}, RigChange{.measure = 3, .rig = 1}});
    const Sequence sequence(s);
    const std::span<const audio::RigLane> lanes = sequence.rigLanes(0);
    REQUIRE(lanes.size() == 2);
    CHECK(lanes[0].rig == 1);
    CHECK(lanes[1].rig == 3);
    const double one = *sequence.secondsAt(1, 0.0);
    const double three = *sequence.secondsAt(3, 0.0);
    CHECK(lanes[0].points == std::vector<audio::MixPoint>{{.time = 0.0, .value = 1.0},
                                                          {.time = one, .value = 0.0},
                                                          {.time = three, .value = 1.0}});
    CHECK(lanes[1].points == std::vector<audio::MixPoint>{{.time = 0.0, .value = 0.0},
                                                          {.time = one, .value = 1.0},
                                                          {.time = three, .value = 0.0}});

    detail::EngineTracks made = detail::makeTracks(
        s, sequence, {.sampleRate = kRate, .blockFrames = 512},
        [](std::size_t, const core::Instrument& instrument, const std::vector<int>&) {
            return std::shared_ptr<audio::TrackSound>(
                audio::builtinBank()->sound(instrument, kRate));
        });
    REQUIRE(made.tracks.size() == 1);
    REQUIRE(made.tracks[0].rigs);
    const std::span<const detail::PlayedRig> rigs = made.tracks[0].rigs->rigs();
    REQUIRE(rigs.size() == 2);
    CHECK(rigs[0].id == 1);
    CHECK(rigs[1].id == 3);

    // A track that does not change rig gets no lane, and plays its first.
    s.setRigChanges(0, {});
    CHECK(Sequence(s).rigLanes(0).empty());
}

TEST_CASE("rig changes: no gap and no click where the sound moves to another rig",
          "[audio][rig][changes]") {
    Song s = organ(3);
    s.setRigs(0, {rigOf(1, {}), rigOf(2, {gain(-12.0)})});
    s.setRigChanges(0, {RigChange{.measure = 1, .offset = Fraction(1, 2), .rig = 2}});
    const std::vector<float> left = leftOf(rendered(s));
    const std::int64_t change = frameAt(s, 1, 0.5);
    REQUIRE(static_cast<std::int64_t>(left.size()) > change + 24000);

    // Each sample moves no more across the change than the sound does on
    // its own; cut over at once, it would jump by three quarters of it.
    const double steady = largestStep(left, change - 24000, change - 2000);
    REQUIRE(steady > 0.0);
    CHECK(largestStep(left, change - 200, change + 200) <= 1.05 * steady);

    // Never quieter than the quieter rig across it, over one period of the
    // note (C4, 184 frames): 64 frames of silence would take a fifth off.
    constexpr std::size_t kPeriod = 184;
    const double after = rms(left, change + 4000, 4800);
    REQUIRE(after > 0.0);
    for (std::int64_t at = change - 256; at < change + 256; at += 16) {
        INFO(kPeriod << " frames from " << at - change << " frames after the change");
        CHECK(rms(left, at, kPeriod) >= 0.9 * after);
    }
}

TEST_CASE("rig changes: the rig before rings on, then sleeps", "[audio][rig][changes]") {
    // A note in the first measure alone, a room's tail past the change.
    Song with = organ(3, true);
    with.setRigs(0, {rigOf(1, {room()}), rigOf(2, {gain(-12.0)})});
    Song without = with;
    with.setRigChanges(0, {RigChange{.measure = 1, .rig = 2}});
    const std::vector<float> changed = rendered(with);
    const std::vector<float> alone = rendered(without);
    REQUIRE(changed.size() == alone.size());
    const std::int64_t change = frameAt(with, 1, 0.0);
    // The room's tail rings on past the change, as if there were none.
    const std::vector<float> left = leftOf(changed);
    CHECK(rms(left, change + 100, 4800) > 1e-4);
    CHECK(largestDifference(changed, alone) == 0.0);

    // Run through the rigs alone: two run across the change, one once the
    // room's tail has ended.
    const Sequence sequence(with);
    std::vector<detail::PlayedRig> rigs;
    for (const CoreRig& rig : with.track(0).rigs()) {
        rigs.push_back({.id = rig.id,
                        .rig = std::make_shared<audio::Rig>(rig, kRate, false, sequence.tempi())});
    }
    detail::TrackRigs track(std::move(rigs), sequence.rigLanes(0), 0, kRate, false, 512);
    std::vector<float> frames(512, 0.0f);
    std::vector<float> right(512, 0.0f);
    std::size_t most = 0;
    for (std::int64_t at = 0; at < change + (20 * 48000); at += 512) {
        // A steady sound throughout: the rig in force runs on it.
        std::ranges::fill(frames, 0.25f);
        std::ranges::fill(right, 0.0f);
        const detail::SongPiece piece{.at = 0, .count = 512, .frame = at};
        track.process(frames, right, std::span(&piece, 1));
        if (at < change - 512) {
            CHECK(track.running() == 1);
        }
        if (at >= change && at < change + 4800) {
            most = std::max(most, track.running());
        }
    }
    CHECK(most == 2);
    // Long after, the room has slept: it costs its memory only.
    CHECK(track.running() == 1);
}

TEST_CASE("rig changes: rigs late by other frames are put in step", "[audio][rig][changes]") {
    // From a rig late by a lookahead to one that is not, and back.
    Song with = organ(3);
    with.setRigs(0, {rigOf(1, {lookingAhead(3.0)}), rigOf(2, {gain(0.0)})});
    const Song alone = with;
    with.setRigChanges(0, {RigChange{.measure = 1, .offset = Fraction(1, 2), .rig = 2},
                           RigChange{.measure = 2, .rig = 1}});
    const std::int64_t late = audio::Rig::latencyOf(with.track(0).rigs()[0], kRate);
    REQUIRE(late > 0);
    CHECK(detail::latencyOf(with.track(0), kRate) == late);
    // Both pass the sound as it came: the changes neither move it in time
    // nor leave a mark.
    const std::vector<float> changed = rendered(with);
    const std::vector<float> one = rendered(alone);
    REQUIRE(changed.size() == one.size());
    CHECK(largestDifference(changed, one) < 1e-5);
}

TEST_CASE("rig changes: playback plays what the render does, however the frames are cut",
          "[audio][rig][changes][player]") {
    Song s = organ(4);
    s.setRigs(0, {rigOf(1, {gain(-3.0)}), rigOf(2, {room()}), rigOf(3, {lookingAhead(2.0)})});
    s.setRigChanges(0, {RigChange{.measure = 1, .offset = Fraction(1, 4), .rig = 2},
                        RigChange{.measure = 2, .offset = Fraction(3, 4), .rig = 3},
                        RigChange{.measure = 3, .rig = 1}});
    const Sequence sequence(s);
    OfflineRenderer renderer(s, sequence, RenderOptions{.sampleRate = kRate, .tail = 0.5});
    const std::vector<float> file = renderer.renderRest();
    REQUIRE(std::ranges::any_of(file, [](float x) { return x != 0.0f; }));
    const std::size_t block = GENERATE(std::size_t{128}, std::size_t{441}, std::size_t{1024});
    INFO("blocks of " << block);
    Player player(kRate, 1024);
    player.load(s, sequence);
    player.play();
    const std::vector<float> got = played(player, file.size() / 2, block);
    REQUIRE(got.size() == file.size());
    const auto [wrong, expected] = std::ranges::mismatch(got, file);
    INFO("first difference at frame " << (wrong - got.begin()) / 2 << " of " << file.size() / 2);
    CHECK(wrong == got.end());
}

TEST_CASE("rig changes: the end of a late rig is heard whole, however the frames are cut",
          "[audio][rig][changes][player]") {
    // Two rigs late by other frames, taking turns at each beat: what the one
    // left gives last waits in its delay.
    Song s = organ(2);
    const Effect limiter = Effect::of(EffectKind::Limiter);
    s.setRigs(0, {rigOf(1, {limiter}), rigOf(2, {lookingAhead(10.0), limiter})});
    std::vector<RigChange> changes;
    for (std::size_t beat = 1; beat < 8; ++beat) {
        changes.push_back({.measure = beat / 4,
                           .offset = Fraction(static_cast<std::int64_t>(beat % 4), 4),
                           .rig = static_cast<core::RigId>(beat % 2 + 1)});
    }
    s.setRigChanges(0, changes);
    const Sequence sequence(s);
    const auto count = static_cast<std::size_t>(frameAt(s, 1, 1.0));
    const auto inBlocksOf = [&](std::size_t block) {
        Player player(kRate, 1024);
        player.load(s, sequence);
        player.play();
        return played(player, count, block);
    };
    const std::vector<float> expected = inBlocksOf(1);
    for (const std::size_t block : {std::size_t{256}, std::size_t{480}}) {
        INFO("blocks of " << block);
        CHECK(largestDifference(inBlocksOf(block), expected) < 1e-6);
    }
}

TEST_CASE("rig changes: a seek lands in the rig in force there, from a reset state",
          "[audio][rig][changes][player]") {
    Song with = organ(4);
    with.setRigs(0, {rigOf(1, {room()}), rigOf(2, {gain(-12.0)})});
    with.setRigChanges(0, {RigChange{.measure = 1, .offset = Fraction(1, 4), .rig = 2}});
    // The same rigs, the second in force from the start.
    Song quiet = with;
    quiet.setRigChanges(0, {RigChange{.measure = 0, .rig = 2}});
    const double past = *Sequence(with).secondsAt(2, 0.0); // where a note starts
    const auto from = [&](const Song& s) {
        const Sequence sequence(s);
        Player player(kRate, 512);
        player.load(s, sequence);
        player.play();
        static_cast<void>(played(player, 4800, 512));
        player.seek(past);
        return played(player, 48000, 512);
    };
    // The room, ringing before the seek, is put to sleep: what plays is the
    // second rig's alone.
    const std::vector<float> got = from(with);
    const std::vector<float> expected = from(quiet);
    REQUIRE(std::ranges::any_of(expected, [](float x) { return x != 0.0f; }));
    CHECK(largestDifference(got, expected) == 0.0);
}

TEST_CASE("rig changes: the same samples each time round a loop across a change",
          "[audio][rig][changes]") {
    Song s = organ(4);
    s.setRigs(0, {rigOf(1, {room()}), rigOf(2, {gain(-12.0)})});
    s.setRigChanges(0, {RigChange{.measure = 1, .offset = Fraction(1, 2), .rig = 2}});
    const Sequence sequence(s);
    std::vector<detail::PlayedRig> rigs;
    for (const CoreRig& rig : s.track(0).rigs()) {
        rigs.push_back({.id = rig.id,
                        .rig = std::make_shared<audio::Rig>(rig, kRate, true, sequence.tempi())});
    }
    detail::TrackRigs track(std::move(rigs), sequence.rigLanes(0), 0, kRate, true, 1024);
    const std::int64_t first = frameAt(s, 1, 0.0);
    const std::int64_t last = frameAt(s, 2, 0.0);
    // Each side's frames from the loop's start to its end, run in blocks of
    // `block`, left then right.
    const auto pass = [&](std::size_t block) {
        // A loop goes back as a seek does: from a reset state.
        track.sleep();
        std::vector<float> outLeft;
        std::vector<float> outRight;
        std::vector<float> left(block);
        std::vector<float> right(block);
        for (std::int64_t at = first; at < last; at += static_cast<std::int64_t>(block)) {
            const auto n = static_cast<std::size_t>(
                std::min<std::int64_t>(static_cast<std::int64_t>(block), last - at));
            for (std::size_t i = 0; i < n; ++i) {
                const double t = static_cast<double>(at + static_cast<std::int64_t>(i)) / kRate;
                left[i] = static_cast<float>(0.3 * std::sin(2.0 * std::numbers::pi * 220.0 * t));
                right[i] = left[i];
            }
            const detail::SongPiece piece{.at = 0, .count = n, .frame = at};
            track.process(std::span(left).first(n), std::span(right).first(n),
                          std::span(&piece, 1));
            outLeft.insert(outLeft.end(), left.begin(),
                           left.begin() + static_cast<std::ptrdiff_t>(n));
            outRight.insert(outRight.end(), right.begin(),
                            right.begin() + static_cast<std::ptrdiff_t>(n));
        }
        outLeft.insert(outLeft.end(), outRight.begin(), outRight.end());
        return outLeft;
    };
    const std::vector<float> once = pass(512);
    REQUIRE(std::ranges::any_of(once, [](float x) { return x != 0.0f; }));
    CHECK(once == pass(512));
    // Cut otherwise, the same samples.
    CHECK(once == pass(300));
    CHECK(once == pass(64));
}

TEST_CASE("rig changes: each rig takes the probe's level and its own trim, and counts its clips",
          "[audio][rig][changes]") {
    Song s = organ(3);
    CoreRig quieter = rigOf(2, {gain(0.0)});
    quieter.trim = -6.0;
    CoreRig plain = rigOf(3, {});
    plain.trim = -6.0;
    s.setRigs(0, {rigOf(1, {gain(0.0)}), quieter, plain});
    s.setRigChanges(0, {RigChange{.measure = 1, .rig = 2}, RigChange{.measure = 2, .rig = 3}});
    const Sequence sequence(s);
    detail::EngineTracks made = detail::makeTracks(
        s, sequence,
        {.sampleRate = kRate,
         .blockFrames = 512,
         .inputGain = [](std::size_t, const core::Instrument&,
                         const std::vector<int>&) { return 0.5; }},
        [](std::size_t, const core::Instrument& instrument, const std::vector<int>&) {
            return std::shared_ptr<audio::TrackSound>(
                audio::builtinBank()->sound(instrument, kRate));
        });
    REQUIRE(made.tracks.size() == 1);
    detail::TrackRigs& rigs = *made.tracks[0].rigs;
    REQUIRE(rigs.rigs().size() == 3);
    CHECK(rigs.rigs()[0].rig->inputGain() == Catch::Approx(0.5));
    CHECK(rigs.rigs()[1].rig->inputGain() == Catch::Approx(0.5 * std::pow(10.0, -6.0 / 20.0)));
    // One with no block has nothing to feed: the sound as it comes.
    CHECK(rigs.rigs()[2].rig->inputGain() == Catch::Approx(std::pow(10.0, -6.0 / 20.0)));

    // A sound twice full scale through the probe's 0.5 and no trim reaches
    // the first rig at full scale, clipping nowhere; the second, 6 dB down,
    // neither. At four times, each clips on all it is given but in the 64
    // frames where its share is small: never on the two rigs' sum.
    const std::int64_t change = frameAt(s, 1, 0.0);
    std::vector<float> left(512);
    std::vector<float> right(512);
    std::uint64_t frames = 0;
    for (std::int64_t at = change - 2048; at < change + 2048; at += 512) {
        std::ranges::fill(left, 4.0f);
        std::ranges::fill(right, 4.0f);
        const detail::SongPiece piece{.at = 0, .count = 512, .frame = at};
        rigs.process(left, rigs.stereo() ? std::span<float>(right) : std::span<float>(),
                     std::span(&piece, 1));
        frames += 512;
    }
    std::vector<audio::RigClips> told;
    detail::TrackRigs::clips(rigs.rigs(), 0, told);
    REQUIRE(told.size() == 3);
    CHECK(told[0].rig == 1);
    CHECK(told[1].rig == 2);
    const std::uint64_t clips = told[0].input + told[1].input;
    CHECK(clips <= frames);
    CHECK(clips >= frames - 64);
    CHECK(rigs.rigs()[0].rig->inputClips() > 0);
    CHECK(rigs.rigs()[1].rig->inputClips() > 0);
}
