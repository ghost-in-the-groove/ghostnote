// SPDX-License-Identifier: AGPL-3.0-or-later
// A delay's own view (ADR-0446): its repeats being core's list at the song's
// tempo, worked out again only when a value they depend on or the tempo
// changes; the first repeat's handle dragged for the time, snapping to a note
// value when the time follows the tempo, and the second's for the feedback,
// both heard at once and never in the song until let go, one "Change effect"
// for a drag, the wheel and keys settling into one step, a drag given up.
#include <ghostnote/core/delay_repeats.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/song.hpp>

#include "delay_editor.hpp"
#include "delay_geometry.hpp"
#include "effect_chain_editor.hpp"
#include "score_document.hpp"
#include "songs_to_edit.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QObject>
#include <QString>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstddef>
#include <limits>
#include <vector>

namespace {

using Catch::Approx;
using ghostnote::app::DelayEditor;
using ghostnote::app::EffectChainEditor;
using ghostnote::app::RepeatAxes;
using ghostnote::app::ScoreDocument;
using ghostnote::app::testing::SongToEdit;
using ghostnote::core::ChainPlace;
using ghostnote::core::DelayMode;
using ghostnote::core::DelayRepeats;
using ghostnote::core::TempoSync;
using P = ghostnote::core::DelayParameter;
using H = DelayEditor;

// A new song whose first track's chain holds a delay, open in the view: 120
// quarter notes a minute, 2 s a whole note, 0.5 s a beat.
struct DelayRig {
    SongToEdit song{"new"};
    ScoreDocument& score = song.score;
    EffectChainEditor chain;
    DelayEditor del;
    int previewed = 0;

    DelayRig() {
        chain.setDocument(&score);
        REQUIRE(chain.add(QStringLiteral("delay")));
        chain.setOpenId(chain.currentId());
        REQUIRE(chain.open() == 0);
        // A time in ms and no tempo, to begin with.
        chain.commit(static_cast<int>(P::kTimeNote), 0.0);
        chain.commit(static_cast<int>(P::kTime), 300.0);
        chain.commit(static_cast<int>(P::kFeedback), 40.0);
        del.setEditor(&chain);
        QObject::connect(&score, &ScoreDocument::effectPreviewed, [this] { ++previewed; });
    }

    [[nodiscard]] const std::vector<double>& values() const {
        return score.song()->effects(ChainPlace::ofTrack(0))[0].values;
    }
};

template <typename Done>
bool settle(Done done) {
    QElapsedTimer clock;
    clock.start();
    while (!done() && clock.elapsed() < 15000) {
        QCoreApplication::processEvents();
    }
    return done();
}

} // namespace

TEST_CASE("Delay view: it shows the open delay's repeats, core's, at the song's tempo",
          "[app][effects][delay]") {
    DelayRig rig;
    DelayEditor& del = rig.del;
    CHECK(del.active());
    CHECK_FALSE(del.held());
    CHECK(del.handle() == -1);
    CHECK_FALSE(del.synced());
    CHECK(del.beat() == Approx(0.5));
    CHECK(del.seconds() == Approx(0.3));
    DelayRepeats expected;
    expected.take(rig.values(), 2.0);
    REQUIRE(del.repeats().size() == expected.repeats().size());
    for (std::size_t n = 0; n < expected.repeats().size(); ++n) {
        CHECK(del.repeats()[n].seconds == expected.repeats()[n].seconds);
        CHECK(del.repeats()[n].levelDb == expected.repeats()[n].levelDb);
    }
    // The span holds the last repeat, in whole beats, and the handles stand on
    // the first and the second.
    CHECK(del.span() >= del.repeats().back().seconds);
    CHECK(del.beats() >= 4);
    CHECK(del.span() == Approx(del.beats() * 0.5));
    CHECK(del.xOf(H::Time) == Approx(0.3 / del.span()));
    CHECK(del.yOf(H::Time) == Approx(RepeatAxes::yShare(del.levelOf(1))));
    CHECK(del.xOf(H::Feedback) == Approx(0.6 / del.span()));
    CHECK(del.yOf(H::Feedback) == Approx(RepeatAxes::yShare(del.levelOf(2))));
    CHECK(del.levelOf(2) < del.levelOf(1));
    CHECK(del.levelOf(0) == -std::numeric_limits<double>::infinity());
    CHECK(del.timeOf(3) == Approx(0.9));
    CHECK(del.parameterOf(H::Time) == static_cast<int>(P::kTime));
    CHECK(del.parameterOf(H::Feedback) == static_cast<int>(P::kFeedback));
    CHECK(del.parameterOf(7) == -1);
    CHECK(del.textOf(H::Time).size() > 0);
    CHECK_FALSE(del.pingPong());
    CHECK_FALSE(del.coloured());
}

