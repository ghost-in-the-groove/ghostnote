// SPDX-License-Identifier: AGPL-3.0-or-later
// A reverb's own view (ADR-0446): its curve being the processor's own design,
// kept until a value it depends on changes; the five handles dragged along
// their log axes, heard at once and never in the song until let go, one "Change
// effect" for a drag, the wheel and keys settling into one step, a drag given
// up; and the tail's pre-delay in ms and in note values at the song's tempo.
#include <ghostnote/audio/reverb.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/song.hpp>

#include "effect_chain_editor.hpp"
#include "reverb_editor.hpp"
#include "reverb_geometry.hpp"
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
using ghostnote::app::DecayAxes;
using ghostnote::app::decayPointHz;
using ghostnote::app::EffectChainEditor;
using ghostnote::app::kDecayPoints;
using ghostnote::app::ReverbEditor;
using ghostnote::app::ScoreDocument;
using ghostnote::app::testing::SongToEdit;
using ghostnote::core::ChainPlace;
using ghostnote::core::TempoSync;
using P = ghostnote::core::ReverbParameter;
using H = ReverbEditor;

// A new song whose first track's chain holds a reverb, open in the view.
struct ReverbRig {
    SongToEdit song{"new"};
    ScoreDocument& score = song.score;
    EffectChainEditor chain;
    ReverbEditor rev;
    int previewed = 0;

