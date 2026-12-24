// SPDX-License-Identifier: AGPL-3.0-or-later
// The saturation's band splits dragged on the spectrum (ADR-0465): the two
// splits as handles, heard at once and never in the song until let go, one
// "Change effect" for a drag, the wheel, the keys and a typed value each one
// step, a drag given up leaving the song as it was; the order and ranges kept
// by the parameters' own; the handles there are with one, two or three bands;
// the same in the block of a rig, through the rig's own editor.
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/song.hpp>

#include "effect_chain_editor.hpp"
#include "rig_editor.hpp"
#include "rig_strip.hpp"
#include "saturation_split_editor.hpp"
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
using ghostnote::app::RigEditor;
using ghostnote::app::SaturationSplitEditor;
using ghostnote::app::ScoreDocument;
using ghostnote::app::testing::SongToEdit;
using ghostnote::core::ChainPlace;
using P = ghostnote::core::SaturationParameter;

// A new song whose first track's chain holds a saturation, open in the view.
struct SaturationRig {
    SongToEdit song{"new"};
    ScoreDocument& score = song.score;
    EffectChainEditor chain;
    SaturationSplitEditor view;
    int previewed = 0;

    SaturationRig() {
        chain.setDocument(&score);
        REQUIRE(chain.add(QStringLiteral("saturation")));
        chain.setOpenId(chain.currentId());
        REQUIRE(chain.open() == 0);
        view.setEditor(&chain);
        QObject::connect(&score, &ScoreDocument::effectPreviewed, [this] { ++previewed; });
    }

    /// The sound split in `bands` (1 to 3) bands, as the Bands parameter says.
    void split(int bands) {
        chain.setValue(0, QStringLiteral("bands"), bands - 1.0);
        REQUIRE(settle([&] { return view.bands() == bands; }));
    }

    [[nodiscard]] const std::vector<double>& values() const {
        return score.song()->effects(ChainPlace::ofTrack(0))[0].values;
    }

    template <typename Done>
    static bool settle(Done done) {
        QElapsedTimer clock;
        clock.start();
        while (!done() && clock.elapsed() < 15000) {
            QCoreApplication::processEvents();
        }
        return done();
    }
};

// The share of the display's width where `hertz` stands.
double shareOf(double hertz) {
    return bandAxes(1.0, 1.0).x(hertz);
}

} // namespace

TEST_CASE("Saturation splits: the handles there are follow the bands",
          "[app][effects][saturation]") {
    SaturationRig rig;
    SaturationSplitEditor& view = rig.view;
    CHECK(view.active());
    // One band: the whole sound alike, nothing to split.
    CHECK(view.bands() == 1);
    CHECK(view.placeOf(SaturationSplitEditor::LowSplit) == -1);
    CHECK(view.placeOf(SaturationSplitEditor::HighSplit) == -1);
    view.grab(SaturationSplitEditor::LowSplit);
    CHECK(view.held() == -1);
    CHECK(view.spans().count == 0);

    // Two: the low split only, the rest running to the edge.
    rig.split(2);
    CHECK(view.placeOf(SaturationSplitEditor::LowSplit) == static_cast<int>(P::kLowSplit));
    CHECK(view.placeOf(SaturationSplitEditor::HighSplit) == -1);
    CHECK(view.lowSplit() == Approx(rig.values()[P::kLowSplit]));
    CHECK(view.lowX() == Approx(shareOf(view.lowSplit())));
    CHECK(view.bandLeft(0) == Approx(0.0));
    CHECK(view.bandRight(0) == Approx(view.lowX()));
    CHECK(view.bandLeft(1) == Approx(view.lowX()));
    CHECK(view.bandRight(1) == Approx(1.0));
    CHECK(view.bandAt(shareOf(rig.values()[P::kLowSplit]) / 2.0) == 0);
    CHECK(view.bandAt(0.99) == 1);

    // Three: both, the middle between them.
    rig.split(3);
    CHECK(view.placeOf(SaturationSplitEditor::HighSplit) == static_cast<int>(P::kHighSplit));
    CHECK(view.highSplit() == Approx(rig.values()[P::kHighSplit]));
    CHECK(view.highX() == Approx(shareOf(view.highSplit())));
    CHECK(view.bandLeft(1) == Approx(view.lowX()));
    CHECK(view.bandRight(1) == Approx(view.highX()));
    CHECK(view.bandRight(2) == Approx(1.0));
    CHECK(view.bandAt(0.99) == 2);

    // The band the curve shows is kept within the bands there are.
    CHECK(view.selected() == 1);
    view.setSelected(7);
    CHECK(view.selected() == 2);
    view.setSelected(-3);
    CHECK(view.selected() == 0);

    // Closed: nothing.
    rig.chain.setOpenId(0);
    CHECK_FALSE(view.active());
    CHECK(view.bands() == 0);
    CHECK(view.shown().empty());
}

