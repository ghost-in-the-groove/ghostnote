// SPDX-License-Identifier: AGPL-3.0-or-later
// Macros and snapshots of a rig as they are played (ADR-0410, section 2;
// ADR-0434): the sequencer works them out into ADR-0342 lanes per block, so
// that the audio thread learns nothing new. A macro moved by a lane goes
// through its targets' ranges; a change of snapshot within the rig in force
// resets nothing, its values gliding over the grid's 256 frames and its
// switches crossfading over 64; render equals playback however the frames
// are cut; a seek or a loop lands in the snapshot in force there.
#include <ghostnote/audio/offline_renderer.hpp>
#include <ghostnote/audio/player.hpp>
#include <ghostnote/audio/rig.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>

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
constexpr std::size_t kGain = core::UtilityParameter::kGain;

// An organ through `measures` measures of 4/4, a whole note C4 in each.
Song organ(std::size_t measures) {
    Song s;
    s.addTrack(core::Track(
        "Organ", core::Instrument{.kind = core::InstrumentKind::Keyboard, .midiProgram = 16},
        {core::Staff{}}));
    s.appendMeasures(measures);
    for (std::size_t m = 0; m < measures; ++m) {
        s.track(0).staff(0).measure(m).voices[0].beats = {Beat{
            .duration = Duration(NoteValue::Whole), .notes = {Note{.pitch = Pitch::fromMidi(60)}}}};
    }
    return s;
}

Effect gain(double db) {
    Effect effect = Effect::of(EffectKind::Utility);
    effect.values[kGain] = db;
    return effect;
}

// A room whose tail rings on for seconds.
Effect room() {
    Effect effect = Effect::of(EffectKind::Reverb);
    effect.values[core::ReverbParameter::kDecay] = 3.0;
    effect.values[core::ReverbParameter::kMix] = 60.0;
    return effect;
}

CoreRig rigOf(core::RigId id, std::vector<Effect> effects) {
    CoreRig rig{.id = id, .name = std::format("Rig {}", id)};
    for (Effect& effect : effects) {
        rig.blocks.push_back(RigBlock{.id = rig.nextBlock++, .effect = std::move(effect)});
    }
    core::checkRig(rig);
    return rig;
}

std::vector<float> rendered(const Song& s) {
    const Sequence sequence(s);
    OfflineRenderer renderer(s, sequence, RenderOptions{.sampleRate = kRate, .tail = 0.5});
    return renderer.renderRest();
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

std::int64_t frameAt(const Song& s, std::size_t measure, double fraction) {
    const auto seconds = Sequence(s).secondsAt(measure, fraction);
    REQUIRE(seconds.has_value());
    return std::llround(*seconds * kRate);
}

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

double peak(const std::vector<float>& x, std::int64_t from, std::size_t count) {
    double most = 0.0;
    for (std::size_t i = 0; i < count; ++i) {
        most = std::max(most, std::abs(static_cast<double>(x[static_cast<std::size_t>(from) + i])));
    }
    return most;
}

double largestDifference(std::span<const float> a, std::span<const float> b) {
    double most = 0.0;
    for (std::size_t i = 0; i < std::min(a.size(), b.size()); ++i) {
        most = std::max(most, std::abs(static_cast<double>(a[i]) - static_cast<double>(b[i])));
    }
    return most;
}

core::MacroTarget range(core::RigBlockId block, std::size_t parameter, double from, double to) {
    return {.block = block, .parameter = parameter, .from = from, .to = to};
}

// Rig 1: a gain at 0 dB and a room (unless `dry`), with macro 0 driving the
// gain from -12 dB (at 0) to 0 dB (at 1), the macro standing at `value`.
CoreRig levelRig(double value, bool dry = false) {
    CoreRig rig = dry ? rigOf(1, {gain(0.0)}) : rigOf(1, {gain(0.0), room()});
    rig.macros = {
        {.slot = 0, .name = "Level", .value = value, .targets = {range(1, kGain, -12.0, 0.0)}}};
    core::checkRig(rig);
    return rig;
}

} // namespace

