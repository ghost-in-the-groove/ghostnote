// SPDX-License-Identifier: AGPL-3.0-or-later
// A compressor's own view (ADR-0442): its curve being core's (the one the
// processor runs), a handle dragged heard at once and never in the song until
// let go, one "Change effect" for a threshold or a ratio, the wheel and keys
// settling into one step, and the dot and history reading the hub.
#include <ghostnote/core/compressor_curve.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/song.hpp>

#include "compressor_editor.hpp"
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
using ghostnote::app::CompressorEditor;
using ghostnote::app::EffectChainEditor;
using ghostnote::app::ScoreDocument;
using ghostnote::app::testing::SongToEdit;
using ghostnote::core::ChainPlace;
using P = ghostnote::core::CompressorParameter;

// A new song whose first track's chain holds a compressor, open in the view.
struct CompressorRig {
    SongToEdit song{"new"};
    ScoreDocument& score = song.score;
    EffectChainEditor chain;
    CompressorEditor comp;
    int previewed = 0;

    CompressorRig() {
        chain.setDocument(&score);
        REQUIRE(chain.add(QStringLiteral("compressor")));
        chain.setOpenId(chain.currentId());
        REQUIRE(chain.open() == 0);
        comp.setEditor(&chain);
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

TEST_CASE("Compressor view: it shows the open compressor's curve, core's",
          "[app][effects][compressor]") {
    CompressorRig rig;
    CompressorEditor& comp = rig.comp;
    CHECK(comp.active());
    CHECK(comp.threshold() == Approx(rig.values()[P::kThreshold]));
    CHECK(comp.ratio() == Approx(rig.values()[P::kRatio]));
    CHECK(comp.output().size() == ghostnote::core::CompressorLevels::kPoints);
    for (std::size_t i = 0; i < comp.output().size(); i += 10) {
        CHECK(static_cast<double>(comp.output()[i]) ==
              Approx(ghostnote::core::compressorOutput(rig.values(),
                                                       ghostnote::core::CompressorLevels::at(i)))
                  .margin(1e-4));
    }
    // The handles stand on the curve, as shares of the display.
    CHECK(comp.thresholdX() == Approx((comp.threshold() + 60.0) / 60.0));
    CHECK(comp.thresholdY() ==
          Approx(comp.yOf(ghostnote::core::compressorOutput(rig.values(), comp.threshold()))));
    CHECK(comp.ratioHandle());
    CHECK(comp.top() >= 0.0);
}

TEST_CASE("Compressor view: the threshold dragged is heard at once and is one undo step",
          "[app][effects][compressor]") {
    CompressorRig rig;
    CompressorEditor& comp = rig.comp;
    const double was = rig.values()[P::kThreshold];
    const QString before = rig.score.undoName();
    comp.grab(CompressorEditor::Threshold);
    CHECK(comp.held() == CompressorEditor::Threshold);
    comp.move(CompressorEditor::Threshold, 0.5, 0.5);  // half way across: -30 dB
    comp.move(CompressorEditor::Threshold, 0.25, 0.5); // -45 dB
    CHECK(comp.threshold() == Approx(-45.0));
    CHECK(rig.previewed > 0);
    // The curve follows; the song has not changed.
    CHECK(rig.values()[P::kThreshold] == Approx(was));
    CHECK(rig.score.undoName() == before);
    CHECK(static_cast<double>(comp.output().back()) ==
          Approx(ghostnote::core::compressorOutput(comp.shown(), 0.0)).margin(1e-4));
    comp.release(CompressorEditor::Threshold);
    CHECK(comp.held() == -1);
    CHECK(rig.values()[P::kThreshold] == Approx(-45.0));
    CHECK(rig.score.undoName() == ScoreDocument::tr("Change effect"));
    rig.score.undo();
    CHECK(rig.values()[P::kThreshold] == Approx(was));
    CHECK(comp.threshold() == Approx(was));
}

TEST_CASE("Compressor view: the ratio dragged on the curve's right end sets the ratio",
          "[app][effects][compressor]") {
    CompressorRig rig;
    CompressorEditor& comp = rig.comp;
    REQUIRE(comp.ratioHandle());
    // Drag the right end to where a ratio of 8 would put it.
    std::vector<double> values = rig.values();
    values[P::kRatio] = 8.0;
    const double out = ghostnote::core::compressorOutput(values, 0.0);
    comp.grab(CompressorEditor::Ratio);
    comp.move(CompressorEditor::Ratio, 1.0, comp.yOf(out));
    CHECK(comp.ratio() == Approx(8.0).epsilon(0.02));
    comp.release(CompressorEditor::Ratio);
    CHECK(rig.values()[P::kRatio] == Approx(8.0).epsilon(0.02));
    CHECK(rig.score.undoName() == ScoreDocument::tr("Change effect"));
    // Dragged to the threshold's height: a limiter.
    comp.grab(CompressorEditor::Ratio);
    comp.move(CompressorEditor::Ratio, 1.0, comp.yOf(rig.values()[P::kThreshold] - 3.0));
    comp.release(CompressorEditor::Ratio);
    CHECK(std::isinf(rig.values()[P::kRatio]));
}

TEST_CASE("Compressor view: a gesture given up leaves the song as it was",
          "[app][effects][compressor]") {
    CompressorRig rig;
    CompressorEditor& comp = rig.comp;
    const double was = rig.values()[P::kThreshold];
    const QString before = rig.score.undoName();
    comp.grab(CompressorEditor::Threshold);
    comp.move(CompressorEditor::Threshold, 0.9, 0.5);
    CHECK(comp.threshold() != Approx(was));
    comp.cancel(CompressorEditor::Threshold);
    CHECK(comp.threshold() == Approx(was));
    CHECK(rig.values()[P::kThreshold] == Approx(was));
    CHECK(rig.score.undoName() == before);
    // Let go where it began: no step.
    comp.grab(CompressorEditor::Threshold);
    comp.release(CompressorEditor::Threshold);
    CHECK(rig.score.undoName() == before);
}

TEST_CASE("Compressor view: the wheel and the keys settle into one step",
          "[app][effects][compressor]") {
    CompressorRig rig;
    CompressorEditor& comp = rig.comp;
    const double was = rig.values()[P::kThreshold];
    const QString before = rig.score.undoName();
    comp.nudge(CompressorEditor::Threshold, 1.0, false);
    comp.nudge(CompressorEditor::Threshold, 1.0, false);
    comp.nudge(CompressorEditor::Threshold, -1.0, true);
    CHECK(comp.threshold() == Approx(was + 1.9));
    CHECK(rig.score.undoName() == before); // not in the song yet
    REQUIRE(settle([&] { return comp.held() < 0; }));
    CHECK(rig.values()[P::kThreshold] == Approx(was + 1.9));
    CHECK(rig.score.undoName() == ScoreDocument::tr("Change effect"));
    rig.score.undo(); // all three moves were one step
    CHECK(rig.values()[P::kThreshold] == Approx(was));
}

TEST_CASE("Compressor view: an undo under a held handle gives it up and keeps the redo",
          "[app][effects][compressor]") {
    CompressorRig rig;
    CompressorEditor& comp = rig.comp;
    const double was = rig.values()[P::kThreshold];
    rig.chain.commit(static_cast<int>(P::kThreshold), -12.0);
    comp.grab(CompressorEditor::Threshold);
    comp.move(CompressorEditor::Threshold, 0.25, 0.5);
    rig.score.undo();
    CHECK(comp.held() == -1);
    CHECK(comp.threshold() == Approx(was));
    // The rest of the drag and its end are nothing.
    comp.move(CompressorEditor::Threshold, 0.5, 0.5);
    comp.release(CompressorEditor::Threshold);
    CHECK(rig.values()[P::kThreshold] == Approx(was));
    CHECK(rig.score.canRedo());

    // What the wheel moved and has not rested is what an undo takes back.
    comp.nudge(CompressorEditor::Threshold, 1.0, false);
    rig.score.undo();
    CHECK(comp.held() == -1);
    CHECK(rig.values()[P::kThreshold] == Approx(was));
    rig.score.redo();
    CHECK(rig.values()[P::kThreshold] == Approx(was + 1.0));
}

TEST_CASE(
    "Compressor view: the curve follows the song's values, a bypassed or closed view shows none",
    "[app][effects][compressor]") {
    CompressorRig rig;
    CompressorEditor& comp = rig.comp;
    const std::uint64_t version = comp.version();
    // A value from a knob changes the curve.
    rig.chain.commit(static_cast<int>(P::kRatio), 10.0);
    CHECK(comp.ratio() == Approx(10.0));
    CHECK(comp.version() > version);
    rig.chain.commit(static_cast<int>(P::kMakeup), 12.0);
    CHECK(comp.top() >= 12.0); // the display grows to hold the makeup
    // The view closed: no compressor.
    rig.chain.setOpenId(0);
    CHECK_FALSE(comp.active());
    CHECK(comp.shown().empty());
}

TEST_CASE("Compressor view: the ratio's handle is hidden where no ratio can move it",
          "[app][effects][compressor]") {
    CompressorRig rig;
    CompressorEditor& comp = rig.comp;
    CHECK(comp.ratioHandle());
    rig.chain.commit(static_cast<int>(P::kThreshold), 0.0); // the threshold at the top
    CHECK_FALSE(comp.ratioHandle());
    rig.chain.commit(static_cast<int>(P::kThreshold), -30.0);
    CHECK(comp.ratioHandle());
    rig.chain.commit(static_cast<int>(P::kMix), 0.0); // dry
    CHECK_FALSE(comp.ratioHandle());
}
