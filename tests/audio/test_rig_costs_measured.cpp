// SPDX-License-Identifier: AGPL-3.0-or-later
// A rig's blocks timed on the audio thread while it is measured (ADR-0410,
// section 12): the flag, the readings through their ring, what a player
// keeps across loads.
#include <ghostnote/audio/player.hpp>
#include <ghostnote/audio/rig.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstddef>
#include <span>
#include <vector>

using ghostnote::audio::MeasuredRig;
using ghostnote::audio::Player;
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
using ghostnote::core::Song;
using ghostnote::core::Staff;
using ghostnote::core::Track;
using AudioRig = ghostnote::audio::Rig;
using CoreRig = ghostnote::core::Rig;

namespace {

constexpr double kRate = 48000.0;

CoreRig rigOf(std::initializer_list<EffectKind> kinds) {
    CoreRig rig{.id = 1, .name = "Rig"};
    for (const EffectKind kind : kinds) {
        rig.blocks.push_back({.id = rig.nextBlock++, .effect = Effect::of(kind)});
    }
    return rig;
}

// Runs `seconds` of sound through `rig` in blocks of 128 frames.
void run(AudioRig& rig, double seconds) {
    std::vector<float> left(128);
    std::vector<float> right(128);
    const auto blocks = static_cast<std::size_t>(seconds * kRate / 128.0);
    for (std::size_t b = 0; b < blocks; ++b) {
        for (std::size_t i = 0; i < left.size(); ++i) {
            left[i] = 0.3f * std::sin(static_cast<float>((b * 128) + i) * 0.03f);
        }
        rig.process(left, right);
    }
}

Song guitar() {
    Song s;
    s.addTrack(
        Track("Guitar", Instrument{.kind = InstrumentKind::Fretted, .midiProgram = 29}, {Staff{}}));
    s.appendMeasures(2);
    for (std::size_t m = 0; m < 2; ++m) {
        Beat chord{.duration = Duration(NoteValue::Whole)};
        for (const int key : {40, 47, 52}) {
            chord.notes.push_back(Note{.pitch = Pitch::fromMidi(key)});
        }
        s.track(0).staff(0).measure(m).voices[0].beats = {chord};
    }
    return s;
}

void play(Player& player, double seconds) {
    std::vector<float> left(256);
    std::vector<float> right(256);
    for (std::size_t done = 0; static_cast<double>(done) < seconds * kRate; done += 256) {
        player.render(left, right);
    }
}

} // namespace

TEST_CASE("Rig costs: timed only while measured, read through a ring", "[audio][rig][costs]") {
    AudioRig rig(rigOf({EffectKind::Compressor, EffectKind::Reverb, EffectKind::Utility}), kRate,
                 false);
    CHECK_FALSE(rig.measuring());
    run(rig, 0.5);
    // Never measured: no reading, its blocks named all the same.
    MeasuredRig costs = rig.takeCosts();
    CHECK(costs.frames == 0);
    REQUIRE(costs.blocks.size() == 3);
    CHECK(costs.blocks[1].id == 2);
    CHECK(costs.blocks[1].kind == EffectKind::Reverb);

    rig.measure(true);
    CHECK(rig.measuring());
    run(rig, 1.0);
    costs = rig.takeCosts();
    // Readings of about 50 ms of frames: all but the last one's.
    CHECK(costs.frames >= 45000);
    CHECK(costs.frames <= 48000);
    CHECK(costs.dropped == 0);
    // A share has no upper bound here: a sanitizer or a slow runner can take
    // longer than the audio lasts, and the share then rises past 1.
    for (const auto& block : costs.blocks) {
        CHECK(std::isfinite(block.share));
        CHECK(block.share >= 0.0);
    }
    CHECK(costs.blocks[1].seconds > 0.0); // a reverb always takes some time
    CHECK(costs.blocks[1].share > costs.blocks[2].share);
    // Read once: nothing more until it runs again.
    CHECK(rig.takeCosts().frames == 0);

    // Off: nothing timed; on again, timed anew.
    rig.measure(false);
    run(rig, 0.5);
    CHECK(rig.takeCosts().frames == 0);
    rig.measure(true);
    run(rig, 0.2);
    CHECK(rig.takeCosts().frames > 0);
}

TEST_CASE("Rig costs: readings not taken for too long are dropped and counted",
          "[audio][rig][costs]") {
    AudioRig rig(rigOf({EffectKind::Utility}), kRate, false);
    rig.measure(true);
    run(rig, 6.0); // more than the ring holds, unread
    const MeasuredRig costs = rig.takeCosts();
    CHECK(costs.dropped > 0);
    CHECK(costs.frames > 0);
    CHECK(costs.frames < static_cast<std::uint64_t>(6.0 * kRate));
}

TEST_CASE("Rig costs: a player times the rig it is told to, across loads",
          "[audio][rig][costs][player]") {
    Song s = guitar();
    s.setRigs(0, {rigOf({EffectKind::Overdrive, EffectKind::Amp, EffectKind::Reverb})});
    Player player(kRate, 512);
    player.measureRig(0, 1, true);
    player.load(s, Sequence(s));
    player.play();
    play(player, 1.0);
    MeasuredRig costs = player.rigCosts(0, 1);
    CHECK(costs.frames > 40000);
    REQUIRE(costs.blocks.size() == 3);
    CHECK(costs.blocks[1].kind == EffectKind::Amp);
    CHECK(costs.blocks[1].seconds > 0.0);
    // Another rig, or a track without one: nothing.
    CHECK(player.rigCosts(0, 2).blocks.empty());
    CHECK(player.rigCosts(3, 1).blocks.empty());

    // A change of structure makes the rig anew: still timed.
    CoreRig more = s.track(0).rigs().front();
    more.blocks.push_back({.id = more.nextBlock++, .effect = Effect::of(EffectKind::Utility)});
    s.setRigs(0, {more});
    player.load(s, Sequence(s));
    play(player, 0.5);
    costs = player.rigCosts(0, 1);
    CHECK(costs.frames > 0);
    CHECK(costs.blocks.size() == 4);

    // Off: no more readings.
    player.measureRig(0, 1, false);
    static_cast<void>(player.rigCosts(0, 1));
    play(player, 0.5);
    CHECK(player.rigCosts(0, 1).frames == 0);
}
