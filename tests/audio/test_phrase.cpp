// SPDX-License-Identifier: AGPL-3.0-or-later
// A phrase rendered beforehand and played by a stopped player (ADR-0478).
#include <ghostnote/audio/player.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <vector>

using ghostnote::audio::Player;

namespace {

using Block = std::array<float, 256>;

// `frames` frames of 0.5 on the left and -0.25 on the right.
std::vector<float> steady(std::size_t frames) {
    std::vector<float> phrase(2 * frames, 0.5F);
    for (std::size_t i = 1; i < phrase.size(); i += 2) {
        phrase[i] = -0.25F;
    }
    return phrase;
}

} // namespace

TEST_CASE("Phrase: a stopped player plays it once and does not move", "[audio][realtime]") {
    Player player(48000);
    CHECK_FALSE(player.isPhrasePlaying());
    player.playPhrase(steady(300));
    CHECK(player.isPhrasePlaying());
    Block left{};
    Block right{};
    player.render(left, right);
    CHECK(player.wasActive());
    CHECK(std::ranges::all_of(left, [](float x) { return x == 0.5F; }));
    CHECK(std::ranges::all_of(right, [](float x) { return x == -0.25F; }));
    CHECK_FALSE(player.isPlaying());
    CHECK(player.position() == 0.0);

    // Its end falls to nothing without a step, then the player is silent.
    left = {};
    right = {};
    player.render(left, right);
    CHECK(left[43] == 0.5F);
    for (std::size_t i = 1; i < left.size(); ++i) {
        CHECK(std::abs(left[i] - left[i - 1]) < 0.02F);
    }
    for (int block = 0; block < 4; ++block) {
        left = {};
        right = {};
        player.render(left, right);
    }
    CHECK(std::ranges::all_of(left, [](float x) { return x == 0.0F; }));
    CHECK_FALSE(player.wasActive());
    CHECK_FALSE(player.isPhrasePlaying());
}

TEST_CASE("Phrase: the last one asked for is the one heard", "[audio][realtime]") {
    Player player(48000);
    Block left{};
    Block right{};
    player.playPhrase(steady(4800));
    player.render(left, right);
    player.playPhrase(std::vector<float>(2 * 512, 0.125F));
    left = {};
    right = {};
    player.render(left, right);
    CHECK(left.back() == 0.125F);
    // An empty one ends it.
    player.playPhrase({});
    for (int block = 0; block < 4; ++block) {
        left = {};
        right = {};
        player.render(left, right);
    }
    CHECK(left.back() == 0.0F);
    CHECK_FALSE(player.isPhrasePlaying());
}

TEST_CASE("Phrase: the master volume holds for it", "[audio][realtime]") {
    Player player(48000);
    player.setMasterVolume(0.0);
    player.playPhrase(steady(256));
    Block left{};
    Block right{};
    player.render(left, right);
    CHECK(std::ranges::all_of(left, [](float x) { return x == 0.0F; }));
}