TEST_CASE("rig motion: a rig that stands still has no lane", "[audio][rig][macros]") {
    Song s = organ(3);
    s.setRigs(0, {rigOf(1, {gain(-3.0), room()})});
    CHECK(Sequence(s).rigMotion(0, 1).empty());
    // A macro with no lane and no snapshot is the rig's value: nothing moves.
    s.setRigs(0, {levelRig(0.5)});
    CHECK(Sequence(s).rigMotion(0, 1).empty());
    CHECK(Sequence(s).rigMotion(5, 1).empty());
    CHECK(Sequence(s).rigMotion(0, 9).empty());
}

TEST_CASE("rig motion: a macro's lane goes through each target's range", "[audio][rig][macros]") {
    Song s = organ(4);
    CoreRig rig = levelRig(0.0);
    rig.macros[0].targets.push_back(range(2, core::ReverbParameter::kMix, 100.0, 0.0)); // inverted
    rig.macros[0].changes = {
        {.measure = 1, .offset = {}, .parameter = 0, .value = 0.5, .gradual = true},
        {.measure = 2, .offset = {}, .parameter = 0, .value = 1.0}};
    s.setRigs(0, {rig});
    const Sequence sequence(s);
    const std::span<const audio::RigMotionLane> lanes = sequence.rigMotion(0, 1);
    REQUIRE(lanes.size() == 2);
    const double one = *sequence.secondsAt(1, 0.0);
    const double two = *sequence.secondsAt(2, 0.0);
    CHECK(lanes[0].block == 1);
    CHECK(lanes[0].parameter == kGain);
    CHECK(lanes[0].points ==
          std::vector<audio::MixPoint>{{.time = 0.0, .value = -12.0},
                                       {.time = one, .value = -6.0, .gradual = true},
                                       {.time = two, .value = 0.0}});
    CHECK(lanes[1].block == 2);
    CHECK(lanes[1].parameter == core::ReverbParameter::kMix);
    CHECK(lanes[1].points ==
          std::vector<audio::MixPoint>{{.time = 0.0, .value = 100.0},
                                       {.time = one, .value = 50.0, .gradual = true},
                                       {.time = two, .value = 0.0}});
}

TEST_CASE("rig motion: a snapshot's values are steps where its change plays",
          "[audio][rig][macros]") {
    Song s = organ(4);
    CoreRig rig = rigOf(1, {gain(0.0), gain(-1.0)});
    rig.snapshots = {{.slot = 2,
                      .name = "Quiet",
                      .values = {{.block = 2, .parameter = kGain, .value = -9.0}},
                      .switches = {{.block = 1, .bypassed = true}}}};
    s.setRigs(0, {rig});
    s.setRigChanges(0, {RigChange{.measure = 1, .offset = Fraction(1, 2), .rig = 1, .snapshot = 2},
                        RigChange{.measure = 3, .rig = 1}});
    const Sequence sequence(s);
    const std::span<const audio::RigMotionLane> lanes = sequence.rigMotion(0, 1);
    REQUIRE(lanes.size() == 2);
    const double at = *sequence.secondsAt(1, 0.5);
    const double back = *sequence.secondsAt(3, 0.0);
    CHECK(lanes[0] == audio::RigMotionLane{.block = 1,
                                           .parameter = audio::kBypassLane,
                                           .points = {{.time = 0.0, .value = 0.0},
                                                      {.time = at, .value = 1.0},
                                                      {.time = back, .value = 0.0}}});
    CHECK(lanes[1] == audio::RigMotionLane{.block = 2,
                                           .parameter = kGain,
                                           .points = {{.time = 0.0, .value = -1.0},
                                                      {.time = at, .value = -9.0},
                                                      {.time = back, .value = -1.0}}});
    // The track plays rig 1 all through: its lane into it stays at 1.
    CHECK(sequence.rigLanes(0).size() == 1);
}