TEST_CASE("Saturation splits: a split dragged is heard at once and is one undo step",
          "[app][effects][saturation]") {
    SaturationRig rig;
    SaturationSplitEditor& view = rig.view;
    rig.split(3);
    const double was = rig.values()[P::kLowSplit];
    const QString before = rig.score.undoName();
    view.grab(SaturationSplitEditor::LowSplit);
    CHECK(view.held() == SaturationSplitEditor::LowSplit);
    view.move(SaturationSplitEditor::LowSplit, shareOf(200.0), 0.0);
    view.move(SaturationSplitEditor::LowSplit, shareOf(300.0), 0.0);
    CHECK(view.lowSplit() == Approx(300.0).epsilon(0.01));
    CHECK(view.lowX() == Approx(shareOf(view.lowSplit())));
    CHECK(rig.previewed > 0);
    CHECK(rig.values()[P::kLowSplit] == Approx(was)); // the song has not changed
    CHECK(rig.score.undoName() == before);
    view.release(SaturationSplitEditor::LowSplit);
    CHECK(view.held() == -1);
    CHECK(rig.values()[P::kLowSplit] == Approx(300.0).epsilon(0.01));
    CHECK(rig.score.undoName() == ScoreDocument::tr("Change effect"));
    rig.score.undo();
    CHECK(rig.values()[P::kLowSplit] == Approx(was));
    CHECK(view.lowSplit() == Approx(was));
}

TEST_CASE("Saturation splits: the splits keep to the order and ranges of their parameters",
          "[app][effects][saturation]") {
    SaturationRig rig;
    SaturationSplitEditor& view = rig.view;
    rig.split(3);
    // The low split dragged far right stops at 1 kHz, where the high one's
    // range begins; dragged far left it stops at 40 Hz.
    view.grab(SaturationSplitEditor::LowSplit);
    view.move(SaturationSplitEditor::LowSplit, 1.0, 0.0);
    CHECK(view.lowSplit() == Approx(1000.0));
    view.move(SaturationSplitEditor::LowSplit, 0.0, 0.0);
    CHECK(view.lowSplit() == Approx(40.0));
    view.cancel(SaturationSplitEditor::LowSplit);
    // The high one stops at 1 kHz one way and 12 kHz the other.
    view.grab(SaturationSplitEditor::HighSplit);
    view.move(SaturationSplitEditor::HighSplit, 0.0, 0.0);
    CHECK(view.highSplit() == Approx(1000.0));
    view.move(SaturationSplitEditor::HighSplit, 1.0, 0.0);
    CHECK(view.highSplit() == Approx(12000.0));
    view.cancel(SaturationSplitEditor::HighSplit);
    // Meeting at 1 kHz leaves the middle no width; they never cross.
    view.grab(SaturationSplitEditor::LowSplit);
    view.move(SaturationSplitEditor::LowSplit, 1.0, 0.0);
    view.release(SaturationSplitEditor::LowSplit);
    view.grab(SaturationSplitEditor::HighSplit);
    view.move(SaturationSplitEditor::HighSplit, 0.0, 0.0);
    view.release(SaturationSplitEditor::HighSplit);
    CHECK(view.lowSplit() == Approx(1000.0));
    CHECK(view.highSplit() == Approx(1000.0));
    CHECK(view.bandLeft(1) == Approx(view.bandRight(1)));
    CHECK(view.lowX() <= view.highX());
}

