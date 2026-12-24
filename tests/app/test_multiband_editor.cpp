// SPDX-License-Identifier: AGPL-3.0-or-later
// A multiband's own view (ADR-0450): the crossovers and each band's gain as
// handles, dragged heard at once and never in the song until let go, one
// "Change effect"; the wheel and keys settling into one step, Escape giving a
// drag back; the order of the crossovers kept by the parameters' own ranges;
// the same in the block of a rig, through the rig's own editor.
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/song.hpp>

#include "effect_chain_editor.hpp"
#include "multiband_editor.hpp"
#include "multiband_geometry.hpp"
#include "rig_editor.hpp"
#include "rig_strip.hpp"
#include "score_document.hpp"
#include "songs_to_edit.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QString>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <vector>

namespace {

using Catch::Approx;
using ghostnote::app::bandAxes;
using ghostnote::app::EffectChainEditor;
using ghostnote::app::MultibandEditor;
using ghostnote::app::RigEditor;
using ghostnote::app::ScoreDocument;
using ghostnote::app::testing::SongToEdit;
using ghostnote::core::ChainPlace;
using P = ghostnote::core::MultibandParameter;

// A new song whose first track's chain holds a multiband, open in the view.
struct MultibandRig {
    SongToEdit song{"new"};
    ScoreDocument& score = song.score;
    EffectChainEditor chain;
    MultibandEditor view;
    int previewed = 0;

