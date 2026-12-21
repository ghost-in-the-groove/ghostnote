// SPDX-License-Identifier: AGPL-3.0-or-later
#include "effect_chain_editor.hpp"
#include "mix_console.hpp"
#include "mix_lane_item.hpp"
#include "songs_to_edit.hpp"
#include <catch2/catch_test_macros.hpp>

#include <algorithm>

TEST_CASE("Mix console writes a gesture on the selected track in one step", "[app][effects]") {
    ghostnote::app::testing::SongToEdit song("band.gp");
    auto& score = song.score;
    ghostnote::app::TimeAxis axis;
    axis.setSequence(score.sequence(), score.song());
    axis.setWidth(700);
    ghostnote::app::MixLaneView lane;
    lane.setWidth(700);
    lane.setHeight(90);
    lane.setDocument(&score);
    lane.setAxis(&axis);
    lane.setPinnedTrack(1);
    lane.setParameter(QStringLiteral("delay-send"));
    const auto before = score.song()->track(1).mixChanges();
    axis.setPosition(0.0);
    lane.capture(0.33);
    axis.setPosition(1.0);
    lane.capture(0.72);
    REQUIRE(lane.finishCapture());
    CHECK(score.song()->track(1).mixChanges() != before);
    score.undo();
    CHECK(score.song()->track(1).mixChanges() == before);
    lane.capture(0.6);
    lane.setParameter(QStringLiteral("pan"));
    CHECK_FALSE(lane.finishCapture());
    lane.setParameter(QStringLiteral("delay-send"));
    lane.capture(0.7);
    REQUIRE(lane.finishCapture());
    REQUIRE(lane.clearAutomation());
    CHECK_FALSE(lane.clearAutomation());
}

TEST_CASE("Mix console capture follows an effect id across edits and copies its curve",
          "[app][effects]") {
    ghostnote::app::testing::SongToEdit song("band.gp");
    auto& score = song.score;
    ghostnote::app::EffectChainEditor editor;
    editor.setDocument(&score);
    editor.setPinnedTrack(0);
    REQUIRE(editor.add(QStringLiteral("utility")));
    const int id = editor.currentId();
    ghostnote::app::TimeAxis axis;
    axis.setSequence(score.sequence(), score.song());
    axis.setWidth(700);
    axis.setPosition(0.0);
    ghostnote::app::MixLaneView lane;
    lane.setDocument(&score);
    lane.setAxis(&axis);
    lane.setPinnedTrack(0);
    lane.setWidth(700);
    lane.setHeight(90);
    lane.setEffectId(id);
    lane.setParameter(QStringLiteral("gain"));
    lane.capture(0.2);
    lane.capture(0.6);
    REQUIRE(lane.finishCapture());
    const auto changes = score.song()->track(0).effects().back().changes;
    REQUIRE(changes.size() == 1);
    ghostnote::app::MixConsole desk;
    desk.setDocument(&score);
    REQUIRE(desk.transfer(0, id, 1, 0, true));
    CHECK(score.song()->track(1).effects().front().changes == changes);
    REQUIRE(lane.clearAutomation());
    CHECK(score.song()->track(0).effects().back().changes.empty());
    CHECK(score.song()->track(1).effects().front().changes == changes);
    score.undo();
    CHECK(score.song()->track(0).effects().back().changes == changes);
}

TEST_CASE("Mix console edits another channel without moving the caret", "[app][effects]") {
    ghostnote::app::testing::SongToEdit song("band.gp");
    auto& score = song.score;
    score.setCaretTrack(0);
    ghostnote::app::EffectChainEditor editor;
    editor.setDocument(&score);
    editor.setPinnedTrack(1);
    REQUIRE(editor.add(QStringLiteral("compressor")));
    CHECK(editor.track() == 1);
    CHECK(score.caretTrack() == 0);
    editor.setPinnedTrack(-1);
    CHECK(editor.track() == 0);
}

