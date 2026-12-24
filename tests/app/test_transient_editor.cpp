// SPDX-License-Identifier: AGPL-3.0-or-later
// A transient shaper's own view (ADR-0449): its response being core's (the
// gain the processor applies), the attack and the sustain handles dragged,
// given up, nudged, and the followers' values handed to the meters.
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/transient_curve.hpp>

#include "effect_chain_editor.hpp"
#include "score_document.hpp"
#include "songs_to_edit.hpp"
#include "transient_editor.hpp"
#include "transient_geometry.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QString>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <vector>

namespace {

using Catch::Approx;
using ghostnote::app::EffectChainEditor;
using ghostnote::app::ResponseAxes;
using ghostnote::app::ScoreDocument;
using ghostnote::app::TransientEditor;
using ghostnote::app::testing::SongToEdit;
using ghostnote::core::ChainPlace;
using P = ghostnote::core::TransientShaperParameter;

struct ShaperRig {
    SongToEdit song{"new"};
    ScoreDocument& score = song.score;
    EffectChainEditor chain;
    TransientEditor shaper;
    int previewed = 0;

    ShaperRig() {
        chain.setDocument(&score);
        REQUIRE(chain.add(QStringLiteral("transient-shaper")));
        chain.setOpenId(chain.currentId());
        REQUIRE(chain.open() == 0);
        shaper.setEditor(&chain);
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

TEST_CASE("Transient view: the handles stand where core's response has the attack and the sustain "
          "all the way in",
          "[app][effects][transient-shaper]") {
    ShaperRig rig;
    TransientEditor& shaper = rig.shaper;
    rig.chain.commit(static_cast<int>(P::kAttack), 9.0);
    rig.chain.commit(static_cast<int>(P::kSustain), -6.0);
    CHECK(shaper.active());
    const ResponseAxes axes{.width = 1.0, .height = 1.0};
    CHECK(shaper.attackX() == Approx(axes.x(ghostnote::core::kTransientAttackFullDb)));
    CHECK(shaper.sustainX() == Approx(axes.x(ghostnote::core::kTransientSustainFullDb)));
    // On the response: the gain at that difference is the value asked for.
    CHECK(ghostnote::core::transientGainDb(ghostnote::core::kTransientAttackFullDb, 9.0, -6.0) ==
          Approx(9.0));
    CHECK(shaper.attackY() == Approx(axes.y(9.0)));
    CHECK(shaper.sustainY() == Approx(axes.y(-6.0)));
    CHECK(shaper.deadRight() - shaper.deadLeft() ==
          Approx(2.0 * ghostnote::core::kTransientDeadDb / (2.0 * ResponseAxes::kRange)));
    // What the meters run the followers with.
    const auto listening = shaper.listening();
    REQUIRE(listening.has_value());
    CHECK(listening->attack == Approx(9.0));
    CHECK(listening->sustain == Approx(-6.0));
    CHECK(listening->speed == Approx(rig.values()[P::kSpeed]));
    CHECK(listening->link == Approx(rig.values()[P::kLink]));
    rig.chain.setOpenId(0);
    CHECK_FALSE(shaper.active());
    CHECK_FALSE(shaper.listening().has_value());
}

TEST_CASE("Transient view: the attack dragged is heard at once and is one undo step",
          "[app][effects][transient-shaper]") {
    ShaperRig rig;
    TransientEditor& shaper = rig.shaper;
    const double was = rig.values()[P::kAttack];
    const QString before = rig.score.undoName();
    shaper.grab(TransientEditor::Attack);
    CHECK(shaper.held() == TransientEditor::Attack);
    shaper.move(TransientEditor::Attack, 0.0, 0.25); // a quarter down: +12 dB
    CHECK(shaper.attack() == Approx(12.0));
    CHECK(rig.previewed > 0);
    CHECK(rig.values()[P::kAttack] == Approx(was));
    CHECK(rig.score.undoName() == before);
    shaper.release(TransientEditor::Attack);
    CHECK(rig.values()[P::kAttack] == Approx(12.0));
    CHECK(rig.score.undoName() == ScoreDocument::tr("Change effect"));
    rig.score.undo();
    CHECK(rig.values()[P::kAttack] == Approx(was));
}

TEST_CASE("Transient view: the sustain dragged to the bottom is its lowest",
          "[app][effects][transient-shaper]") {
    ShaperRig rig;
    TransientEditor& shaper = rig.shaper;
    shaper.grab(TransientEditor::Sustain);
    shaper.move(TransientEditor::Sustain, 0.0, 1.0);
    CHECK(shaper.sustain() == Approx(-24.0));
    shaper.move(TransientEditor::Sustain, 0.0, 0.0);
    CHECK(shaper.sustain() == Approx(24.0));
    shaper.release(TransientEditor::Sustain);
    CHECK(rig.values()[P::kSustain] == Approx(24.0));
}

TEST_CASE("Transient view: a gesture given up leaves the song as it was",
          "[app][effects][transient-shaper]") {
    ShaperRig rig;
    TransientEditor& shaper = rig.shaper;
    const double was = rig.values()[P::kSustain];
    const QString before = rig.score.undoName();
    shaper.grab(TransientEditor::Sustain);
    shaper.move(TransientEditor::Sustain, 0.0, 0.9);
    CHECK(shaper.sustain() != Approx(was));
    shaper.cancel(TransientEditor::Sustain);
    CHECK(shaper.sustain() == Approx(was));
    CHECK(rig.score.undoName() == before);
}

TEST_CASE("Transient view: the wheel and the keys settle into one step",
          "[app][effects][transient-shaper]") {
    ShaperRig rig;
    TransientEditor& shaper = rig.shaper;
    const double was = rig.values()[P::kAttack];
    const QString before = rig.score.undoName();
    shaper.nudge(TransientEditor::Attack, 1.0, false);
    shaper.nudge(TransientEditor::Attack, 1.0, false);
    shaper.nudge(TransientEditor::Attack, -1.0, true);
    CHECK(shaper.attack() == Approx(was + 1.9));
    CHECK(rig.score.undoName() == before);
    REQUIRE(settle([&] { return shaper.held() < 0; }));
    CHECK(rig.values()[P::kAttack] == Approx(was + 1.9));
    rig.score.undo();
    CHECK(rig.values()[P::kAttack] == Approx(was));
}
