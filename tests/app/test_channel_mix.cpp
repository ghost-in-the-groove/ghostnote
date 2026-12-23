// SPDX-License-Identifier: AGPL-3.0-or-later
// The mix of a channel as a hand changes it: one gesture, its channel, its
// linked tracks and its one undo step, without a window.
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/song.hpp>

#include "channel_mix.hpp"
#include "effect_chain_editor.hpp"
#include "songs_to_edit.hpp"
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>

using Catch::Approx;
using ghostnote::app::ChannelMix;
using ghostnote::app::testing::SongToEdit;

namespace {

/// A hand on track 0 of band.gp, and how often the controls were told to let go.
struct Hand {
    SongToEdit song{"band.gp"};
    ghostnote::app::ScoreDocument& score = song.score;
    ChannelMix hand;
    int rebounds = 0;

    Hand() {
        hand.setDocument(&score);
        hand.setChannel(0);
        QObject::connect(&hand, &ChannelMix::rebound, [this] { ++rebounds; });
    }
    [[nodiscard]] ghostnote::core::TrackMix mix(std::size_t track) const {
        return score.song()->track(track).mix();
    }
    [[nodiscard]] ghostnote::core::TrackMix heard(std::size_t track) const {
        return score.previewMixes()[track];
    }
};

} // namespace

TEST_CASE("Channel mix: a gesture carries the linked tracks and is one undo step",
          "[app][effects][mix]") {
    Hand test;
    const auto first = test.mix(0);
    const auto second = test.mix(1);
    test.hand.setLinked({0, 1, 1, -1, 999});
    test.hand.preview(QStringLiteral("volume"), 0.25);
    CHECK(test.heard(0).volume == 0.25);
    CHECK(test.heard(1).volume ==
          Approx(std::clamp(second.volume + (0.25 - first.volume), 0.0, 1.0)));
    CHECK(test.mix(0) == first);

    test.hand.commit(QStringLiteral("volume"), 0.25);
    CHECK(test.mix(0).volume == 0.25);
    CHECK(test.mix(1).volume ==
          Approx(std::clamp(second.volume + (0.25 - first.volume), 0.0, 1.0)));
    test.score.undo();
    CHECK(test.mix(0) == first);
    CHECK(test.mix(1) == second);

    test.hand.toggle(QStringLiteral("mute"));
    CHECK(test.mix(0).mute != first.mute);
    CHECK(test.mix(1).mute != first.mute);
    test.score.undo();
    CHECK(test.mix(0) == first);
}

TEST_CASE("Channel mix: values are held to their ranges", "[app][effects][mix]") {
    Hand test;
    test.hand.commit(QStringLiteral("volume"), 7.0);
    CHECK(test.mix(0).volume == 1.0);
    test.hand.commit(QStringLiteral("pan"), -7.0);
    CHECK(test.mix(0).pan == -1.0);
    test.hand.commit(QStringLiteral("reverb"), 7.0);
    CHECK(test.score.song()->track(0).sends().reverb == 1.0);
}

TEST_CASE("Channel mix: a gesture never edits the channel it did not start on",
          "[app][effects][mix]") {
    Hand test;
    const auto first = test.mix(0);
    const auto second = test.mix(1);
    test.hand.preview(QStringLiteral("volume"), 0.1);
    test.hand.setChannel(1);
    CHECK(test.rebounds == 1);
    CHECK(test.heard(0).volume == first.volume);
    test.hand.cancel();
    CHECK(test.mix(0) == first);
    CHECK(test.mix(1) == second);
}

TEST_CASE("Channel mix: a removed track drops the gesture", "[app][effects][mix]") {
    Hand test;
    test.hand.preview(QStringLiteral("pan"), 0.7);
    test.score.removeTrack(1);
    REQUIRE(test.song.laidOut());
    CHECK(test.rebounds == 1);
}

TEST_CASE("Channel mix: a gesture back at its start keeps nothing and takes back what was heard",
          "[app][effects][mix]") {
    Hand test;
    const auto first = test.mix(0);
    test.hand.preview(QStringLiteral("volume"), 0.1);
    test.hand.commit(QStringLiteral("volume"), first.volume);
    CHECK_FALSE(test.score.modified());
    CHECK(test.heard(0).volume == first.volume);
}

