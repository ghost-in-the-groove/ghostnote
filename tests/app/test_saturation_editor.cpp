// SPDX-License-Identifier: AGPL-3.0-or-later
// A saturation's own view (ADR-0444): its curve being core's (the one the
// processor's numbers come from), the band shown, the drive handle dragged
// heard at once and never in the song until let go, one "Change effect" for a
// drag, the wheel and keys settling into one step, a drag given up, and the
// harmonics of the present level.
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/saturation_curve.hpp>
#include <ghostnote/core/song.hpp>

#include "effect_chain_editor.hpp"
#include "saturation_editor.hpp"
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
using ghostnote::app::EffectChainEditor;
using ghostnote::app::SaturationEditor;
using ghostnote::app::ScoreDocument;
using ghostnote::app::testing::SongToEdit;
using ghostnote::core::ChainPlace;
using ghostnote::core::SaturationBand;
using P = ghostnote::core::SaturationParameter;

// A new song whose first track's chain holds a saturation, open in the view.
struct SaturationRig {
    SongToEdit song{"new"};
    ScoreDocument& score = song.score;
    EffectChainEditor chain;
    SaturationEditor sat;
    int previewed = 0;

    SaturationRig() {
        chain.setDocument(&score);
        REQUIRE(chain.add(QStringLiteral("saturation")));
        chain.setOpenId(chain.currentId());
        REQUIRE(chain.open() == 0);
        sat.setEditor(&chain);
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

TEST_CASE("Saturation view: it shows the open saturation's curve, core's",
          "[app][effects][saturation]") {
    SaturationRig rig;
    SaturationEditor& sat = rig.sat;
    CHECK(sat.active());
    CHECK(sat.band() == 1);
    CHECK(sat.bands() == 1);
    CHECK(sat.heard());
    CHECK_FALSE(sat.filtered());
    CHECK(sat.drive() == Approx(rig.values()[P::kDrive]));
    CHECK(sat.driveParameter() == static_cast<int>(P::kDrive));
    CHECK(sat.output().size() == ghostnote::core::SaturationInputs::kPoints);
    const auto shape = ghostnote::core::saturationShape(rig.values());
    for (std::size_t i = 0; i < sat.output().size(); i += 17) {
        CHECK(static_cast<double>(sat.output()[i]) ==
              Approx(shape.at(ghostnote::core::SaturationInputs::at(i))).margin(1e-5));
    }
    // The knee: 12 dB under full scale for a drive of 12 dB, a tube's curve
    // as set; the handle's place is on the curve.
    CHECK(sat.kneeDb() == Approx(-12.0));
    CHECK(sat.kneeSize() == Approx(std::pow(10.0, -12.0 / 20.0)));
    CHECK(sat.outputAt(0.25) == Approx(shape.at(0.25)));
    CHECK(sat.top() >= 1.0);
    CHECK(sat.yOf(sat.top()) == Approx(0.0));
    CHECK(sat.yOf(0.0) == Approx(0.5));
    CHECK(SaturationEditor::xOf(-1.0) == Approx(0.0));
    CHECK(SaturationEditor::xOf(1.0) == Approx(1.0));
}

TEST_CASE("Saturation view: the drive dragged is heard at once and is one undo step",
          "[app][effects][saturation]") {
    SaturationRig rig;
    SaturationEditor& sat = rig.sat;
    const double was = rig.values()[P::kDrive];
    const QString before = rig.score.undoName();
    sat.grab();
    CHECK(sat.held());
    sat.move(0.2); // to the right: less drive, 6 dB
    CHECK(sat.drive() == Approx(was - 6.0));
    sat.move(-0.4); // to the left of where it began: more, 12 dB
    CHECK(sat.drive() == Approx(was + 12.0));
    CHECK(rig.previewed > 0);
    // The curve follows; the song has not changed.
    CHECK(rig.values()[P::kDrive] == Approx(was));
    CHECK(rig.score.undoName() == before);
    CHECK(sat.kneeDb() == Approx(-(was + 12.0)));
    CHECK(static_cast<double>(sat.output().back()) ==
          Approx(ghostnote::core::saturationShape(sat.shown()).at(1.0)).margin(1e-5));
    sat.release();
    CHECK_FALSE(sat.held());
    CHECK(rig.values()[P::kDrive] == Approx(was + 12.0));
    CHECK(rig.score.undoName() == ScoreDocument::tr("Change effect"));
    rig.score.undo();
    CHECK(rig.values()[P::kDrive] == Approx(was));
    CHECK(sat.drive() == Approx(was));
}

TEST_CASE("Saturation view: the drive stays within its range", "[app][effects][saturation]") {
    SaturationRig rig;
    SaturationEditor& sat = rig.sat;
    sat.grab();
    sat.move(-10.0);
    CHECK(sat.drive() == Approx(48.0));
    sat.move(10.0);
    CHECK(sat.drive() == Approx(0.0));
    sat.cancel();
}

TEST_CASE("Saturation view: a gesture given up leaves the song as it was",
          "[app][effects][saturation]") {
    SaturationRig rig;
    SaturationEditor& sat = rig.sat;
    const double was = rig.values()[P::kDrive];
    const QString before = rig.score.undoName();
    sat.grab();
    sat.move(-0.3);
    CHECK(sat.drive() != Approx(was));
    sat.cancel();
    CHECK_FALSE(sat.held());
    CHECK(sat.drive() == Approx(was));
    CHECK(rig.values()[P::kDrive] == Approx(was));
    CHECK(rig.score.undoName() == before);
    // Let go where it began: no step.
    sat.grab();
    sat.release();
    CHECK(rig.score.undoName() == before);
}

TEST_CASE("Saturation view: the wheel and the keys settle into one step",
          "[app][effects][saturation]") {
    SaturationRig rig;
    SaturationEditor& sat = rig.sat;
    const double was = rig.values()[P::kDrive];
    const QString before = rig.score.undoName();
    sat.nudge(1.0, false);
    sat.nudge(1.0, false);
    sat.nudge(-1.0, true);
    CHECK(sat.drive() == Approx(was + 1.9));
    CHECK(rig.score.undoName() == before); // not in the song yet
    REQUIRE(settle([&] { return !sat.held(); }));
    CHECK(rig.values()[P::kDrive] == Approx(was + 1.9));
    CHECK(rig.score.undoName() == ScoreDocument::tr("Change effect"));
    rig.score.undo(); // all three moves were one step
    CHECK(rig.values()[P::kDrive] == Approx(was));
}

TEST_CASE("Saturation view: the bands each have a curve, which one is shown, and which are heard",
          "[app][effects][saturation]") {
    SaturationRig rig;
    SaturationEditor& sat = rig.sat;
    rig.chain.commit(static_cast<int>(P::kBands), 2.0);
    rig.chain.commit(static_cast<int>(P::kLowDrive), 30.0);
    rig.chain.commit(static_cast<int>(P::kLowStyle), 3.0); // clip
    CHECK(sat.bands() == 3);
    CHECK(sat.band() == 1);
    CHECK(sat.drive() == Approx(rig.values()[P::kDrive]));
    sat.setBand(0);
    CHECK(sat.band() == 0);
    CHECK(sat.driveParameter() == static_cast<int>(P::kLowDrive));
    CHECK(sat.styleParameter() == static_cast<int>(P::kLowStyle));
    CHECK(sat.drive() == Approx(30.0));
    CHECK(sat.style() == Approx(3.0));
    CHECK(sat.curve().shape().curve == ghostnote::core::ShaperCurve::Hard);
    CHECK(sat.kneeDb() == Approx(-30.0));
    // Dragged, it is the low band's drive that moves.
    const double mid = rig.values()[P::kDrive];
    sat.grab();
    sat.move(-0.2);
    sat.release();
    CHECK(rig.values()[P::kLowDrive] == Approx(36.0));
    CHECK(rig.values()[P::kDrive] == Approx(mid));
    // A band muted is not heard; a solo leaves the others out.
    CHECK(sat.heard());
    rig.chain.commit(static_cast<int>(P::kLowMute), 1.0);
    CHECK_FALSE(sat.heard());
    rig.chain.commit(static_cast<int>(P::kLowMute), 0.0);
    rig.chain.commit(static_cast<int>(P::kSolo), 2.0); // the middle
    CHECK_FALSE(sat.heard());
    sat.setBand(1);
    CHECK(sat.heard());
    // Back to one band: the middle is the only one.
    sat.setBand(2);
    rig.chain.commit(static_cast<int>(P::kBands), 0.0);
    CHECK(sat.bands() == 1);
    CHECK(sat.band() == 1);
}

TEST_CASE("Saturation view: it says when more than the curve shapes the sound",
          "[app][effects][saturation]") {
    SaturationRig rig;
    SaturationEditor& sat = rig.sat;
    CHECK_FALSE(sat.filtered());
    rig.chain.commit(static_cast<int>(P::kLowCut), 100.0);
    CHECK(sat.filtered());
    rig.chain.commit(static_cast<int>(P::kLowCut), 0.0);
    CHECK_FALSE(sat.filtered());
    rig.chain.commit(static_cast<int>(P::kStyle), 1.0); // tape
    CHECK(sat.filtered());
}

TEST_CASE("Saturation view: the harmonics are those of a sine at the present level",
          "[app][effects][saturation]") {
    SaturationRig rig;
    SaturationEditor& sat = rig.sat;
    // With nothing heard, the reference.
    CHECK_FALSE(sat.harmonicsLive());
    CHECK(sat.harmonicsLevel() == Approx(SaturationEditor::kReferenceDb));
    CHECK(sat.harmonics().size() == ghostnote::core::kSaturationHarmonics);
    const auto shape = ghostnote::core::saturationShape(rig.values());
    const auto at = [&](double level) {
        return ghostnote::core::saturationHarmonics(shape, level);
    };
    for (std::size_t k = 0; k < sat.harmonics().size(); ++k) {
        CHECK(sat.harmonics()[k] == Approx(at(-12.0)[k]));
    }
    // A level heard: the bars follow, in steps of half a dB.
    int changed = 0;
    QObject::connect(&sat, &SaturationEditor::harmonicsChanged, [&] { ++changed; });
    const std::uint64_t version = sat.harmonicsVersion();
    sat.setLevel(-6.1);
    CHECK(sat.harmonicsLive());
    CHECK(sat.harmonicsLevel() == Approx(-6.0));
    CHECK(sat.harmonicsVersion() > version);
    for (std::size_t k = 0; k < sat.harmonics().size(); ++k) {
        CHECK(sat.harmonics()[k] == Approx(at(-6.0)[k]));
    }
    CHECK(sat.harmonicLevel(1) == Approx(static_cast<double>(at(-6.0)[0])));
    // A level that moves less than the step does nothing.
    const int seen = changed;
    sat.setLevel(-6.2);
    CHECK(changed == seen);
    // Silence goes back to the reference.
    sat.setLevel(-std::numeric_limits<double>::infinity());
    CHECK_FALSE(sat.harmonicsLive());
    CHECK(sat.harmonicsLevel() == Approx(-12.0));
    // A drive moved changes them.
    const float second = sat.harmonics()[1];
    rig.chain.commit(static_cast<int>(P::kDrive), 30.0);
    CHECK(sat.harmonics()[1] != second);
}

TEST_CASE("Saturation view: the curve follows the song's values and a closed view shows none",
          "[app][effects][saturation]") {
    SaturationRig rig;
    SaturationEditor& sat = rig.sat;
    const std::uint64_t version = sat.version();
    rig.chain.commit(static_cast<int>(P::kStyle), 5.0); // fold
    CHECK(sat.curve().shape().curve == ghostnote::core::ShaperCurve::Fold);
    CHECK(sat.version() > version);
    // A tone is not on the curve: the curve is not made again.
    const std::uint64_t seen = sat.version();
    rig.chain.commit(static_cast<int>(P::kTone), 30.0);
    CHECK(sat.version() > seen); // the view is told; core's curve was not worked out again
    rig.chain.commit(static_cast<int>(P::kOutput), 18.0);
    CHECK(sat.top() >= 2.0); // the display grows to hold the output's gain
    // The view closed: no saturation.
    rig.chain.setOpenId(0);
    CHECK_FALSE(sat.active());
    CHECK(sat.shown().empty());
}

TEST_CASE("Saturation view: band switch commits, detach cancels, and zero nudge is a no-op",
          "[app][effects][saturation]") {
    SaturationRig rig;
    SaturationEditor& sat = rig.sat;
    const QString before = rig.score.undoName();

    // Zero-step nudge does not start a gesture.
    sat.nudge(0.0, false);
    CHECK_FALSE(sat.held());

    // Switching band mid-drag commits the held band's drive as one undo step.
    rig.chain.commit(static_cast<int>(P::kBands), 2.0);
    const double midBefore = rig.values()[P::kDrive];
    const double lowBefore = rig.values()[P::kLowDrive];
    sat.setBand(0);
    sat.grab();
    sat.move(-0.2);
    CHECK(sat.held());
    sat.setBand(1);
    CHECK_FALSE(sat.held());
    CHECK(sat.band() == 1);
    CHECK(rig.values()[P::kLowDrive] == Approx(lowBefore + 6.0));
    CHECK(rig.values()[P::kDrive] == Approx(midBefore));
    CHECK(rig.score.undoName() == ScoreDocument::tr("Change effect"));

    // Detaching the editor mid-drag cancels preview without committing.
    const double midNow = rig.values()[P::kDrive];
    sat.grab();
    sat.move(-0.3);
    REQUIRE(sat.held());
    sat.setEditor(nullptr);
    CHECK_FALSE(sat.held());
    CHECK_FALSE(sat.active());
    CHECK(rig.values()[P::kDrive] == Approx(midNow));
    CHECK(before != rig.score.undoName()); // undo name still from the band-switch commit
}
