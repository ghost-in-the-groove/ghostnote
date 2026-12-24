// SPDX-License-Identifier: AGPL-3.0-or-later
// A limiter's own view (ADR-0449): the ceiling a handle on the level history,
// dragged heard at once and never in the song until let go, one "Change
// effect", the wheel and keys settling into one step, Escape giving it back;
// and where the meters of an open effect are named (EffectEditor::meterPoint()).
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/song.hpp>

#include "decibel_scale.hpp"
#include "effect_chain_editor.hpp"
#include "limiter_editor.hpp"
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
using ghostnote::app::DecibelScale;
using ghostnote::app::EffectChainEditor;
using ghostnote::app::LimiterEditor;
using ghostnote::app::ScoreDocument;
using ghostnote::app::testing::SongToEdit;
using ghostnote::core::ChainPlace;
using P = ghostnote::core::LimiterParameter;

// A new song whose first track's chain holds a limiter, open in the view.
struct LimiterRig {
    SongToEdit song{"new"};
    ScoreDocument& score = song.score;
    EffectChainEditor chain;
    LimiterEditor limiter;
    int previewed = 0;

    LimiterRig() {
        chain.setDocument(&score);
        REQUIRE(chain.add(QStringLiteral("limiter")));
        chain.setOpenId(chain.currentId());
        REQUIRE(chain.open() == 0);
        limiter.setEditor(&chain);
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

TEST_CASE("Limiter view: the ceiling stands where the decibel scale puts it",
          "[app][effects][limiter]") {
    LimiterRig rig;
    LimiterEditor& lim = rig.limiter;
    CHECK(lim.active());
    CHECK(lim.ceiling() == Approx(rig.values()[P::kCeiling]));
    CHECK(lim.gain() == Approx(rig.values()[P::kGain]));
    CHECK(lim.ceilingY() == Approx(1.0 - DecibelScale::share(lim.ceiling())));
    // Closed: nothing.
    rig.chain.setOpenId(0);
    CHECK_FALSE(lim.active());
    CHECK(lim.shown().empty());
}

TEST_CASE("Limiter view: the ceiling dragged is heard at once and is one undo step",
          "[app][effects][limiter]") {
    LimiterRig rig;
    LimiterEditor& lim = rig.limiter;
    const double was = rig.values()[P::kCeiling];
    const QString before = rig.score.undoName();
    lim.grab(LimiterEditor::Ceiling);
    CHECK(lim.held() == LimiterEditor::Ceiling);
    lim.move(LimiterEditor::Ceiling, 0.0, 1.0 - DecibelScale::share(-10.0));
    lim.move(LimiterEditor::Ceiling, 0.0, 1.0 - DecibelScale::share(-6.0));
    CHECK(lim.ceiling() == Approx(-6.0).margin(0.1));
    CHECK(rig.previewed > 0);
    CHECK(rig.values()[P::kCeiling] == Approx(was)); // the song has not changed
    CHECK(rig.score.undoName() == before);
    lim.release(LimiterEditor::Ceiling);
    CHECK(lim.held() == -1);
    CHECK(rig.values()[P::kCeiling] == Approx(-6.0).margin(0.1));
    CHECK(rig.score.undoName() == ScoreDocument::tr("Change effect"));
    rig.score.undo();
    CHECK(rig.values()[P::kCeiling] == Approx(was));
    CHECK(lim.ceiling() == Approx(was));
}

TEST_CASE("Limiter view: the ceiling stays within its range", "[app][effects][limiter]") {
    LimiterRig rig;
    LimiterEditor& lim = rig.limiter;
    lim.grab(LimiterEditor::Ceiling);
    lim.move(LimiterEditor::Ceiling, 0.0, 0.0); // the top of the scale: +6 dB
    CHECK(lim.ceiling() == Approx(0.0));
    lim.move(LimiterEditor::Ceiling, 0.0, 1.0); // the bottom: -60 dB
    CHECK(lim.ceiling() == Approx(-24.0));
    lim.cancel(LimiterEditor::Ceiling);
}

TEST_CASE("Limiter view: a gesture given up leaves the song as it was", "[app][effects][limiter]") {
    LimiterRig rig;
    LimiterEditor& lim = rig.limiter;
    const double was = rig.values()[P::kCeiling];
    const QString before = rig.score.undoName();
    lim.grab(LimiterEditor::Ceiling);
    lim.move(LimiterEditor::Ceiling, 0.0, 0.8);
    CHECK(lim.ceiling() != Approx(was));
    lim.cancel(LimiterEditor::Ceiling);
    CHECK(lim.ceiling() == Approx(was));
    CHECK(rig.score.undoName() == before);
    // Let go where it began: no step.
    lim.grab(LimiterEditor::Ceiling);
    lim.release(LimiterEditor::Ceiling);
    CHECK(rig.score.undoName() == before);
}

TEST_CASE("Limiter view: the wheel and the keys settle into one step", "[app][effects][limiter]") {
    LimiterRig rig;
    LimiterEditor& lim = rig.limiter;
    const double was = rig.values()[P::kCeiling];
    const QString before = rig.score.undoName();
    lim.nudge(LimiterEditor::Ceiling, -1.0, false);
    lim.nudge(LimiterEditor::Ceiling, -1.0, false);
    lim.nudge(LimiterEditor::Ceiling, 1.0, true);
    CHECK(lim.ceiling() == Approx(was - 1.9));
    CHECK(rig.score.undoName() == before);
    REQUIRE(settle([&] { return lim.held() < 0; }));
    CHECK(rig.values()[P::kCeiling] == Approx(was - 1.9));
    CHECK(rig.score.undoName() == ScoreDocument::tr("Change effect"));
    rig.score.undo(); // the three moves were one step
    CHECK(rig.values()[P::kCeiling] == Approx(was));
}

TEST_CASE("Limiter view: an open effect's meter points are named by its editor",
          "[app][effects][limiter][meters]") {
    LimiterRig rig;
    const int id = rig.chain.openId();
    const QString chain = QStringLiteral("track:0");
    CHECK(rig.chain.meterPoint(chain, QStringLiteral("before")) ==
          QStringLiteral("track:0:before:%1").arg(id));
    CHECK(rig.chain.meterPoint(chain, QStringLiteral("after")) ==
          QStringLiteral("track:0:after:%1").arg(id));
    CHECK(rig.chain.reductionPoint(chain) == chain);
    CHECK(rig.chain.meterPoint(QString(), QStringLiteral("before")).isEmpty());
    rig.chain.setOpenId(0);
    CHECK(rig.chain.meterPoint(chain, QStringLiteral("before")).isEmpty());
}