TEST_CASE("Delay view: the time dragged is heard at once and is one undo step",
          "[app][effects][delay]") {
    DelayRig rig;
    DelayEditor& del = rig.del;
    const QString before = rig.score.undoName();
    const double span = del.span();
    del.grab(H::Time);
    CHECK(del.held());
    CHECK(del.handle() == H::Time);
    del.move(0.1); // a tenth of the display to the right
    CHECK(del.seconds() == Approx(0.3 + (0.1 * span)).margin(0.0006));
    CHECK(rig.previewed > 0);
    // The display keeps its span while the handle is held, the repeats follow;
    // the song has not changed.
    CHECK(del.span() == Approx(span));
    CHECK(del.xOf(H::Time) == Approx(del.seconds() / span));
    CHECK(rig.values()[P::kTime] == Approx(300.0));
    CHECK(rig.score.undoName() == before);
    del.release();
    CHECK_FALSE(del.held());
    CHECK(rig.values()[P::kTime] == Approx(std::round((0.3 + (0.1 * span)) * 1000.0)));
    CHECK(rig.score.undoName() == ScoreDocument::tr("Change effect"));
    rig.score.undo();
    CHECK(rig.values()[P::kTime] == Approx(300.0));
    // Past the ends of its range it is held at them.
    del.grab(H::Time);
    del.move(-5.0);
    CHECK(del.seconds() == Approx(0.001));
    del.move(5.0);
    CHECK(del.seconds() == Approx(2.0));
    del.cancel();
}

TEST_CASE("Delay view: a time that follows the tempo snaps to the note value nearest",
          "[app][effects][delay]") {
    DelayRig rig;
    DelayEditor& del = rig.del;
    rig.chain.commit(static_cast<int>(P::kTimeNote), static_cast<double>(TempoSync::Eighth));
    CHECK(del.synced());
    CHECK(del.seconds() == Approx(0.25));
    CHECK(del.parameterOf(H::Time) == static_cast<int>(P::kTimeNote));
    const double ms = rig.values()[P::kTime];
    const double span = del.span();
    del.grab(H::Time);
    // To 0.52 s: a quarter note (0.5 s) is the nearest.
    del.move((0.52 - 0.25) / span);
    CHECK(del.seconds() == Approx(0.5));
    // To 0.40 s: the dotted eighth is 0.375 s.
    del.move((0.40 - 0.25) / span);
    CHECK(del.seconds() == Approx(0.375));
    // The milliseconds are left as they were: it is the note that is set.
    del.release();
    CHECK(rig.values()[P::kTimeNote] == static_cast<double>(TempoSync::DottedEighth));
    CHECK(rig.values()[P::kTime] == Approx(ms));
    CHECK(rig.score.undoName() == ScoreDocument::tr("Change effect"));
    // Far to the right: the longest note, and far to the left the shortest.
    del.grab(H::Time);
    del.move(5.0);
    del.release();
    CHECK(rig.values()[P::kTimeNote] == static_cast<double>(TempoSync::Whole));
    del.grab(H::Time);
    del.move(-5.0);
    del.release();
    CHECK(rig.values()[P::kTimeNote] == static_cast<double>(TempoSync::SixtyFourth));
}

TEST_CASE("Delay view: the second repeat's height is the feedback", "[app][effects][delay]") {
    DelayRig rig;
    DelayEditor& del = rig.del;
    const QString before = rig.score.undoName();
    del.grab(H::Feedback);
    CHECK(del.handle() == H::Feedback);
    // Up a tenth of the display's 66 dB: the share of the first goes up by that.
    del.move(-0.1);
    const double up = 40.0 * std::pow(10.0, 0.1 * DelayEditor::kDecibelsUp / 20.0);
    CHECK(rig.values()[P::kFeedback] == Approx(40.0));
    CHECK(del.textOf(H::Feedback).size() > 0);
    CHECK(del.levelOf(2) - del.levelOf(1) == Approx(20.0 * std::log10(up / 100.0)).margin(0.05));
    CHECK(rig.previewed > 0);
    CHECK(rig.score.undoName() == before);
    del.release();
    CHECK(rig.values()[P::kFeedback] == Approx(up).margin(0.06));
    CHECK(rig.score.undoName() == ScoreDocument::tr("Change effect"));
    rig.score.undo();
    // Dragged down far, no feedback; up far, the most.
    del.grab(H::Feedback);
    del.move(2.0);
    CHECK(del.repeats().size() == 1);
    // With none, the handle stands at the bottom, and a drag up brings it back.
    CHECK(del.yOf(H::Feedback) == 1.0);
    del.move(-5.0);
    CHECK(del.levelOf(2) - del.levelOf(1) == Approx(20.0 * std::log10(0.95)).margin(0.01));
    del.cancel();
    CHECK(rig.values()[P::kFeedback] == Approx(40.0));
    // From none, a drag starts from one percent.
    rig.chain.commit(static_cast<int>(P::kFeedback), 0.0);
    del.grab(H::Feedback);
    del.move(-0.1);
    CHECK(del.textOf(H::Feedback).size() > 0);
    CHECK(rig.previewed > 0);
    del.release();
    CHECK(rig.values()[P::kFeedback] > 1.0);
}