TEST_CASE("rig motion: the snapshot in force is that of the last change to the rig",
          "[audio][rig][macros]") {
    Song s = organ(5);
    CoreRig first = rigOf(1, {gain(0.0)});
    first.snapshots = {
        {.slot = 0, .name = "Down", .values = {{.block = 1, .parameter = kGain, .value = -6.0}}}};
    s.setRigs(0, {first, rigOf(2, {gain(0.0)})});
    // Down in measure 1, off to rig 2 in measure 2 (rig 1 rings on in its
    // snapshot), back to rig 1 with none in measure 4.
    s.setRigChanges(0, {RigChange{.measure = 1, .rig = 1, .snapshot = 0},
                        RigChange{.measure = 2, .rig = 2}, RigChange{.measure = 4, .rig = 1}});
    const Sequence sequence(s);
    const std::span<const audio::RigMotionLane> lanes = sequence.rigMotion(0, 1);
    REQUIRE(lanes.size() == 1);
    CHECK(lanes[0].points ==
          std::vector<audio::MixPoint>{{.time = 0.0, .value = 0.0},
                                       {.time = *sequence.secondsAt(1, 0.0), .value = -6.0},
                                       {.time = *sequence.secondsAt(4, 0.0), .value = 0.0}});
    CHECK(sequence.rigMotion(0, 2).empty());
}

TEST_CASE("rig macros: a macro alone is the rig's value at the macro's", "[audio][rig][macros]") {
    Song driven = organ(3);
    driven.setRigs(0, {levelRig(0.5)}); // -6 dB
    Song fixed = organ(3);
    CoreRig plain = rigOf(1, {gain(-6.0), room()});
    fixed.setRigs(0, {plain});
    const std::vector<float> a = rendered(driven);
    const std::vector<float> b = rendered(fixed);
    REQUIRE(a.size() == b.size());
    REQUIRE(std::ranges::any_of(a, [](float x) { return x != 0.0f; }));
    CHECK(largestDifference(a, b) == 0.0);
}

TEST_CASE("rig macros: a macro moved by a lane plays as the parameter moved by its own",
          "[audio][rig][macros]") {
    Song byMacro = organ(3);
    CoreRig macro = levelRig(0.0, true);
    macro.macros[0].changes = {
        {.measure = 1, .offset = Fraction(1, 2), .parameter = 0, .value = 1.0}};
    byMacro.setRigs(0, {macro});
    // The same by the block's own lane: -12 dB, then 0 dB.
    Song byLane = organ(3);
    CoreRig own = rigOf(1, {gain(-12.0)});
    own.blocks[0].effect.changes = {
        {.measure = 1, .offset = Fraction(1, 2), .parameter = kGain, .value = 0.0}};
    byLane.setRigs(0, {own});
    const std::vector<float> a = rendered(byMacro);
    const std::vector<float> b = rendered(byLane);
    REQUIRE(a.size() == b.size());
    CHECK(largestDifference(a, b) == 0.0);
    // And it is heard: 12 dB louder after the change.
    const std::int64_t change = frameAt(byMacro, 1, 0.5);
    const std::vector<float> left = leftOf(a);
    const double before = peak(left, change - 9600, 4800);
    const double after = peak(left, change + 9600, 4800);
    REQUIRE(before > 0.0);
    CHECK(20.0 * std::log10(after / before) == Catch::Approx(12.0).margin(1.5));
}

TEST_CASE("rig snapshots: a change of snapshot resets nothing", "[audio][rig][macros]") {
    // A snapshot that turns a gain 12 dB down, a room's tail ringing on: the
    // same samples as the gain's own change, which touches nothing else.
    Song with = organ(3);
    CoreRig rig = rigOf(1, {gain(0.0), room()});
    rig.snapshots = {
        {.slot = 0, .name = "Down", .values = {{.block = 1, .parameter = kGain, .value = -12.0}}}};
    with.setRigs(0, {rig});
    with.setRigChanges(
        0, {RigChange{.measure = 1, .offset = Fraction(1, 2), .rig = 1, .snapshot = 0}});
    Song lane = organ(3);
    CoreRig own = rigOf(1, {gain(0.0), room()});
    own.blocks[0].effect.changes = {
        {.measure = 1, .offset = Fraction(1, 2), .parameter = kGain, .value = -12.0}};
    lane.setRigs(0, {own});
    const std::vector<float> got = rendered(with);
    REQUIRE(std::ranges::any_of(got, [](float x) { return x != 0.0f; }));
    CHECK(largestDifference(got, rendered(lane)) == 0.0);
    // And it is a change: the rig as it stands plays differently.
    with.setRigChanges(0, {});
    CHECK(largestDifference(got, rendered(with)) > 1e-3);
}