TEST_CASE("Saturation splits: a drag given up leaves the song as it was",
          "[app][effects][saturation]") {
    SaturationRig rig;
    SaturationSplitEditor& view = rig.view;
    rig.split(2);
    const double was = rig.values()[P::kLowSplit];
    const QString before = rig.score.undoName();
    view.grab(SaturationSplitEditor::LowSplit);
    view.move(SaturationSplitEditor::LowSplit, shareOf(90.0), 0.0);
    CHECK(view.lowSplit() != Approx(was));
    view.cancel(SaturationSplitEditor::LowSplit);
    CHECK(view.lowSplit() == Approx(was));
    CHECK(view.held() == -1);
    CHECK(rig.score.undoName() == before);
    // Let go where it began: no step.
    view.grab(SaturationSplitEditor::LowSplit);
    view.release(SaturationSplitEditor::LowSplit);
    CHECK(rig.score.undoName() == before);
    // A handle not held cannot be moved.
    view.move(SaturationSplitEditor::LowSplit, 0.0, 0.0);
    CHECK(view.lowSplit() == Approx(was));
}

TEST_CASE("Saturation splits: the wheel and the keys settle into one step",
          "[app][effects][saturation]") {
    SaturationRig rig;
    SaturationSplitEditor& view = rig.view;
    rig.split(3);
    const double was = rig.values()[P::kHighSplit];
    const QString before = rig.score.undoName();
    view.nudge(SaturationSplitEditor::HighSplit, 1.0, false);
    view.nudge(SaturationSplitEditor::HighSplit, 1.0, false);
    view.nudge(SaturationSplitEditor::HighSplit, -1.0, true);
    // A semitone a notch, a tenth of it with Shift.
    const double expected = was * std::pow(2.0, 1.9 / 12.0);
    CHECK(view.highSplit() == Approx(expected).epsilon(0.01));
    CHECK(rig.score.undoName() == before);
    REQUIRE(SaturationRig::settle([&] { return view.held() < 0; }));
    CHECK(rig.values()[P::kHighSplit] == Approx(expected).epsilon(0.01));
    CHECK(rig.score.undoName() == ScoreDocument::tr("Change effect"));
    rig.score.undo(); // the three moves were one step
    CHECK(rig.values()[P::kHighSplit] == Approx(was));
    // At the end of the range it stays.
    for (int i = 0; i < 80; ++i) {
        view.nudge(SaturationSplitEditor::HighSplit, 1.0, false);
    }
    CHECK(view.highSplit() == Approx(12000.0));
    view.cancel(SaturationSplitEditor::HighSplit);
}

TEST_CASE("Saturation splits: a typed frequency sets the split, and a wrong one changes nothing",
          "[app][effects][saturation]") {
    SaturationRig rig;
    SaturationSplitEditor& view = rig.view;
    // One band: no split to type.
    CHECK_FALSE(view.typeValue(SaturationSplitEditor::LowSplit, QStringLiteral("250")));
    rig.split(3);
    CHECK(view.typeValue(SaturationSplitEditor::LowSplit, QStringLiteral("250")));
    CHECK(rig.values()[P::kLowSplit] == Approx(250.0));
    CHECK(rig.score.undoName() == ScoreDocument::tr("Change effect"));
    CHECK(view.held() == -1);
    CHECK(view.lowX() == Approx(shareOf(250.0)));

    // As a frequency is written: "2k", or a note.
    CHECK(view.typeValue(SaturationSplitEditor::HighSplit, QStringLiteral("2k")));
    CHECK(rig.values()[P::kHighSplit] == Approx(2000.0));
    CHECK(view.typeValue(SaturationSplitEditor::LowSplit, QStringLiteral("A3")));
    CHECK(rig.values()[P::kLowSplit] == Approx(220.0).epsilon(0.01));

    // Past the range, it stops at the range's end.
    CHECK(view.typeValue(SaturationSplitEditor::LowSplit, QStringLiteral("5k")));
    CHECK(rig.values()[P::kLowSplit] == Approx(1000.0));

    // Words that are no frequency leave the song as it was.
    const QString last = rig.score.undoName();
    const double low = rig.values()[P::kLowSplit];
    CHECK_FALSE(view.typeValue(SaturationSplitEditor::LowSplit, QStringLiteral("loud")));
    CHECK_FALSE(view.typeValue(SaturationSplitEditor::LowSplit, QString()));
    CHECK(rig.values()[P::kLowSplit] == Approx(low));
    CHECK(rig.score.undoName() == last);

    // Undo takes the typed values back.
    rig.score.undo();
    CHECK(rig.values()[P::kLowSplit] != Approx(1000.0));
    CHECK(view.lowSplit() != Approx(1000.0));
}