TEST_CASE("Delay view: a gesture given up leaves the song as it was", "[app][effects][delay]") {
    DelayRig rig;
    DelayEditor& del = rig.del;
    const QString before = rig.score.undoName();
    del.grab(H::Time);
    del.move(0.2);
    CHECK(del.seconds() != Approx(0.3));
    del.cancel();
    CHECK_FALSE(del.held());
    CHECK(del.seconds() == Approx(0.3));
    CHECK(rig.values()[P::kTime] == Approx(300.0));
    CHECK(rig.score.undoName() == before);
    // Let go where it began: no step.
    del.grab(H::Feedback);
    del.release();
    CHECK(rig.score.undoName() == before);
    // The other handle cannot be taken while one is held.
    del.grab(H::Time);
    del.grab(H::Feedback);
    CHECK(del.handle() == H::Time);
    del.cancel();
}

TEST_CASE("Delay view: the wheel and the keys settle into one step", "[app][effects][delay]") {
    DelayRig rig;
    DelayEditor& del = rig.del;
    const QString before = rig.score.undoName();
    del.nudge(H::Time, 1.0, false);
    del.nudge(H::Time, 1.0, false);
    del.nudge(H::Time, -1.0, true);
    CHECK(del.seconds() > 0.3);
    CHECK(rig.values()[P::kTime] == Approx(300.0)); // not in the song yet
    CHECK(rig.score.undoName() == before);
    const double asked = del.seconds();
    REQUIRE(settle([&] { return !del.held(); }));
    CHECK(rig.values()[P::kTime] == Approx(asked * 1000.0));
    CHECK(rig.score.undoName() == ScoreDocument::tr("Change effect"));
    rig.score.undo(); // all three moves were one step
    CHECK(rig.values()[P::kTime] == Approx(300.0));
    // The feedback's arrows move percent points.
    del.nudge(H::Feedback, 2.0, false);
    CHECK(del.textOf(H::Feedback).size() > 0);
    REQUIRE(settle([&] { return !del.held(); }));
    CHECK(rig.values()[P::kFeedback] == Approx(42.0));
    rig.chain.commit(static_cast<int>(P::kFeedback), 95.0);
    del.nudge(H::Feedback, 3.0, false);
    REQUIRE(settle([&] { return !del.held(); }));
    CHECK(rig.values()[P::kFeedback] == Approx(95.0)); // the most
    // With a time in note values, the keys step through the notes by length.
    rig.chain.commit(static_cast<int>(P::kTimeNote), static_cast<double>(TempoSync::Eighth));
    del.nudge(H::Time, 1.0, false);
    REQUIRE(settle([&] { return !del.held(); }));
    // The next longer is the quarter note triplet; the list is by name, not length.
    CHECK(rig.values()[P::kTimeNote] == static_cast<double>(TempoSync::QuarterTriplet));
    // Two notes shorter: back past the eighth to the sixteenth dotted.
    del.nudge(H::Time, -2.0, false);
    REQUIRE(settle([&] { return !del.held(); }));
    CHECK(rig.values()[P::kTimeNote] == static_cast<double>(TempoSync::DottedSixteenth));
}

TEST_CASE("Delay view: an undo under a held handle gives it up and keeps the redo",
          "[app][effects][delay]") {
    DelayRig rig;
    DelayEditor& del = rig.del;
    rig.chain.commit(static_cast<int>(P::kFeedback), 60.0);
    // A press on the handle the keys have just moved holds it: what they moved
    // is not kept under the hand when they would have rested.
    del.nudge(H::Time, 1.0, false);
    del.grab(H::Time);
    del.move(0.2);
    rig.score.undo();
    CHECK_FALSE(del.held());
    CHECK(del.seconds() == Approx(0.3));
    del.move(0.3);
    del.release();
    CHECK(rig.values()[P::kTime] == Approx(300.0));
    CHECK(rig.values()[P::kFeedback] != Approx(60.0));
    CHECK(rig.score.canRedo());
}