TEST_CASE("rig snapshots: a change of snapshot glides without a click", "[audio][rig][macros]") {
    // A gain 12 dB down: no sample steps by more than the sound does on its
    // own, since the gain moves over 256 frames, never at once (cut over, it
    // would step by three quarters of the peak).
    Song with = organ(3);
    CoreRig rig = rigOf(1, {gain(0.0)});
    rig.snapshots = {
        {.slot = 0, .name = "Down", .values = {{.block = 1, .parameter = kGain, .value = -12.0}}}};
    with.setRigs(0, {rig});
    with.setRigChanges(
        0, {RigChange{.measure = 1, .offset = Fraction(1, 2), .rig = 1, .snapshot = 0}});
    const std::vector<float> left = leftOf(rendered(with));
    const std::int64_t change = frameAt(with, 1, 0.5);
    const double steady = largestStep(left, change - 24000, change - 2000);
    REQUIRE(steady > 0.0);
    CHECK(largestStep(left, change - 600, change + 600) <= 1.05 * steady);
    CHECK(20.0 * std::log10(peak(left, change + 9600, 4800) / peak(left, change - 9600, 4800)) ==
          Catch::Approx(-12.0).margin(1.5));
}

TEST_CASE("rig snapshots: a switch crossfades over 64 frames without a click",
          "[audio][rig][macros]") {
    Song with = organ(3);
    CoreRig rig = rigOf(1, {gain(-12.0)});
    rig.snapshots = {{.slot = 0, .name = "Open", .switches = {{.block = 1, .bypassed = true}}}};
    with.setRigs(0, {rig});
    with.setRigChanges(
        0, {RigChange{.measure = 1, .offset = Fraction(1, 2), .rig = 1, .snapshot = 0}});
    const std::vector<float> left = leftOf(rendered(with));
    const std::int64_t change = frameAt(with, 1, 0.5);
    // Judged by the louder side, where the steps are larger.
    const double steady = largestStep(left, change + 2000, change + 24000);
    REQUIRE(steady > 0.0);
    CHECK(largestStep(left, change - 600, change + 600) <= 1.05 * steady);
    // Bypassed it is the sound as it comes: 12 dB louder.
    CHECK(20.0 * std::log10(peak(left, change + 9600, 4800) / peak(left, change - 9600, 4800)) ==
          Catch::Approx(12.0).margin(1.5));
}