TEST_CASE("Mix console links only selected channels and stores return gain in the song",
          "[app][effects]") {
    ghostnote::app::testing::SongToEdit song("band.gp");
    auto& score = song.score;
    ghostnote::app::MixConsole desk;
    desk.setDocument(&score);
    const auto first = score.song()->track(0).mix();
    const auto second = score.song()->track(1).mix();
    desk.mix(0, {0, 1}, QStringLiteral("mute"), first.mute ? 0.0 : 1.0);
    CHECK(score.song()->track(0).mix().mute != first.mute);
    CHECK(score.song()->track(1).mix().mute != first.mute);
    score.undo();
    CHECK(score.song()->track(0).mix() == first);
    CHECK(score.song()->track(1).mix() == second);
    desk.mix(0, {0, 1, 1, -1, 999}, QStringLiteral("volume"), 0.25);
    CHECK(score.song()->track(0).mix().volume == 0.25);
    CHECK(score.song()->track(1).mix().volume ==
          std::clamp(second.volume + (0.25 - first.volume), 0.0, 1.0));
    score.undo();
    CHECK(score.song()->track(0).mix() == first);
    CHECK(score.song()->track(1).mix() == second);
    const auto old = desk.returnGain(-1);
    desk.setReturnGain(-1, -9);
    CHECK(desk.returnGain(-1) == -9);
    score.undo();
    CHECK(desk.returnGain(-1) == old);
}

TEST_CASE("Mix console recalls solos and finds constant and automated sends", "[app][effects]") {
    ghostnote::app::testing::SongToEdit song("band.gp");
    auto& score = song.score;
    ghostnote::app::MixConsole desk;
    desk.setDocument(&score);
    desk.mix(0, {0, 1}, QStringLiteral("solo"), 1.0);
    REQUIRE(desk.toggleSolos());
    CHECK_FALSE(score.song()->track(0).mix().solo);
    CHECK_FALSE(score.song()->track(1).mix().solo);
    REQUIRE(desk.toggleSolos());
    CHECK(score.song()->track(0).mix().solo);
    CHECK(score.song()->track(1).mix().solo);
    score.undo();
    CHECK_FALSE(score.song()->track(0).mix().solo);
    CHECK_FALSE(score.song()->track(1).mix().solo);
    desk.mix(0, {}, QStringLiteral("delay"), 0.4);
    desk.mix(1, {}, QStringLiteral("delay"), 0.0);
    score.setMixPoint(1, QStringLiteral("delay-send"), 0, 0, 1, 0.6, false);
    CHECK(desk.senders(-2).contains(0));
    CHECK(desk.senders(-2).contains(1));
    CHECK(desk.senders(-3).isEmpty());
}

TEST_CASE("Mix console transfers and bypasses a chain in single undo steps", "[app][effects]") {
    ghostnote::app::testing::SongToEdit song("new");
    auto& score = song.score;
    ghostnote::app::EffectChainEditor editor;
    editor.setDocument(&score);
    ghostnote::app::MixConsole desk;
    desk.setDocument(&score);
    REQUIRE(editor.add(QStringLiteral("eq")));
    const int id = editor.currentId();
    REQUIRE(desk.transfer(0, id, -1, 0, false));
    CHECK(editor.count() == 0);
    CHECK(desk.inserts(-1).size() == 1);
    score.undo();
    CHECK(desk.inserts(-1).isEmpty());
    REQUIRE(editor.count() == 1);
    REQUIRE(desk.transfer(0, id, 0, 1, true));
    CHECK(editor.count() == 2);
    CHECK_FALSE(desk.transfer(0, id, 999, 0, false));
    CHECK_FALSE(desk.transfer(0, id, 0, 1, false));
    desk.bypass(0, true);
    for (const auto& effect : score.song()->track(0).effects()) {
        CHECK(effect.bypassed);
    }
    score.undo();
    for (const auto& effect : score.song()->track(0).effects()) {
        CHECK_FALSE(effect.bypassed);
    }
    score.undo();
    CHECK(editor.count() == 1);
    desk.copyEffect(0, id);
    REQUIRE(desk.pasteEffect(0));
    REQUIRE(editor.count() == 2);
    editor.setBypassed(0, true);
    desk.bypass(0, true);
    desk.bypass(0, false);
    CHECK(score.song()->track(0).effects()[0].bypassed);
    CHECK_FALSE(score.song()->track(0).effects()[1].bypassed);
}