TEST_CASE("Delay view: the repeats are worked out again when a value or the tempo changes",
          "[app][effects][delay]") {
    DelayRig rig;
    DelayEditor& del = rig.del;
    const std::uint64_t version = del.version();
    // The width and the wow are not on the repeats: the list is the same.
    rig.chain.commit(static_cast<int>(P::kWidth), 30.0);
    CHECK(del.repeats().size() > 2);
    CHECK(del.seconds() == Approx(0.3));
    CHECK_FALSE(del.coloured());
    rig.chain.commit(static_cast<int>(P::kWow), 20.0);
    CHECK(del.coloured());
    CHECK(del.version() > version);
    // The mode, the cuts and the mix are.
    rig.chain.commit(static_cast<int>(P::kMode), static_cast<double>(DelayMode::PingPong));
    CHECK(del.pingPong());
    CHECK(del.repeats()[1].right);
    CHECK_FALSE(del.repeats()[0].right);
    rig.chain.commit(static_cast<int>(P::kHighCut), 3000.0);
    CHECK(del.highCut());
    CHECK(del.repeats()[2].highsDb < del.repeats()[2].levelDb - 10.0);
    rig.chain.commit(static_cast<int>(P::kLowCut), 200.0);
    CHECK(del.lowCut());
    rig.chain.commit(static_cast<int>(P::kMix), 50.0);
    CHECK(del.levelOf(1) < 0.0);
    // The tempo: a time in note values moves with it, in ms it stays.
    rig.chain.commit(static_cast<int>(P::kTimeNote), static_cast<double>(TempoSync::Quarter));
    CHECK(del.seconds() == Approx(0.5));
    rig.score.setTempo(60);
    CHECK(del.beat() == Approx(1.0));
    CHECK(del.seconds() == Approx(1.0));
    rig.chain.commit(static_cast<int>(P::kTimeNote), 0.0);
    CHECK(del.seconds() == Approx(0.3));
    rig.score.setTempo(120);
    CHECK(del.beat() == Approx(0.5));
    CHECK(del.seconds() == Approx(0.3));
}

TEST_CASE("Delay view: a closed view shows none, and a gesture does not outlive the delay",
          "[app][effects][delay]") {
    DelayRig rig;
    DelayEditor& del = rig.del;
    del.grab(H::Time);
    del.move(0.1);
    rig.chain.setOpenId(0);
    CHECK_FALSE(del.active());
    CHECK_FALSE(del.held());
    CHECK(del.shown().empty());
    del.grab(H::Time);
    CHECK_FALSE(del.held());
}

TEST_CASE(
    "Delay view: zero nudge is a no-op, span unfreezes on release, and nudge switches cleanly",
    "[app][effects][delay]") {
    DelayRig rig;
    DelayEditor& del = rig.del;
    del.nudge(H::Time, 0.0, false);
    CHECK_FALSE(del.held());
    CHECK(del.handle() == -1);

    // Dragging time far up keeps the span frozen until release, then refits.
    const double initialSpan = del.span();
    del.grab(H::Time);
    del.move(0.9);
    CHECK(del.span() == Approx(initialSpan));
    del.release();
    CHECK_FALSE(del.held());
    CHECK(del.span() > initialSpan);

    // Nudging another handle commits the first and settles cleanly (time is at max 2000 ms).
    const double timeBefore = rig.values()[P::kTime];
    const double feedbackBefore = rig.values()[P::kFeedback];
    del.nudge(H::Time, -2.0, false);
    del.nudge(H::Feedback, 2.0, false);
    CHECK(del.handle() == H::Feedback);
    CHECK(rig.values()[P::kTime] < timeBefore);
    REQUIRE(settle([&] { return !del.held(); }));
    CHECK(rig.values()[P::kFeedback] == Approx(feedbackBefore + 2.0));

    // Detaching mid-drag clears the gesture and frozen span without committing.
    const double committed = rig.values()[P::kTime];
    const double spanBefore = del.span();
    del.grab(H::Time);
    del.move(-0.2);
    CHECK(del.span() == Approx(spanBefore));
    del.setEditor(nullptr);
    CHECK_FALSE(del.held());
    CHECK_FALSE(del.active());
    CHECK(rig.values()[P::kTime] == Approx(committed));
}