TEST_CASE("rig snapshots: playback plays what the render does, however the frames are cut",
          "[audio][rig][macros][player]") {
    Song s = organ(4);
    CoreRig rig = levelRig(0.25);
    rig.macros[0].changes = {
        {.measure = 1, .offset = Fraction(1, 4), .parameter = 0, .value = 1.0, .gradual = true},
        {.measure = 2, .offset = {}, .parameter = 0, .value = 0.0}};
    rig.blocks.push_back(RigBlock{.id = rig.nextBlock++, .effect = gain(-3.0)});
    rig.snapshots = {
        {.slot = 1,
         .name = "Switched",
         .values = {{.block = 3, .parameter = kGain, .value = -9.0}},
         .switches = {{.block = 3, .bypassed = true}}},
        {.slot = 2, .name = "Back", .values = {{.block = 3, .parameter = kGain, .value = -1.0}}}};
    s.setRigs(0, {rig});
    s.setRigChanges(0, {RigChange{.measure = 1, .offset = Fraction(1, 2), .rig = 1, .snapshot = 1},
                        RigChange{.measure = 2, .offset = Fraction(3, 4), .rig = 1, .snapshot = 2},
                        RigChange{.measure = 3, .rig = 1}});
    const Sequence sequence(s);
    OfflineRenderer renderer(s, sequence, RenderOptions{.sampleRate = kRate, .tail = 0.5});
    const std::vector<float> file = renderer.renderRest();
    REQUIRE(std::ranges::any_of(file, [](float x) { return x != 0.0f; }));
    const std::size_t block =
        GENERATE(std::size_t{37}, std::size_t{100}, std::size_t{441}, std::size_t{1024});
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

TEST_CASE("rig snapshots: a seek lands in the snapshot in force there",
          "[audio][rig][macros][player]") {
    CoreRig rig = rigOf(1, {gain(0.0), room()});
    rig.snapshots = {
        {.slot = 0, .name = "Down", .values = {{.block = 1, .parameter = kGain, .value = -12.0}}}};
    Song late = organ(4);
    late.setRigs(0, {rig});
    late.setRigChanges(
        0, {RigChange{.measure = 1, .offset = Fraction(1, 4), .rig = 1, .snapshot = 0}});
    // The same, in force from the start.
    Song early = late;
    early.setRigChanges(0, {RigChange{.measure = 0, .rig = 1, .snapshot = 0}});
    const double past = *Sequence(late).secondsAt(2, 0.0);
    const auto from = [&](const Song& s) {
        const Sequence sequence(s);
        Player player(kRate, 512);
        player.load(s, sequence);
        player.play();
        static_cast<void>(played(player, 4800, 512));
        player.seek(past);
        return played(player, 48000, 512);
    };
    const std::vector<float> got = from(late);
    const std::vector<float> expected = from(early);
    REQUIRE(std::ranges::any_of(expected, [](float x) { return x != 0.0f; }));
    // The room that rang before the seek is the same in both (it is not part
    // of the snapshot): what differs is only where the seek came from.
    CHECK(largestDifference(got, expected) == 0.0);
}

TEST_CASE("rig snapshots: the same samples each time round a loop across a change",
          "[audio][rig][macros]") {
    Song s = organ(4);
    CoreRig rig = levelRig(0.0);
    rig.macros[0].changes = {
        {.measure = 1, .offset = Fraction(1, 4), .parameter = 0, .value = 1.0, .gradual = true}};
    rig.snapshots = {{.slot = 0, .name = "Down", .switches = {{.block = 1, .bypassed = true}}}};
    s.setRigs(0, {rig});
    s.setRigChanges(0,
                    {RigChange{.measure = 1, .offset = Fraction(1, 2), .rig = 1, .snapshot = 0}});
    const Sequence sequence(s);
    const audio::RigLanes lanes{.motion = sequence.rigMotion(0, 1)};
    REQUIRE_FALSE(lanes.motion.empty());
    std::vector<detail::PlayedRig> rigs;
    rigs.push_back({.id = 1,
                    .rig = std::make_shared<audio::Rig>(rig, kRate, true, sequence.tempi(),
                                                        audio::kindWidth, true, nullptr, lanes)});
    detail::TrackRigs track(std::move(rigs), sequence.rigLanes(0), 0, kRate, true, 1024);
    const std::int64_t first = frameAt(s, 1, 0.0);
    const std::int64_t last = frameAt(s, 2, 0.0);
    const auto pass = [&](std::size_t block) {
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
    CHECK(once == pass(300));
    CHECK(once == pass(64));
    CHECK(once == pass(37));
}

TEST_CASE("rig macros: a rig carries only the motion it was made with", "[audio][rig][macros]") {
    Song s = organ(3);
    CoreRig rig = levelRig(0.0);
    rig.macros[0].changes = {{.measure = 1, .offset = {}, .parameter = 0, .value = 1.0}};
    s.setRigs(0, {rig});
    const Sequence sequence(s);
    const audio::RigLanes lanes{.motion = sequence.rigMotion(0, 1)};
    const audio::Rig made(rig, kRate, false, sequence.tempi(), audio::kindWidth, false, nullptr,
                          lanes);
    CHECK(made.carries(rig, false, sequence.tempi(), lanes));
    CHECK(made.fits(rig));
    // A new value for the macro before its lane begins moves the lane's first
    // point: the lanes differ, so the rig is made again.
    CoreRig other = rig;
    other.macros[0].value = 0.5;
    Song t = organ(3);
    t.setRigs(0, {other});
    const Sequence changed(t);
    CHECK_FALSE(made.carries(other, false, changed.tempi(), {.motion = changed.rigMotion(0, 1)}));
    // The rig's values alone take the update: the block's values for what no
    // lane moves.
    CoreRig tweaked = rig;
    tweaked.blocks[1].effect.values[core::ReverbParameter::kMix] = 20.0;
    CHECK(made.carries(tweaked, false, sequence.tempi(), lanes));
}