TEST_CASE(
    "Saturation splits: in a rig's block they read and write the block through the rig's editor",
    "[app][effects][saturation][rig]") {
    SongToEdit song("new");
    RigEditor editor;
    editor.setDocument(&song.score);
    REQUIRE(editor.loadBuiltin(QStringLiteral("crunch")));
    REQUIRE(editor.add(QStringLiteral("saturation"),
                       static_cast<int>(ghostnote::app::StripSection::AfterAmp)));
    int row = -1;
    for (int at = 0; at < editor.count(); ++at) {
        if (editor.data(editor.index(at), RigEditor::KindRole).toString() ==
            QStringLiteral("saturation")) {
            row = at;
        }
    }
    REQUIRE(row >= 0);
    editor.setCurrent(row);
    editor.setOpenId(editor.currentId());
    REQUIRE(editor.open() == row);
    editor.setValue(row, QStringLiteral("bands"), 2.0); // three

    SaturationSplitEditor view;
    view.setEditor(&editor);
    REQUIRE(view.active());
    REQUIRE(SaturationRig::settle([&] { return view.bands() == 3; }));
    // The spectrum under the splits is that of the block's own points.
    CHECK(editor.meterPoint(QStringLiteral("track:0"), QStringLiteral("before")) ==
          QStringLiteral("track:0:rig:%1:before:%2").arg(editor.rigId()).arg(editor.openId()));
    view.grab(SaturationSplitEditor::LowSplit);
    view.move(SaturationSplitEditor::LowSplit, shareOf(250.0), 0.0);
    CHECK(view.lowSplit() == Approx(250.0).epsilon(0.01));
    view.release(SaturationSplitEditor::LowSplit);
    CHECK(editor.openValues().value(static_cast<int>(P::kLowSplit)).toDouble() ==
          Approx(250.0).epsilon(0.01));
    CHECK(view.typeValue(SaturationSplitEditor::HighSplit, QStringLiteral("3k")));
    CHECK(editor.openValues().value(static_cast<int>(P::kHighSplit)).toDouble() == Approx(3000.0));
    editor.setOpenId(0);
    CHECK_FALSE(view.active());
}

TEST_CASE("Saturation splits: shared band-split invariants and switching effects mid-drag",
          "[app][effects][saturation]") {
    SaturationRig rig;
    SaturationSplitEditor& view = rig.view;
    rig.split(2);
    CHECK(view.highX() == 0.0);
    CHECK(view.bandLeft(-1) == 0.0);
    CHECK(view.bandRight(-1) == 0.0);
    CHECK(view.bandLeft(2) == 0.0);
    CHECK(view.bandRight(2) == 0.0);
    CHECK(view.bandAt(view.lowX()) == 1);
    CHECK(view.placeOf(-1) == -1);
    CHECK(view.placeOf(9) == -1);
    CHECK(SaturationSplitEditor::frequencyShare(1000.0) == Approx(shareOf(1000.0)));

    // Switching to another saturation mid-drag cancels without committing.
    const int firstId = rig.chain.openId();
    const double was = rig.values()[P::kLowSplit];
    REQUIRE(rig.chain.add(QStringLiteral("saturation")));
    const int secondId = rig.chain.currentId();
    rig.chain.setOpenId(firstId);
    view.grab(SaturationSplitEditor::LowSplit);
    view.move(SaturationSplitEditor::LowSplit, shareOf(400.0), 0.0);
    REQUIRE(view.held() == SaturationSplitEditor::LowSplit);
    rig.chain.setOpenId(secondId);
    CHECK(view.held() == -1);
    CHECK(rig.values()[P::kLowSplit] == Approx(was));
}
