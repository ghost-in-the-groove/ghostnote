// SPDX-License-Identifier: AGPL-3.0-or-later
// A utility's own view (ADR-0449): the width a handle on the image's edge and
// the lows' limit a handle on a logarithmic axis, dragged heard at once and one
// undo step, given up, nudged; and what it reads at a glance.
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/song.hpp>

#include "effect_chain_editor.hpp"
#include "score_document.hpp"
#include "songs_to_edit.hpp"
#include "utility_editor.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QString>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <vector>

namespace {

using Catch::Approx;
using ghostnote::app::EffectChainEditor;
using ghostnote::app::ScoreDocument;
using ghostnote::app::UtilityEditor;
using ghostnote::app::testing::SongToEdit;
using ghostnote::core::ChainPlace;
using P = ghostnote::core::UtilityParameter;

struct UtilityRig {
    SongToEdit song{"new"};
    ScoreDocument& score = song.score;
    EffectChainEditor chain;
    UtilityEditor utility;
    int previewed = 0;

    UtilityRig() {
        chain.setDocument(&score);
        REQUIRE(chain.add(QStringLiteral("utility")));
        chain.setOpenId(chain.currentId());
        REQUIRE(chain.open() == 0);
        utility.setEditor(&chain);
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

TEST_CASE("Utility view: it shows the open utility's values and the handles' places",
          "[app][effects][utility]") {
    UtilityRig rig;
    UtilityEditor& util = rig.utility;
    CHECK(util.active());
    CHECK(util.width() == Approx(rig.values()[P::kWidth]));
    CHECK(util.lows() == Approx(rig.values()[P::kMonoBelow]));
    // A width of 100 % is half the image's room each side of the centre.
    rig.chain.commit(static_cast<int>(P::kWidth), 100.0);
    CHECK(util.widthX() == Approx(0.75));
    rig.chain.commit(static_cast<int>(P::kWidth), 200.0);
    CHECK(util.widthX() == Approx(1.0));
    rig.chain.commit(static_cast<int>(P::kWidth), 0.0);
    CHECK(util.widthX() == Approx(0.5));
    // No lows' limit: the handle at the start of the axis.
    CHECK(util.lowsX() == Approx(0.0));
    rig.chain.commit(static_cast<int>(P::kMonoBelow), 100.0);
    CHECK(util.lowsX() == Approx(UtilityEditor::lowsShare(100.0)));
    CHECK(UtilityEditor::lowsAt(UtilityEditor::lowsShare(100.0)) == Approx(100.0));
    CHECK(UtilityEditor::lowsShare(500.0) == Approx(1.0));
    CHECK(UtilityEditor::lowsShare(20.0) == Approx(0.0));
    CHECK(UtilityEditor::correlationShare(-1.0) == Approx(0.0));
    CHECK(UtilityEditor::correlationShare(0.0) == Approx(0.5));
    CHECK(UtilityEditor::correlationShare(1.0) == Approx(1.0));
    // What it reads at a glance.
    rig.chain.commit(static_cast<int>(P::kSwap), 1.0);
    rig.chain.commit(static_cast<int>(P::kPhase), 1.0);
    rig.chain.commit(static_cast<int>(P::kGain), 3.0);
    CHECK(util.swap());
    CHECK(util.phase());
    CHECK_FALSE(util.mono());
    CHECK(util.gain() == Approx(3.0));
}

TEST_CASE("Utility view: the width dragged is heard at once and is one undo step",
          "[app][effects][utility]") {
    UtilityRig rig;
    UtilityEditor& util = rig.utility;
    const double was = rig.values()[P::kWidth];
    const QString before = rig.score.undoName();
    util.grab(UtilityEditor::Width);
    util.move(UtilityEditor::Width, 0.875, 0.0); // 150 %
    CHECK(util.width() == Approx(150.0));
    CHECK(rig.previewed > 0);
    CHECK(rig.values()[P::kWidth] == Approx(was));
    CHECK(rig.score.undoName() == before);
    util.move(UtilityEditor::Width, 0.4, 0.0); // past the centre: mono
    CHECK(util.width() == Approx(0.0));
    util.move(UtilityEditor::Width, 1.2, 0.0); // past the end: the widest
    CHECK(util.width() == Approx(200.0));
    util.release(UtilityEditor::Width);
    CHECK(rig.values()[P::kWidth] == Approx(200.0));
    CHECK(rig.score.undoName() == ScoreDocument::tr("Change effect"));
    rig.score.undo();
    CHECK(rig.values()[P::kWidth] == Approx(was));
}

TEST_CASE("Utility view: the lows' limit dragged along the axis, and off at its start",
          "[app][effects][utility]") {
    UtilityRig rig;
    UtilityEditor& util = rig.utility;
    util.grab(UtilityEditor::Lows);
    util.move(UtilityEditor::Lows, UtilityEditor::lowsShare(120.0), 0.0);
    CHECK(util.lows() == Approx(120.0).margin(0.6));
    util.move(UtilityEditor::Lows, 1.0, 0.0);
    CHECK(util.lows() == Approx(500.0));
    util.move(UtilityEditor::Lows, 0.0, 0.0); // the start: none
    CHECK(util.lows() == Approx(0.0));
    util.move(UtilityEditor::Lows, UtilityEditor::lowsShare(80.0), 0.0);
    util.release(UtilityEditor::Lows);
    CHECK(rig.values()[P::kMonoBelow] == Approx(80.0).margin(0.6));
    CHECK(rig.score.undoName() == ScoreDocument::tr("Change effect"));
}

TEST_CASE("Utility view: a gesture given up leaves the song as it was", "[app][effects][utility]") {
    UtilityRig rig;
    UtilityEditor& util = rig.utility;
    const double was = rig.values()[P::kWidth];
    const QString before = rig.score.undoName();
    util.grab(UtilityEditor::Width);
    util.move(UtilityEditor::Width, 0.6, 0.0);
    CHECK(util.width() != Approx(was));
    util.cancel(UtilityEditor::Width);
    CHECK(util.width() == Approx(was));
    CHECK(rig.score.undoName() == before);
}

TEST_CASE("Utility view: the wheel and the keys settle into one step", "[app][effects][utility]") {
    UtilityRig rig;
    UtilityEditor& util = rig.utility;
    const double was = rig.values()[P::kWidth];
    const QString before = rig.score.undoName();
    util.nudge(UtilityEditor::Width, -1.0, false);
    util.nudge(UtilityEditor::Width, -1.0, false);
    util.nudge(UtilityEditor::Width, 1.0, true);
    CHECK(util.width() == Approx(was - 9.5));
    CHECK(rig.score.undoName() == before);
    REQUIRE(settle([&] { return util.held() < 0; }));
    CHECK(rig.values()[P::kWidth] == Approx(was - 9.5));
    rig.score.undo();
    CHECK(rig.values()[P::kWidth] == Approx(was));
    // The lows: up from none lands on the lowest, down from it on none.
    util.nudge(UtilityEditor::Lows, 1.0, false);
    CHECK(util.lows() == Approx(UtilityEditor::kLowestHz));
    util.nudge(UtilityEditor::Lows, -1.0, false);
    CHECK(util.lows() == Approx(0.0));
    util.cancel(UtilityEditor::Lows);
}