    ReverbRig() {
        chain.setDocument(&score);
        REQUIRE(chain.add(QStringLiteral("reverb")));
        chain.setOpenId(chain.currentId());
        REQUIRE(chain.open() == 0);
        rev.setEditor(&chain);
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

TEST_CASE("Reverb view: it shows the open reverb's curve, the processor's own",
          "[app][effects][reverb]") {
    ReverbRig rig;
    ReverbEditor& rev = rig.rev;
    CHECK(rev.active());
    CHECK_FALSE(rev.held());
    CHECK(rev.handle() == -1);
    REQUIRE(rev.curve().size() == kDecayPoints);
    const ghostnote::core::Effect& effect = rig.score.song()->effects(ChainPlace::ofTrack(0))[0];
    for (std::size_t i = 0; i < kDecayPoints; i += 7) {
        CHECK(static_cast<double>(rev.curve()[i]) ==
              Approx(ghostnote::audio::reverbDecay(effect, ReverbEditor::kRate, decayPointHz(i)))
                  .epsilon(1e-6));
    }
    // The tail's three lines are the decays at the three bands.
    for (std::size_t b = 0; b < 3; ++b) {
        CHECK(rev.bandSeconds(static_cast<int>(b)) ==
              Approx(ghostnote::audio::reverbDecay(effect, ReverbEditor::kRate,
                                                   ReverbEditor::kBandHz[b])));
    }
    // The middle is the decay set, the lows and the highs its shares.
    CHECK(rev.valueOf(H::Decay) == Approx(rig.values()[P::kDecay]));
    CHECK(rev.valueOf(H::LowCrossover) == Approx(rig.values()[P::kLowCrossover]));
    CHECK(rev.textOf(H::Decay).size() > 0);
    // A handle stands on the curve at its frequency.
    for (const int handle : {int{H::LowCrossover}, int{H::HighCrossover}, int{H::Decay}}) {
        CHECK(rev.yOf(handle) ==
              Approx(DecayAxes::yShare(rev.decayAt(DecayAxes::hzAt(rev.xOf(handle))))));
    }
    CHECK(rev.xOf(H::LowCrossover) < rev.xOf(H::Decay));
    CHECK(rev.xOf(H::Decay) < rev.xOf(H::HighCrossover));
    CHECK(rev.decayAt(decayPointHz(10)) == Approx(static_cast<double>(rev.curve()[10])));
    CHECK(ReverbEditor::parameterOf(H::LowDecay) == static_cast<int>(P::kLowDecay));
    CHECK(ReverbEditor::parameterOf(9) == -1);
    CHECK(rev.tailSpan() >= rev.preDelay() + rev.bandSeconds(1));
}

TEST_CASE("Reverb view: the decay dragged is heard at once and is one undo step",
          "[app][effects][reverb]") {
    ReverbRig rig;
    ReverbEditor& rev = rig.rev;
    const double was = rig.values()[P::kDecay];
    const QString before = rig.score.undoName();
    const float seen = rev.curve()[40];
    rev.grab(H::Decay);
    CHECK(rev.held());
    CHECK(rev.handle() == H::Decay);
    rev.move(-0.1); // up a tenth of the display: a tenth of its decades, more
    const double up = was * std::pow(10.0, 0.1 * DecayAxes::decadesUp());
    CHECK(rev.valueOf(H::Decay) == Approx(up).epsilon(0.005));
    rev.move(0.1); // down from where it began: less
    CHECK(rev.valueOf(H::Decay) < was);
    rev.move(-0.1);
    CHECK(rig.previewed > 0);
    // The curve follows, longer; the song has not changed.
    CHECK(rev.curve()[40] > seen);
    CHECK(rig.values()[P::kDecay] == Approx(was));
    CHECK(rig.score.undoName() == before);
    rev.release();
    CHECK_FALSE(rev.held());
    CHECK(rig.values()[P::kDecay] == Approx(up).epsilon(0.005));
    CHECK(rig.score.undoName() == ScoreDocument::tr("Change effect"));
    rig.score.undo();
    CHECK(rig.values()[P::kDecay] == Approx(was));
    CHECK(rev.valueOf(H::Decay) == Approx(was));
}

TEST_CASE("Reverb view: each handle moves its own value along its axis, within its range",
          "[app][effects][reverb]") {
    ReverbRig rig;
    ReverbEditor& rev = rig.rev;
    // The lows' share: up a fifth of the display, a decade and a half of
    // the seconds' axis up (62 % of 2.9 decades is ...): its value times it.
    const double low = rig.values()[P::kLowDecay];
    rev.grab(H::LowDecay);
    rev.move(-0.05);
    CHECK(rev.valueOf(H::LowDecay) ==
          Approx(low * std::pow(10.0, 0.05 * DecayAxes::decadesUp())).epsilon(0.005));
    rev.move(-10.0);
    CHECK(rev.valueOf(H::LowDecay) == Approx(200.0)); // the most of its range
    rev.move(10.0);
    CHECK(rev.valueOf(H::LowDecay) == Approx(25.0)); // the least
    rev.cancel();
    // The crossovers move along the frequency axis, to the right is higher.
    const double cross = rig.values()[P::kHighCrossover];
    rev.grab(H::HighCrossover);
    rev.move(0.05);
    CHECK(rev.valueOf(H::HighCrossover) ==
          Approx(cross * std::pow(10.0, 0.05 * DecayAxes::decadesAcross())).epsilon(0.005));
    rev.move(5.0);
    CHECK(rev.valueOf(H::HighCrossover) == Approx(16000.0));
    rev.release();
    CHECK(rig.values()[P::kHighCrossover] == Approx(16000.0));
    // The handle moves with the value: it stands further right.
    CHECK(rev.xOf(H::HighCrossover) > ReverbEditor::xOfHz(10000.0));
    // The highs' share, down: less.
    rev.grab(H::HighDecay);
    rev.move(0.1);
    CHECK(rev.valueOf(H::HighDecay) < rig.values()[P::kHighDecay]);
    rev.cancel();
}

TEST_CASE("Reverb view: a gesture given up leaves the song as it was", "[app][effects][reverb]") {
    ReverbRig rig;
    ReverbEditor& rev = rig.rev;
    const double was = rig.values()[P::kDecay];
    const QString before = rig.score.undoName();
    rev.grab(H::Decay);
    rev.move(-0.3);
    CHECK(rev.valueOf(H::Decay) != Approx(was));
    rev.cancel();
    CHECK_FALSE(rev.held());
    CHECK(rev.valueOf(H::Decay) == Approx(was));
    CHECK(rig.values()[P::kDecay] == Approx(was));
    CHECK(rig.score.undoName() == before);
    // Let go where it began: no step.
    rev.grab(H::Decay);
    rev.release();
    CHECK(rig.score.undoName() == before);
    // A handle's move while another is held is not taken.
    rev.grab(H::Decay);
    rev.grab(H::LowDecay);
    CHECK(rev.handle() == H::Decay);
    rev.cancel();
}

TEST_CASE("Reverb view: the wheel and the keys settle into one step", "[app][effects][reverb]") {
    ReverbRig rig;
    ReverbEditor& rev = rig.rev;
    const double was = rig.values()[P::kDecay];
    const QString before = rig.score.undoName();
    rev.nudge(H::Decay, 1.0, false);
    rev.nudge(H::Decay, 1.0, false);
    rev.nudge(H::Decay, -1.0, true);
    CHECK(rev.valueOf(H::Decay) > was);
    CHECK(rig.score.undoName() == before); // not in the song yet
    const double asked = rev.valueOf(H::Decay);
    REQUIRE(settle([&] { return !rev.held(); }));
    CHECK(rig.values()[P::kDecay] == Approx(asked));
    CHECK(rig.score.undoName() == ScoreDocument::tr("Change effect"));
    rig.score.undo(); // all three moves were one step
    CHECK(rig.values()[P::kDecay] == Approx(was));
    // The keys on another handle let the first go, as a step of its own.
    rev.nudge(H::Decay, 1.0, false);
    rev.nudge(H::HighCrossover, 1.0, false);
    CHECK(rev.handle() == H::HighCrossover);
    CHECK(rig.values()[P::kDecay] > was);
    REQUIRE(settle([&] { return !rev.held(); }));
    CHECK(rig.values()[P::kHighCrossover] > 0.0);
    // A step too small for three figures still moves a unit.
    rig.chain.commit(static_cast<int>(P::kDecay), 0.1);
    rev.nudge(H::Decay, 1.0, true);
    CHECK(rev.valueOf(H::Decay) > 0.1);
    rev.cancel();
}

TEST_CASE("Reverb view: the curve is worked out again only when a value it depends on changes",
          "[app][effects][reverb]") {
    ReverbRig rig;
    ReverbEditor& rev = rig.rev;
    const std::uint64_t worked = rev.worked();
    const std::uint64_t version = rev.version();
    // The mix, the width and the pre-delay are not on the curve.
    rig.chain.commit(static_cast<int>(P::kMix), 12.0);
    rig.chain.commit(static_cast<int>(P::kWidth), 10.0);
    rig.chain.commit(static_cast<int>(P::kPreDelay), 80.0);
    CHECK(rev.worked() == worked);
    CHECK(rev.version() > version); // the view is told: the pre-delay is drawn
    CHECK(rev.preDelay() == Approx(0.08));
    // The decay, the space and the type are.
    rig.chain.commit(static_cast<int>(P::kDecay), 5.0);
    CHECK(rev.worked() == worked + 1);
    rig.chain.commit(static_cast<int>(P::kSpace), 10.0);
    CHECK(rev.worked() == worked + 2);
    rig.chain.commit(static_cast<int>(P::kType), 2.0);
    CHECK(rev.worked() == worked + 3);
    // And a drag works it out for each of its moves.
    rev.grab(H::Decay);
    rev.move(-0.05);
    rev.move(-0.1);
    CHECK(rev.worked() == worked + 5);
    rev.cancel();
}

TEST_CASE("Reverb view: the pre-delay in note values follows the song's tempo",
          "[app][effects][reverb]") {
    ReverbRig rig;
    ReverbEditor& rev = rig.rev;
    rig.chain.commit(static_cast<int>(P::kPreDelayNote), static_cast<double>(TempoSync::Eighth));
    CHECK(rev.preDelaySynced());
    const double whole = rig.chain.secondsPerWhole();
    CHECK(whole == Approx(2.0)); // a new song: 120 quarter notes a minute
    CHECK(rev.preDelay() == Approx(whole / 8.0));
    // A slower song: the tail begins later, and the view hears of it.
    const double worked = static_cast<double>(rev.worked());
    rig.score.setTempo(60);
    CHECK(rig.chain.secondsPerWhole() == Approx(4.0));
    CHECK(rev.preDelay() == Approx(0.5));
    CHECK(static_cast<double>(rev.worked()) == worked); // the curve did not move
    rig.chain.commit(static_cast<int>(P::kPreDelayNote), static_cast<double>(TempoSync::Off));
    CHECK_FALSE(rev.preDelaySynced());
}

TEST_CASE("Reverb view: a closed view shows none, and a gesture does not outlive the reverb",
          "[app][effects][reverb]") {
    ReverbRig rig;
    ReverbEditor& rev = rig.rev;
    rev.grab(H::Decay);
    rev.move(-0.1);
    rig.chain.setOpenId(0);
    CHECK_FALSE(rev.active());
    CHECK_FALSE(rev.held());
    CHECK(rev.shown().empty());
    // Nothing to grab.
    rev.grab(H::Decay);
    CHECK_FALSE(rev.held());
}

TEST_CASE("Reverb view: zero nudge, threeFigures edge cases, and open-effect switch mid-drag",
          "[app][effects][reverb]") {
    using ghostnote::app::threeFigures;
    CHECK(threeFigures(0.0) == 0.0);
    CHECK(threeFigures(-1234.0) == Approx(-1230.0));
    CHECK(std::isinf(threeFigures(std::numeric_limits<double>::infinity())));
    CHECK(std::isnan(threeFigures(std::numeric_limits<double>::quiet_NaN())));

    ReverbRig rig;
    ReverbEditor& rev = rig.rev;
    rev.nudge(H::Decay, 0.0, false);
    CHECK_FALSE(rev.held());
    CHECK(rev.handle() == -1);

    // Switching to another reverb mid-drag cancels the first gesture without committing.
    const int firstId = rig.chain.openId();
    const double firstWas = rig.values()[P::kDecay];
    REQUIRE(rig.chain.add(QStringLiteral("reverb")));
    const int secondId = rig.chain.currentId();
    rig.chain.setOpenId(firstId);
    const QString before = rig.score.undoName();
    rev.grab(H::Decay);
    rev.move(-0.2);
    REQUIRE(rev.held());
    rig.chain.setOpenId(secondId);
    CHECK_FALSE(rev.held());
    CHECK(rev.handle() == -1);
    CHECK(rig.values()[P::kDecay] == Approx(firstWas));
    CHECK(rig.score.undoName() == before);

    // Detaching the editor mid-drag cancels cleanly.
    rev.grab(H::Decay);
    rev.move(-0.1);
    REQUIRE(rev.held());
    rev.setEditor(nullptr);
    CHECK_FALSE(rev.held());
    CHECK_FALSE(rev.active());
}
