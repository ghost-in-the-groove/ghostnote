// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/song.hpp>

#include "channel_mix.hpp"
#include "effect_chain_editor.hpp"
#include "mix_console.hpp"
#include "mix_lane_item.hpp"
#include "score_document.hpp"
#include "songs_to_edit.hpp"
#include <QString>
#include <QStringList>
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <initializer_list>
#include <memory>
#include <utility>
#include <vector>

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

TEST_CASE("Mix console writes over what the gesture plays through, and nothing else",
          "[app][effects]") {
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
    const auto sends = [&score] {
        std::vector<double> values;
        for (const auto& change : score.song()->track(1).mixChanges()) {
            if (change.parameter == ghostnote::core::MixParameter::DelaySend) {
                values.push_back(change.value);
            }
        }
        return values;
    };
    const auto write = [&](std::initializer_list<std::pair<double, double>> hand) {
        for (const auto& [seconds, share] : hand) {
            axis.setPosition(seconds);
            lane.capture(share);
        }
        REQUIRE(lane.finishCapture());
    };
    const std::size_t others = score.song()->track(1).mixChanges().size() - sends().size();
    // A quarter, the grid of this view, is two thirds of a second.
    constexpr double kQuarter = 2.0 / 3.0;
    write({{0.0, 0.1},
           {kQuarter, 0.9},
           {2 * kQuarter, 0.1},
           {3 * kQuarter, 0.9},
           {4 * kQuarter, 0.1},
           {6 * kQuarter, 0.8}});
    REQUIRE(sends().size() == 6);
    // Fewer samples, as with the view farther out: none of the first pass is
    // left between them, and the point after them stays.
    write({{0.0, 0.5}, {4 * kQuarter, 0.5}});
    CHECK(sends() == std::vector<double>{0.5, 0.5, 0.8});
    CHECK(score.song()->track(1).mixChanges().size() == others + 3);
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

TEST_CASE("Mix console recalls solos and finds constant and automated sends", "[app][effects]") {
    ghostnote::app::testing::SongToEdit song("band.gp");
    auto& score = song.score;
    ghostnote::app::MixConsole desk;
    desk.setDocument(&score);
    ghostnote::app::ChannelMix hand;
    hand.setDocument(&score);
    hand.setChannel(0);
    hand.setLinked({0, 1});
    hand.commit(QStringLiteral("solo"), 1.0);
    CHECK(desk.soloing());
    REQUIRE(desk.toggleSolos());
    CHECK_FALSE(desk.soloing());
    CHECK_FALSE(score.song()->track(0).mix().solo);
    CHECK_FALSE(score.song()->track(1).mix().solo);
    REQUIRE(desk.toggleSolos());
    CHECK(score.song()->track(0).mix().solo);
    CHECK(score.song()->track(1).mix().solo);
    score.undo();
    CHECK_FALSE(score.song()->track(0).mix().solo);
    CHECK_FALSE(score.song()->track(1).mix().solo);
    hand.commit(QStringLiteral("delay"), 0.4);
    hand.setChannel(1);
    hand.commit(QStringLiteral("delay"), 0.0);
    score.setMixPoint(1, QStringLiteral("delay-send"), 0, 0, 1, 0.6, false);
    // A send that only moves counts as much as the one the mix holds.
    CHECK(desk.sendsTo(-2).value(0).toDouble() == 0.4);
    CHECK(desk.sendsTo(-2).value(1).toDouble() == 0.6);
    CHECK(desk.sendsTo(-3).isEmpty());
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

TEST_CASE("Mix console pastes an effect's changes only where the song still reaches",
          "[app][effects]") {
    ghostnote::app::testing::SongToEdit song("new");
    auto& score = song.score;
    score.setMeasureCount(8);
    ghostnote::app::EffectChainEditor editor;
    editor.setDocument(&score);
    REQUIRE(editor.add(QStringLiteral("utility")));
    const int id = editor.currentId();
    const auto place = ghostnote::core::ChainPlace::ofTrack(0);
    auto effects = score.song()->effects(place);
    for (const std::size_t measure : {std::size_t{1}, std::size_t{6}}) {
        effects.front().changes.push_back(
            {.measure = measure, .offset = {}, .parameter = 0, .value = -6.0, .gradual = false});
    }
    REQUIRE(score.executeEdit(
        std::make_unique<ghostnote::core::SetEffects>(place, effects, "Change effect")));
    ghostnote::app::MixConsole desk;
    desk.setDocument(&score);
    desk.copyEffect(0, id);
    score.setMeasureCount(4);
    QStringList failures;
    QObject::connect(&score, &ghostnote::app::ScoreDocument::editFailed,
                     [&failures](const QString& message) { failures.append(message); });

    REQUIRE(desk.pasteEffect(0));
    CHECK(failures.isEmpty());
    const auto pasted = score.song()->effects(place);
    REQUIRE(pasted.size() == 2);
    REQUIRE(pasted.back().changes.size() == 1);
    CHECK(pasted.back().changes.front().measure == 1);
}

TEST_CASE("Mix console forgets that a removed insert stood off when its number is given again",
          "[app][effects]") {
    ghostnote::app::testing::SongToEdit song("new");
    auto& score = song.score;
    ghostnote::app::EffectChainEditor editor;
    editor.setDocument(&score);
    ghostnote::app::MixConsole desk;
    desk.setDocument(&score);
    const auto off = [&score](std::size_t at) {
        return score.song()->track(0).effects().at(at).bypassed;
    };
    REQUIRE(editor.add(QStringLiteral("compressor")));
    REQUIRE(editor.add(QStringLiteral("eq")));
    editor.setBypassed(1, true);
    desk.bypass(0, true);
    editor.remove(1);
    REQUIRE(editor.add(QStringLiteral("reverb")));
    desk.bypass(0, false);
    CHECK_FALSE(off(0));
    CHECK_FALSE(off(1));

    // Undone, the equaliser is back and still stands off.
    score.undo(); // the chain on
    score.undo(); // the reverb
    score.undo(); // the removal
    desk.bypass(0, false);
    CHECK_FALSE(off(0));
    CHECK(off(1));
}

TEST_CASE("Mix console remembers the inserts that were off when it is made again",
          "[app][effects]") {
    ghostnote::app::testing::SongToEdit song("new");
    auto& score = song.score;
    ghostnote::app::EffectChainEditor editor;
    editor.setDocument(&score);
    REQUIRE(editor.add(QStringLiteral("compressor")));
    REQUIRE(editor.add(QStringLiteral("eq")));
    editor.setBypassed(0, true);
    {
        ghostnote::app::MixConsole desk;
        desk.setDocument(&score);
        desk.copyEffect(0, editor.currentId());
        desk.bypass(0, true);
    }
    // The console is closed with its tab and made again.
    ghostnote::app::MixConsole desk;
    desk.setDocument(&score);
    CHECK(desk.canPaste());
    desk.bypass(0, false);
    CHECK(score.song()->track(0).effects()[0].bypassed);
    CHECK_FALSE(score.song()->track(0).effects()[1].bypassed);
}

TEST_CASE("Mix console keeps the inserts that were off through an undo of the whole chain",
          "[app][effects]") {
    ghostnote::app::testing::SongToEdit song("new");
    auto& score = song.score;
    ghostnote::app::EffectChainEditor editor;
    editor.setDocument(&score);
    REQUIRE(editor.add(QStringLiteral("compressor")));
    REQUIRE(editor.add(QStringLiteral("eq")));
    ghostnote::app::MixConsole desk;
    desk.setDocument(&score);
    const auto off = [&score](std::size_t at) {
        return score.song()->track(0).effects().at(at).bypassed;
    };
    editor.setBypassed(0, true);
    desk.bypass(0, true);
    desk.bypass(0, false);
    REQUIRE(off(0));
    REQUIRE_FALSE(off(1));

    // The chain is off again, and the one that stood off still does.
    score.undo();
    REQUIRE(off(1));
    desk.bypass(0, false);
    CHECK(off(0));
    CHECK_FALSE(off(1));

    // Switched off with other inserts off, and that undone.
    editor.setBypassed(0, false);
    editor.setBypassed(1, true);
    desk.bypass(0, true);
    score.undo();
    score.redo();
    desk.bypass(0, false);
    CHECK_FALSE(off(0));
    CHECK(off(1));
}

TEST_CASE("Mix console switches a return's inserts off and leaves its fader", "[app][effects]") {
    ghostnote::app::testing::SongToEdit song("new");
    auto& score = song.score;
    const auto chain = [&] {
        return score.song()->effects(
            ghostnote::core::ChainPlace::ofBus(ghostnote::core::Bus::Reverb));
    };
    ghostnote::app::ChannelMix hand;
    hand.setDocument(&score);
    hand.setChannel(ghostnote::app::ChannelMix::kReverbReturn);
    hand.commit(QStringLiteral("gain"), -12.0);
    ghostnote::app::EffectChainEditor editor;
    editor.setDocument(&score);
    editor.setChain(QStringLiteral("reverb"));
    REQUIRE(editor.add(QStringLiteral("delay")));
    ghostnote::app::MixConsole desk;
    desk.setDocument(&score);
    desk.bypass(-1, true);
    REQUIRE_FALSE(chain().empty());
    CHECK(chain().back().bypassed);
    CHECK(hand.returnGain(ghostnote::app::ChannelMix::kReverbReturn) == -12.0);
}

TEST_CASE("Mix console keeps what it remembers of a track with it when another goes",
          "[app][effects]") {
    ghostnote::app::testing::SongToEdit song("band.gp");
    auto& score = song.score;
    REQUIRE(score.song()->trackCount() >= 2);
    ghostnote::app::EffectChainEditor editor;
    editor.setDocument(&score);
    editor.setPinnedTrack(1);
    REQUIRE(editor.add(QStringLiteral("compressor")));
    const int muted = editor.currentId();
    REQUIRE(editor.add(QStringLiteral("eq")));
    const int heard = editor.currentId();
    ghostnote::app::MixConsole desk;
    desk.setDocument(&score);
    const auto off = [&score](std::size_t track, int id) {
        const auto& chain = score.song()->track(track).effects();
        const auto at =
            ghostnote::core::effectIndexOf(chain, static_cast<ghostnote::core::EffectId>(id));
        REQUIRE(at.has_value());
        return chain[*at].bypassed;
    };
    editor.setBypassed(editor.count() - 2, true);
    REQUIRE(off(1, muted));
    desk.bypass(1, true);
    ghostnote::app::ChannelMix hand;
    hand.setDocument(&score);
    hand.setChannel(1);
    hand.commit(QStringLiteral("solo"), 1.0);
    REQUIRE(score.song()->track(1).mix().solo);
    REQUIRE(desk.toggleSolos());

    score.removeTrack(0);
    CHECK(editor.pinnedTrack() == 0);
    desk.bypass(0, false);
    CHECK(off(0, muted));
    CHECK_FALSE(off(0, heard));
    REQUIRE(desk.toggleSolos());
    CHECK(score.song()->track(0).mix().solo);

    // The track pinned removed: the editor is on the caret's again.
    if (score.song()->trackCount() >= 2) {
        score.removeTrack(0);
        CHECK(editor.pinnedTrack() == -1);
    }
}
