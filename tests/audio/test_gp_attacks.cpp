// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/audio/sfz_bank.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/song.hpp>

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <map>

namespace {
using namespace ghostnote::audio;
TEST_CASE("GP attacks: alternate the pick and honour explicit strokes, bass and harmonics") {
    SfzProgram program;
    program.defaultAttack = Attack::Down;
    std::map<std::string, MonoRecording> samples;
    for (auto attack : {Attack::Down, Attack::Up, Attack::Slap, Attack::Pop, Attack::Harmonic}) {
        SfzRegion region;
        region.attack = attack;
        region.sample = std::to_string(static_cast<int>(attack));
        auto& recording = samples[region.sample];
        recording.rate = 48000;
        recording.frames.assign(2048,
                                attack == Attack::Down || attack == Attack::Slap ? 0.2f : -0.2f);
        program.regions.push_back(region);
    }
    const auto bank = SfzBank::fromSamples(std::move(program), std::move(samples), "Test");
    REQUIRE(bank);
    auto sound = (*bank)->sound({.kind = ghostnote::core::InstrumentKind::Fretted}, 48000);
    auto strike = [&](Attack a, Touch t = Touch::Normal) {
        sound->noteOn({60, 100, t, 1, a});
        std::array<float, 256> out{};
        sound->render(out);
        sound->noteOff(60);
        std::array<float, 4096> tail{};
        sound->render(tail);
        return out.back();
    };
    CHECK(strike(Attack::Auto) > 0);
    CHECK(strike(Attack::Auto) < 0);
    CHECK(strike(Attack::Up) < 0);
    CHECK(strike(Attack::Down) > 0);
    CHECK(strike(Attack::Slap) > 0);
    CHECK(strike(Attack::Pop) < 0);
    CHECK(strike(Attack::Down, Touch::Harmonic) < 0);
    sound->reset();
    CHECK(strike(Attack::Auto) > 0);
}
TEST_CASE(
    "GP attacks: a written starting stroke alternates through tremolo and follows the score") {
    namespace core = ghostnote::core;
    core::Song song;
    song.addTrack(
        core::Track("Guitar", {.kind = core::InstrumentKind::Fretted, .midiProgram = 27},
                    {core::Staff(core::Clef::Treble8vb, core::Tuning::preset("guitar"))}));
    song.appendMeasures(1);
    auto& staff = song.track(0).staff(0);
    auto& beats = staff.measure(0).voices[0].beats;
    beats.assign(4, core::Beat{.duration = core::Duration(core::NoteValue::Quarter),
                               .notes = {staff.frettedNote(3, 2)}});
    beats[0].effects.pickStroke = core::PickStroke::Up;
    beats[0].effects.tremoloPicking = core::NoteValue::Sixteenth;
    beats[1].effects.bassTechnique = core::BassTechnique::Slap;
    beats[2].effects.bassTechnique = core::BassTechnique::Pop;
    beats[3].notes[0].effects.pluck = core::Finger::Middle;
    const Sequence sequence(song);
    std::vector<Attack> heard;
    for (const auto& e : sequence.trackEvents(0)) {
        if (e.kind == EventKind::NoteOn) {
            heard.push_back(e.note.attack.type());
        }
    }
    CHECK(heard == std::vector<Attack>{Attack::Up, Attack::Down, Attack::Up, Attack::Down,
                                       Attack::Slap, Attack::Pop, Attack::Middle});
}
} // namespace