    MultibandRig() {
        chain.setDocument(&score);
        REQUIRE(chain.add(QStringLiteral("multiband")));
        chain.setOpenId(chain.currentId());
        REQUIRE(chain.open() == 0);
        view.setEditor(&chain);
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

// The share of the display's width where `hertz` stands.
double shareOf(double hertz) {
    return bandAxes(1.0, 1.0).x(hertz);
}

// The share of its height where `decibels` of gain stand.
double heightOf(double decibels) {
    return 1.0 - MultibandEditor::gainShare(decibels);
}

} // namespace

TEST_CASE("Multiband view: the handles stand where the values put them",
          "[app][effects][multiband]") {
    MultibandRig rig;
    MultibandEditor& mb = rig.view;
    CHECK(mb.active());
    CHECK(mb.bands() == 3);
    CHECK(mb.lowCrossover() == Approx(rig.values()[P::kLowCrossover]));
    CHECK(mb.highCrossover() == Approx(rig.values()[P::kHighCrossover]));
    CHECK(mb.lowX() == Approx(shareOf(mb.lowCrossover())));
    CHECK(mb.highX() == Approx(shareOf(mb.highCrossover())));
    CHECK(mb.bandLeft(1) == Approx(mb.lowX()));
    CHECK(mb.bandRight(1) == Approx(mb.highX()));
    CHECK(mb.bandRight(2) == Approx(1.0));
    for (int band = 0; band < 3; ++band) {
        CHECK(mb.gain(band) == Approx(rig.values()[P::gain(static_cast<std::size_t>(band))]));
        CHECK(mb.gainY(band) == Approx(heightOf(mb.gain(band))));
    }
    CHECK(mb.bandAt(shareOf(500.0)) == 1);
    // The places the view's knobs and readouts use.
    CHECK(MultibandEditor::thresholdPlace(2) == static_cast<int>(P::kHighThreshold));
    CHECK(MultibandEditor::ratioPlace(1) == static_cast<int>(P::kMidRatio));
    CHECK(MultibandEditor::gainPlace(0) == static_cast<int>(P::kLowGain));
    CHECK(MultibandEditor::depthPlace() == static_cast<int>(P::kDepth));
    // Closed: nothing.
    rig.chain.setOpenId(0);
    CHECK_FALSE(mb.active());
    CHECK(mb.bands() == 0);
    CHECK(mb.shown().empty());
}

TEST_CASE("Multiband view: a crossover dragged is heard at once and is one undo step",
          "[app][effects][multiband]") {
    MultibandRig rig;
    MultibandEditor& mb = rig.view;
    const double was = rig.values()[P::kLowCrossover];
    const QString before = rig.score.undoName();
    mb.grab(MultibandEditor::LowCrossover);
    CHECK(mb.held() == MultibandEditor::LowCrossover);
    mb.move(MultibandEditor::LowCrossover, shareOf(200.0), 0.0);
    mb.move(MultibandEditor::LowCrossover, shareOf(300.0), 0.0);
    CHECK(mb.lowCrossover() == Approx(300.0).epsilon(0.01));
    CHECK(mb.lowX() == Approx(shareOf(mb.lowCrossover())));
    CHECK(rig.previewed > 0);
    CHECK(rig.values()[P::kLowCrossover] == Approx(was)); // the song has not changed
    CHECK(rig.score.undoName() == before);
    mb.release(MultibandEditor::LowCrossover);
    CHECK(mb.held() == -1);
    CHECK(rig.values()[P::kLowCrossover] == Approx(300.0).epsilon(0.01));
    CHECK(rig.score.undoName() == ScoreDocument::tr("Change effect"));
    rig.score.undo();
    CHECK(rig.values()[P::kLowCrossover] == Approx(was));
    CHECK(mb.lowCrossover() == Approx(was));
}

TEST_CASE("Multiband view: a band's gain dragged up and down is one undo step",
          "[app][effects][multiband]") {
    MultibandRig rig;
    MultibandEditor& mb = rig.view;
    const QString before = rig.score.undoName();
    mb.grab(MultibandEditor::MidGain);
    mb.move(MultibandEditor::MidGain, 0.0, heightOf(3.0));
    mb.move(MultibandEditor::MidGain, 0.0, heightOf(-6.5));
    CHECK(mb.gain(1) == Approx(-6.5).margin(0.1));
    CHECK(mb.gain(0) == Approx(rig.values()[P::kLowGain])); // only the one moved
    CHECK(rig.values()[P::kMidGain] == Approx(0.0));
    mb.release(MultibandEditor::MidGain);
    CHECK(rig.values()[P::kMidGain] == Approx(-6.5).margin(0.1));
    CHECK(rig.score.undoName() == ScoreDocument::tr("Change effect"));
    rig.score.undo();
    CHECK(rig.values()[P::kMidGain] == Approx(0.0));
    CHECK(rig.score.undoName() == before);
}

TEST_CASE("Multiband view: the crossovers keep to the order and ranges of their parameters",
          "[app][effects][multiband]") {
    MultibandRig rig;
    MultibandEditor& mb = rig.view;
    // The low crossover dragged far to the right stops at 1 kHz, where the
    // high one's range begins; dragged far left it stops at 40 Hz.
    mb.grab(MultibandEditor::LowCrossover);
    mb.move(MultibandEditor::LowCrossover, 1.0, 0.0);
    CHECK(mb.lowCrossover() == Approx(1000.0));
    mb.move(MultibandEditor::LowCrossover, 0.0, 0.0);
    CHECK(mb.lowCrossover() == Approx(40.0));
    mb.cancel(MultibandEditor::LowCrossover);
    // The high one stops at 1 kHz one way and 12 kHz the other.
    mb.grab(MultibandEditor::HighCrossover);
    mb.move(MultibandEditor::HighCrossover, 0.0, 0.0);
    CHECK(mb.highCrossover() == Approx(1000.0));
    mb.move(MultibandEditor::HighCrossover, 1.0, 0.0);
    CHECK(mb.highCrossover() == Approx(12000.0));
    mb.cancel(MultibandEditor::HighCrossover);
    // Both at 1 kHz: the lines meet and the middle band has no width.
    mb.grab(MultibandEditor::LowCrossover);
    mb.move(MultibandEditor::LowCrossover, 1.0, 0.0);
    mb.release(MultibandEditor::LowCrossover);
    mb.grab(MultibandEditor::HighCrossover);
    mb.move(MultibandEditor::HighCrossover, 0.0, 0.0);
    mb.release(MultibandEditor::HighCrossover);
    CHECK(mb.lowCrossover() == Approx(1000.0));
    CHECK(mb.highCrossover() == Approx(1000.0));
    CHECK(mb.bandLeft(1) == Approx(mb.bandRight(1)));
    CHECK(mb.lowX() <= mb.highX());
    // They can never cross: the low one is at most the high one's least.
    CHECK(mb.lowCrossover() <= mb.highCrossover());
}

TEST_CASE("Multiband view: a gain stays within its range", "[app][effects][multiband]") {
    MultibandRig rig;
    MultibandEditor& mb = rig.view;
    mb.grab(MultibandEditor::HighGain);
    mb.move(MultibandEditor::HighGain, 0.0, 0.0); // the top of the display
    CHECK(mb.gain(2) == Approx(24.0));
    mb.move(MultibandEditor::HighGain, 0.0, 1.0);
    CHECK(mb.gain(2) == Approx(-24.0));
    mb.cancel(MultibandEditor::HighGain);
}

TEST_CASE("Multiband view: a gesture given up leaves the song as it was",
          "[app][effects][multiband]") {
    MultibandRig rig;
    MultibandEditor& mb = rig.view;
    const double was = rig.values()[P::kLowGain];
    const QString before = rig.score.undoName();
    mb.grab(MultibandEditor::LowGain);
    mb.move(MultibandEditor::LowGain, 0.0, heightOf(9.0));
    CHECK(mb.gain(0) != Approx(was));
    mb.cancel(MultibandEditor::LowGain);
    CHECK(mb.gain(0) == Approx(was));
    CHECK(mb.held() == -1);
    CHECK(rig.score.undoName() == before);
    // Let go where it began: no step.
    mb.grab(MultibandEditor::LowGain);
    mb.release(MultibandEditor::LowGain);
    CHECK(rig.score.undoName() == before);
    // A handle that is not held cannot be moved or let go.
    mb.move(MultibandEditor::LowGain, 0.0, 0.0);
    CHECK(mb.gain(0) == Approx(was));
}

TEST_CASE("Multiband view: the wheel and the keys settle into one step",
          "[app][effects][multiband]") {
    MultibandRig rig;
    MultibandEditor& mb = rig.view;
    const double was = rig.values()[P::kLowCrossover];
    const QString before = rig.score.undoName();
    mb.nudge(MultibandEditor::LowCrossover, 1.0, false);
    mb.nudge(MultibandEditor::LowCrossover, 1.0, false);
    mb.nudge(MultibandEditor::LowCrossover, -1.0, true);
    // A semitone a notch, a tenth of it with Shift.
    CHECK(mb.lowCrossover() == Approx(was * std::pow(2.0, 1.9 / 12.0)).epsilon(0.01));
    CHECK(rig.score.undoName() == before);
    REQUIRE(settle([&] { return mb.held() < 0; }));
    CHECK(rig.values()[P::kLowCrossover] == Approx(was * std::pow(2.0, 1.9 / 12.0)).epsilon(0.01));
    CHECK(rig.score.undoName() == ScoreDocument::tr("Change effect"));
    rig.score.undo(); // the three moves were one step
    CHECK(rig.values()[P::kLowCrossover] == Approx(was));

    const double gain = rig.values()[P::kLowGain];
    mb.nudge(MultibandEditor::LowGain, 1.0, false);
    mb.nudge(MultibandEditor::LowGain, 1.0, true);
    CHECK(mb.gain(0) == Approx(gain + 1.1));
    REQUIRE(settle([&] { return mb.held() < 0; }));
    CHECK(rig.values()[P::kLowGain] == Approx(gain + 1.1));
    // At the end of the range it stays.
    for (int i = 0; i < 60; ++i) {
        mb.nudge(MultibandEditor::LowGain, 1.0, false);
    }
    CHECK(mb.gain(0) == Approx(24.0));
    mb.cancel(MultibandEditor::LowGain);
}

TEST_CASE("Multiband view: with two bands the high crossover and the high band are not handles",
          "[app][effects][multiband]") {
    MultibandRig rig;
    MultibandEditor& mb = rig.view;
    rig.chain.setValue(0, QStringLiteral("bands"), 0.0); // two
    REQUIRE(settle([&] { return mb.bands() == 2; }));
    CHECK(mb.placeOf(MultibandEditor::LowCrossover) == static_cast<int>(P::kLowCrossover));
    CHECK(mb.placeOf(MultibandEditor::HighCrossover) == -1);
    CHECK(mb.placeOf(MultibandEditor::HighGain) == -1);
    CHECK(mb.placeOf(MultibandEditor::MidGain) == static_cast<int>(P::kMidGain));
    mb.grab(MultibandEditor::HighCrossover);
    CHECK(mb.held() == -1);
    CHECK(mb.bandRight(1) == Approx(1.0)); // the second band runs to the edge
    // The band picked is kept within the bands heard.
    mb.setSelected(2);
    CHECK(mb.selected() == 1);
    rig.chain.setValue(0, QStringLiteral("bands"), 1.0); // three again
    REQUIRE(settle([&] { return mb.bands() == 3; }));
    CHECK(mb.placeOf(MultibandEditor::HighCrossover) == static_cast<int>(P::kHighCrossover));
    mb.setSelected(2);
    CHECK(mb.selected() == 2);
}

TEST_CASE("Multiband view: an open effect's meter points are named by its editor",
          "[app][effects][multiband][meters]") {
    MultibandRig rig;
    const int id = rig.chain.openId();
    const QString chain = QStringLiteral("track:0");
    CHECK(rig.chain.meterPoint(chain, QStringLiteral("before")) ==
          QStringLiteral("track:0:before:%1").arg(id));
    CHECK(rig.chain.reductionPoint(chain) == chain);
    rig.chain.setOpenId(0);
    CHECK(rig.chain.meterPoint(chain, QStringLiteral("after")).isEmpty());
}

TEST_CASE("Multiband view: in a rig's block it reads and writes the block through the rig's editor",
          "[app][effects][multiband][rig]") {
    SongToEdit song("new");
    RigEditor editor;
    editor.setDocument(&song.score);
    REQUIRE(editor.loadBuiltin(QStringLiteral("crunch")));
    REQUIRE(editor.add(QStringLiteral("multiband"),
                       static_cast<int>(ghostnote::app::StripSection::AfterAmp)));
    int row = -1;
    for (int at = 0; at < editor.count(); ++at) {
        if (editor.data(editor.index(at), RigEditor::KindRole).toString() ==
            QStringLiteral("multiband")) {
            row = at;
        }
    }
    REQUIRE(row >= 0);
    editor.setCurrent(row);
    editor.setOpenId(editor.currentId());
    REQUIRE(editor.open() == row);
    const int block = editor.openId();

    // Its meters are those of the rig's block, never the chain's.
    CHECK(editor.meterPoint(QStringLiteral("track:0"), QStringLiteral("before")) ==
          QStringLiteral("track:0:rig:%1:before:%2").arg(editor.rigId()).arg(block));
    CHECK(editor.meterPoint(QString(), QStringLiteral("after")) ==
          QStringLiteral("track:0:rig:%1:after:%2").arg(editor.rigId()).arg(block));
    CHECK(editor.reductionPoint(QStringLiteral("track:0")) ==
          QStringLiteral("track:0:rig:%1:out").arg(editor.rigId()));
    CHECK(editor.meterPoint(QString(), QStringLiteral("sideways")).isEmpty());

    MultibandEditor mb;
    mb.setEditor(&editor);
    REQUIRE(mb.active());
    CHECK(mb.bands() == 3);
    const QString before = song.score.undoName();
    mb.grab(MultibandEditor::LowCrossover);
    mb.move(MultibandEditor::LowCrossover, shareOf(250.0), 0.0);
    CHECK(mb.lowCrossover() == Approx(250.0).epsilon(0.01));
    mb.release(MultibandEditor::LowCrossover);
    CHECK(song.score.undoName() != before);
    CHECK(editor.openValues().value(static_cast<int>(P::kLowCrossover)).toDouble() ==
          Approx(250.0).epsilon(0.01));
    mb.grab(MultibandEditor::MidGain);
    mb.move(MultibandEditor::MidGain, 0.0, heightOf(4.0));
    mb.release(MultibandEditor::MidGain);
    CHECK(mb.gain(1) == Approx(4.0).margin(0.1));
    song.score.undo();
    CHECK(mb.gain(1) == Approx(0.0));
    CHECK(mb.lowCrossover() == Approx(250.0).epsilon(0.01));
    // The block gone, the view closes.
    editor.setOpenId(0);
    CHECK_FALSE(mb.active());
    CHECK(editor.meterPoint(QString(), QStringLiteral("before")).isEmpty());
}

TEST_CASE("Multiband view: shared band-split invariants hold across band counts",
          "[app][effects][multiband]") {
    MultibandRig rig;
    MultibandEditor& mb = rig.view;
    CHECK(mb.bandLeft(-1) == 0.0);
    CHECK(mb.bandRight(-1) == 0.0);
    CHECK(mb.bandLeft(3) == 0.0);
    CHECK(mb.bandRight(3) == 0.0);
    CHECK(mb.bandAt(mb.lowX()) == 1);
    CHECK(mb.bandAt(mb.highX()) == 2);
    CHECK(MultibandEditor::frequencyShare(1000.0) == Approx(shareOf(1000.0)));
    rig.chain.setValue(0, QStringLiteral("bands"), 0.0); // two
    REQUIRE(settle([&] { return mb.bands() == 2; }));
    CHECK(mb.highX() == 0.0);
    CHECK(mb.bandLeft(2) == 0.0);
    CHECK(mb.bandRight(2) == 0.0);
    CHECK(mb.bandAt(mb.lowX()) == 1);
}
