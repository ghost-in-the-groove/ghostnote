// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/audio/offline_renderer.hpp>
#include <ghostnote/audio/player.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/audio/sound_bank.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/song.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>
#include <vector>
namespace core = ghostnote::core;
namespace audio = ghostnote::audio;
TEST_CASE("Percussion: drum group pan and mute affect the rendered channels",
          "[audio][percussion]") {
    core::DrumKit kit;
    kit.levels[static_cast<std::size_t>(core::DrumGroup::Snare)].mute = true;
    kit.levels[static_cast<std::size_t>(core::DrumGroup::Kick)].pan = 100;
    const core::Instrument instrument{.kind = core::InstrumentKind::Percussion,
                                      .kit = core::SharedOptional<core::DrumKit>(kit)};
    auto sound = audio::builtinBank()->sound(instrument, 44100);
    REQUIRE(sound->stereo());
    sound->noteOn({38, 100});
    CHECK(sound->activeVoices() == 0);
    sound->noteOn({36, 100});
    std::array<float, 256> left{}, right{};
    sound->renderStereo(left, right);
    CHECK(std::ranges::all_of(left, [](float x) { return x == 0.0f; }));
    CHECK(std::ranges::any_of(right, [](float x) { return x != 0.0f; }));
}
TEST_CASE("Percussion: preview a stroke on a stopped player without advancing transport",
          "[audio][percussion]") {
    audio::Player player(44100);
    player.previewDrum(92, false);
    std::array<float, 256> left{}, right{};
    player.render(left, right);
    CHECK(player.wasActive());
    CHECK_FALSE(player.isPlaying());
    CHECK(std::ranges::any_of(left, [](float x) { return x != 0.0f; }));
    CHECK(left == right);
}
TEST_CASE("Percussion: a stroke previewed on a stopped player follows the master fader's law",
          "[audio][percussion]") {
    const auto peak = [](double volume) {
        audio::Player player(44100);
        player.setMasterVolume(volume);
        player.previewDrum(38, false);
        std::array<float, 4096> left{}, right{};
        player.render(left, right);
        return std::ranges::max(left, {}, [](float x) { return std::abs(x); });
    };
    const double full = std::abs(static_cast<double>(peak(1.0)));
    REQUIRE(full > 0.0);
    // Half way up, a quarter of the level, as the song's (core::faderGain()).
    CHECK(std::abs(static_cast<double>(peak(0.5))) / full == Catch::Approx(0.25).epsilon(0.001));
}
TEST_CASE("Percussion: a closed or pedal hi-hat stops the open one on the built-in bank",
          "[audio][percussion]") {
    const core::Instrument instrument{.kind = core::InstrumentKind::Percussion};
    const auto ringing = [&](std::initializer_list<int> strokes) {
        auto sound = audio::builtinBank()->sound(instrument, 44100);
        for (const int id : strokes) {
            sound->noteOn({id, 100});
        }
        std::array<float, 256> left{}, right{};
        for (int block = 0; block < 50; ++block) { // 0.29 s
            sound->renderStereo(left, right);
        }
        return sound->activeVoices();
    };
    CHECK(ringing({46}) > 0); // the open hat alone outlasts the others
    CHECK(ringing({46, 42}) == 0);
    CHECK(ringing({46, 44}) == 0);
    CHECK(ringing({46, 80}) > 0); // a triangle's mute does not stop a hat
}

TEST_CASE("A track in mono has its two sides made one, as loud, and its pan places it",
          "[audio][mix]") {
    core::DrumKit kit;
    kit.levels[static_cast<std::size_t>(core::DrumGroup::Kick)].pan = 100;
    core::Song song;
    song.addTrack(core::Track(
        "Kit",
        {.kind = core::InstrumentKind::Percussion, .kit = core::SharedOptional<core::DrumKit>(kit)},
        {core::Staff(core::Clef::Percussion)}));
    song.appendMeasures(1);
    song.track(0).staff(0).measure(0).voices[0].beats = {
        core::Beat{.notes = {core::Note{.pitch = core::Pitch::fromMidi(36)}}}};
    const auto play = [&song](core::TrackMix mix) {
        song.track(0).setMix(mix);
        const audio::Sequence sequence(song);
        const auto both =
            audio::OfflineRenderer(song, sequence, {.sampleRate = 48000, .tail = 0}).renderRest();
        const std::size_t n = both.size() / 2;
        std::pair<std::vector<float>, std::vector<float>> sides;
        for (std::size_t i = 0; i < n; ++i) {
            sides.first.push_back(both[2 * i]);
            sides.second.push_back(both[(2 * i) + 1]);
        }
        return sides;
    };
    const auto peak = [](const std::vector<float>& side) {
        float most = 0.0f;
        for (const float v : side) {
            most = std::max(most, std::abs(v));
        }
        return static_cast<double>(most);
    };
    const auto [left, right] = play({});
    REQUIRE(peak(right) > 0.0);
    CHECK(peak(left) == 0.0);
    const auto [one, other] = play({.mono = true});
    CHECK(one == other);
    CHECK(peak(one) == Catch::Approx(peak(right) / 2.0).epsilon(0.01));
    // A balance leaves nothing of it on the left; a pan takes all of it there.
    CHECK(peak(play({.pan = -1.0}).first) == 0.0);
    const auto [there, gone] = play({.pan = -1.0, .mono = true});
    CHECK(peak(there) > peak(one));
    CHECK(peak(gone) == 0.0);

    // Playback turns to it while it plays, with nothing loaded again.
    song.track(0).setMix({});
    audio::Player player(48000);
    player.load(song, audio::Sequence(song));
    player.play();
    std::array<float, 512> l{}, r{};
    player.render(l, r);
    REQUIRE(std::ranges::any_of(r, [](float x) { return x != 0.0f; }));
    CHECK(std::ranges::all_of(l, [](float x) { return x == 0.0f; }));
    song.track(0).setMix({.mono = true});
    player.updateMix(song);
    player.render(l, r); // on its way
    CHECK(l != r);
    player.render(l, r);
    CHECK(l == r);
    CHECK(std::ranges::any_of(l, [](float x) { return x != 0.0f; }));
}
TEST_CASE("A track has two sides to hear by its sound or by its rig", "[audio][mix]") {
    const auto bank = audio::builtinBank();
    core::Song song;
    song.addTrack(
        core::Track("Guitar", {.kind = core::InstrumentKind::Fretted, .midiProgram = 27},
                    {core::Staff(core::Clef::Treble8vb, core::Tuning::preset("guitar"))}));
    CHECK_FALSE(audio::soundsInStereo(*bank, song.track(0)));
    core::Rig rig{.id = 1, .name = "Rig"};
    rig.blocks.push_back(
        {.id = rig.nextBlock++, .effect = core::Effect::of(core::EffectKind::Overdrive)});
    song.setRigs(0, {rig});
    CHECK_FALSE(audio::soundsInStereo(*bank, song.track(0)));
    rig.blocks.push_back(
        {.id = rig.nextBlock++, .effect = core::Effect::of(core::EffectKind::Chorus)});
    song.setRigs(0, {rig});
    CHECK(audio::soundsInStereo(*bank, song.track(0)));
}
