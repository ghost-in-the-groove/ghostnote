// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/audio/player.hpp>
#include <ghostnote/audio/sound_bank.hpp>
#include <ghostnote/core/instrument.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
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