TEST_CASE("Channel mix: a return's gain is kept in the song", "[app][effects][mix]") {
    Hand test;
    test.hand.setChannel(ChannelMix::kReverbReturn);
    const double old = test.hand.returnGain(ChannelMix::kReverbReturn);
    test.hand.commit(QStringLiteral("volume"), 0.5); // a return has no track's fader
    CHECK_FALSE(test.score.modified());
    test.hand.commit(QStringLiteral("gain"), -9.0);
    CHECK(test.hand.returnGain(ChannelMix::kReverbReturn) == -9.0);
    test.score.undo();
    CHECK(test.hand.returnGain(ChannelMix::kReverbReturn) == old);
}

TEST_CASE("Channel mix: each fader's law", "[app][effects][mix]") {
    // 0 dB stands at 80 % on a track, at the top on the master (ADR-0020).
    CHECK(ChannelMix::position(0, 0.0) == ghostnote::core::TrackMix::kDefaultVolume);
    CHECK(ChannelMix::position(ChannelMix::kMaster, 0.0) == 1.0);
    CHECK(ChannelMix::decibels(0, 0.4) == Approx(-12.041).margin(0.001));
    CHECK(std::isinf(ChannelMix::decibels(0, 0.0)));
    // A return's fader is its Utility's range, in dB.
    CHECK(ChannelMix::decibels(ChannelMix::kDelayReturn, 0.0) == -48.0);
    CHECK(ChannelMix::decibels(ChannelMix::kDelayReturn, 1.0) == 24.0);
    CHECK(ChannelMix::position(ChannelMix::kDelayReturn, -12.0) == Approx(0.5));
}

TEST_CASE("Channel mix: a return's fader keeps its level and its utility wherever it stands",
          "[app][effects][mix]") {
    using ghostnote::core::EffectKind;
    constexpr std::size_t kGain = ghostnote::core::UtilityParameter::kGain;
    Hand test;
    test.hand.setChannel(ChannelMix::kReverbReturn);
    const auto chain = [&] {
        return test.score.song()->effects(
            ghostnote::core::ChainPlace::ofBus(ghostnote::core::Bus::Reverb));
    };
    const std::size_t before = chain().size();
    test.hand.commit(QStringLiteral("gain"), -18.5);
    REQUIRE(chain().size() == before + 1);

    ghostnote::app::EffectChainEditor editor;
    editor.setDocument(&test.score);
    editor.setChain(QStringLiteral("reverb"));
    REQUIRE(editor.add(QStringLiteral("limiter")));
    CHECK(test.hand.returnGain(ChannelMix::kReverbReturn) == -18.5);
    test.hand.commit(QStringLiteral("gain"), -7.0);
    CHECK(test.hand.returnGain(ChannelMix::kReverbReturn) == -7.0);
    REQUIRE(chain().size() == before + 2);
    CHECK(chain()[before].kind == EffectKind::Utility);
    CHECK(chain()[before].values[kGain] == -7.0);

    // A utility of the player's is heard in the level and never written.
    REQUIRE(editor.add(QStringLiteral("utility")));
    const int theirs = editor.current();
    editor.setValue(theirs, QStringLiteral("gain"), -6.0);
    CHECK(test.hand.returnGain(ChannelMix::kReverbReturn) == -13.0);
    test.hand.commit(QStringLiteral("gain"), -10.0);
    CHECK(test.hand.returnGain(ChannelMix::kReverbReturn) == -10.0);
    CHECK(chain()[before].values[kGain] == -4.0);
    CHECK(chain().back().values[kGain] == -6.0);
}

TEST_CASE("Channel mix: a return with two utilities and no fader reads as it sounds",
          "[app][effects][mix]") {
    Hand test;
    ghostnote::app::EffectChainEditor editor;
    editor.setDocument(&test.score);
    editor.setChain(QStringLiteral("delay"));
    REQUIRE(editor.add(QStringLiteral("utility")));
    editor.setValue(editor.current(), QStringLiteral("gain"), -18.0);
    REQUIRE(editor.add(QStringLiteral("utility")));
    editor.setValue(editor.current(), QStringLiteral("gain"), -7.0);
    CHECK(test.hand.returnGain(ChannelMix::kDelayReturn) == -25.0);
}
